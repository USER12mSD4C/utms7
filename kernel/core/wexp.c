#include "wexp.h"
#include "memory.h"
#include "vfs.h"
#include "../../include/string.h"
#include "../../include/module.h"
#include "../../include/print.h"

#define P46_HEADER_SIZE 36u
#define P46_DESC_SIZE 20u
#define P46_SECTION_EXPORTS 2u
#define P46_SECTION_IMPORTS 4u
#define P46_SECTION_DEPS 5u
#define P46_SECTION_WEXP_IMAGE 100u
#define P46_SECTION_WEXP_RELOCS 101u
#define WEXP_RELOC_64 1u
#define WEXP_RELOC_PC32 4u

typedef struct { u64 offset,size; u32 type; } WSec;
typedef struct { u32 name_off,module_off,version; u8 kind; u64 address; u32 type_id,param_count,return_type; } WExp;
typedef struct { u32 name_off,module_off,version,type_version; } WImp;
typedef struct { u64 offset; u32 type; u32 name_off; i64 addend; } WRel;

extern loaded_module_t* module_list_head(void);
extern void* kmod_resolve_symbol(const char* name);

static u32 rd32(const u8* p){ return (u32)p[0]|((u32)p[1]<<8)|((u32)p[2]<<16)|((u32)p[3]<<24); }
static u64 rd64(const u8* p){ return (u64)rd32(p)|((u64)rd32(p+4)<<32); }
static int fits(u64 off,u64 sz,u64 total){ return off<=total && sz<=total-off; }
static u64 atoi_simple(const char* s){ u64 v=0; while(*s>='0'&&*s<='9'){ v=v*10+(u64)(*s-'0'); s++; } return v; }

static const u8* sec_data(const u8* blob, u32 blob_size, const WSec* secs, u32 n, u32 type, u32* out_sz){
    for(u32 i=0;i<n;i++) if(secs[i].type==type){ if(out_sz)*out_sz=(u32)secs[i].size; return blob+secs[i].offset; }
    if(out_sz)*out_sz=0; return NULL;
}
static const char* cstr(const u8* blob,u64 str_off,u64 str_sz,u32 off){
    if((u64)off>=str_sz) return NULL;
    const char* s=(const char*)(blob+str_off+off);
    u64 avail=str_sz-off;
    for(u64 i=0;i<avail;i++) if(s[i]==0) return s;
    return NULL;
}

int wexp_load(const char* path, const u8* data, u32 size) {
    (void)path;
    if(!data || size < P46_HEADER_SIZE) return -1;
    if(memcmp(data, "P46\0", 4) != 0) return -2;
    if(data[4]!=1 || data[7]!=1) return -1;
    u32 section_count = rd32(data+16);
    u64 strtab_offset = rd64(data+20);
    u64 strtab_size = rd64(data+28);
    u64 desc_end = P46_HEADER_SIZE + P46_DESC_SIZE*(u64)section_count;
    if(desc_end>size || !fits(strtab_offset,strtab_size,size)) return -1;

    WSec* secs = kmalloc(sizeof(WSec)* (section_count?section_count:1));
    if(!secs) return -1;
    for(u32 i=0;i<section_count;i++){
        const u8* d=data+P46_HEADER_SIZE+i*P46_DESC_SIZE;
        secs[i].offset=rd64(d); secs[i].size=rd64(d+8); secs[i].type=rd32(d+16);
        if(!fits(secs[i].offset,secs[i].size,size)){ kfree(secs); return -1; }
    }

    u32 img_sz=0; const u8* img = sec_data(data,size,secs,section_count,P46_SECTION_WEXP_IMAGE,&img_sz);
    if(!img || img_sz==0){ kfree(secs); return -1; }

    u32 tramp_cap=16; /* rough; recompute after imports */
    u32 imp_sz=0; const u8* impd = sec_data(data,size,secs,section_count,P46_SECTION_IMPORTS,&imp_sz);
    u32 imp_count = (impd && imp_sz>=4) ? rd32(impd) : 0;
    tramp_cap = imp_count + 16;
    u32 tramp_off = (img_sz + 15u) & ~15u;
    u32 map_sz = tramp_off + tramp_cap*32u;

    u8* image = kmalloc(map_sz);
    if(!image){ kfree(secs); return -1; }
    memset(image,0,map_sz);
    memcpy(image,img,img_sz);

    /* parse imports */
    WImp* imps = NULL;
    if(imp_count){
        imps = kmalloc(sizeof(WImp)*imp_count);
        if(!imps){ kfree(image); kfree(secs); return -1; }
        u32 pos=4;
        for(u32 i=0;i<imp_count;i++){
            if(imp_sz-pos < 16u){ kfree(imps); kfree(image); kfree(secs); return -1; }
            imps[i].name_off=rd32(impd+pos); pos+=4;
            imps[i].module_off=rd32(impd+pos); pos+=4;
            imps[i].version=rd32(impd+pos); pos+=4;
            imps[i].type_version=rd32(impd+pos); pos+=4;
        }
    }

    /* build trampolines for imports lazily on relocation */
    typedef struct { char name[128]; u64 addr; } Tr;
    Tr* tr = kmalloc(sizeof(Tr)*tramp_cap);
    if(!tr){ if(imps)kfree(imps); kfree(image); kfree(secs); return -1; }
    memset(tr,0,sizeof(Tr)*tramp_cap);
    u32 tr_n=0;

    /* apply relocs */
    u32 rel_sz=0; const u8* reld = sec_data(data,size,secs,section_count,P46_SECTION_WEXP_RELOCS,&rel_sz);
    if(reld && rel_sz>=4){
        u32 rel_count = rd32(reld);
        u32 pos=4;
        for(u32 i=0;i<rel_count;i++){
            if(rel_sz-pos < 24u) break;
            u64 roff=rd64(reld+pos); pos+=8;
            u32 rtype=rd32(reld+pos); pos+=4;
            u32 name_off=rd32(reld+pos); pos+=4;
            i64 addend=(i64)rd64(reld+pos); pos+=8;
            if(roff + (rtype==WEXP_RELOC_64?8:4) > img_sz) { print("[wexp] bad reloc\n"); continue; }
            const char* name = cstr(data,strtab_offset,strtab_size,name_off);
            u64 target=0;
            if(name && strncmp(name,"@offset:",8)==0){
                target = (u64)image + (u64)atoi_simple(name+8);
            } else if(name){
                /* self export? */
                u32 esz=0; const u8* ed=sec_data(data,size,secs,section_count,P46_SECTION_EXPORTS,&esz);
                int found=0;
                if(ed && esz>=4){ u32 ec=rd32(ed); u32 ep=4; for(u32 e=0;e<ec;e++){ if(esz-ep<33) break; u32 en=rd32(ed+ep); ep+=4; ep+=4; ep+=4; u8 ek=ed[ep++]; u64 ea=rd64(ed+ep); ep+=8; ep+=4; u32 pc=rd32(ed+ep); ep+=4; ep+=4; ep += pc*4; const char* enm=cstr(data,strtab_offset,strtab_size,en); if(enm && strcmp(enm,name)==0 && ek==1){ target=(u64)image+ea; found=1; break; } } }
                if(!found){
                    void* sym = kmod_resolve_symbol(name);
                    if(sym){
                        /* import trampoline */
                        int ti=-1; for(u32 t=0;t<tr_n;t++) if(strcmp(tr[t].name,name)==0){ti=(int)t;break;}
                        if(ti<0 && tr_n<tramp_cap){ ti=(int)tr_n++; strncpy(tr[ti].name,name,127); tr[ti].name[127]=0;
                            u8* tp=image+tramp_off+ti*32u;
                            u64 fn=(u64)sym;
                            tp[0]=0x48;tp[1]=0xB8; for(int k=0;k<8;k++) tp[2+k]=(u8)(fn>>(k*8));
                            tp[10]=0xFF;tp[11]=0xE0; for(int k=12;k<32;k++) tp[k]=0xCC;
                            tr[ti].addr=(u64)tp;
                        }
                        if(ti>=0) target=tr[ti].addr;
                    } else {
                        print("[wexp] unresolved: "); print(name); print("\n");
                    }
                }
            }
            if(rtype==WEXP_RELOC_64){
                u64* p=(u64*)(image+roff); *p = target + (u64)addend;
            } else if(rtype==WEXP_RELOC_PC32){
                u32* p=(u32*)(image+roff);
                i64 val=(i64)target + addend - (i64)(u64)p;
                *p = (u32)(i32)val;
            }
        }
    }

    /* register module */
    loaded_module_t* mod = kmalloc(sizeof(loaded_module_t));
    if(!mod){ kfree(tr); if(imps)kfree(imps); kfree(image); kfree(secs); return -1; }
    memset(mod,0,sizeof(*mod));
    strncpy(mod->name, path, 63);
    mod->text_base=image; mod->text_size=map_sz;
    mod->next=NULL;

    /* find init export */
    u32 esz=0; const u8* ed=sec_data(data,size,secs,section_count,P46_SECTION_EXPORTS,&esz);
    if(ed && esz>=4){
        u32 ec=rd32(ed); u32 ep=4;
        for(u32 e=0;e<ec;e++){
            if(esz-ep<33) break;
            u32 en=rd32(ed+ep); ep+=4; ep+=4; ep+=4; u8 ek=ed[ep++]; u64 ea=rd64(ed+ep); ep+=8; ep+=4; u32 pc=rd32(ed+ep); ep+=4; ep+=4; ep+=pc*4;
            const char* enm=cstr(data,strtab_offset,strtab_size,en);
            if(enm && (strcmp(enm,"module_init")==0 || strcmp(enm,"init_module")==0 || strcmp(enm,"_start")==0)){
                mod->entry = (int(*)(void))((u64)image + ea);
            }
        }
    }

    /* link into module list - use exported setter */
    extern void kmod_register_module(loaded_module_t* m);
    kmod_register_module(mod);

    print("[wexp] loaded "); print(path); print("\n");
    kfree(tr); if(imps)kfree(imps); kfree(secs);
    return 0;
}
