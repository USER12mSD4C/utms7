sc.false



const P46_HEADER_SIZE = 36;
const P46_DESC_SIZE = 20;
const P46_SECTION_EXPORTS = 2;
const P46_SECTION_IMPORTS = 4;
const P46_SECTION_DEPS = 5;
const P46_SECTION_WEXP_IMAGE = 100;
const P46_SECTION_WEXP_RELOCS = 101;
const WEXP_RELOC_64 = 1;
const WEXP_RELOC_PC32 = 4;

extern fn kmalloc(u64 size) -> u64;
extern fn kfree(u64 ptr) -> u64;
extern fn memset(u64 dst, i32 c, u64 n) -> u64;
extern fn memcpy(u64 dst, u64 src, u64 n) -> u64;
extern fn memcmp(u64 a, u64 b, u64 n) -> i32;
extern fn print(u8* s) -> i32;
extern fn printhex(u64 v) -> i32;
extern fn kmod_resolve_symbol(u8* name) -> u64;
extern fn kmod_register_module(u64 mod) -> u64;

extern fn mem_load_u8(u64 addr) -> u8;
extern fn mem_load_u32(u64 addr) -> u32;
extern fn mem_load_u64(u64 addr) -> u64;
extern fn mem_store_u8(u64 addr, u8 val) -> u64;
extern fn mem_store_u32(u64 addr, u32 val) -> u64;
extern fn mem_store_u64(u64 addr, u64 val) -> u64;

fn rd32(u64 p) -> u32 { return(mem_load_u32(p)); }
fn rd64(u64 p) -> u64 { return(mem_load_u64(p)); }
fn fits(u64 off, u64 sz, u64 total) -> i32 { if (off > total) { return(0); } if (sz > total-off) { return(0); } return(1); }
fn streq(u8* a, u8* b) -> i32 { u64 i=0; while (a[i]!=0 && b[i]!=0) { if (a[i]!=b[i]) { return(0); } i=i+1; } if (a[i]==b[i]) { return(1); } return(0); }
fn strstarts(u8* s, u8* pfx) -> i32 { u64 i=0; while (pfx[i]!=0) { if (s[i]!=pfx[i]) { return(0); } i=i+1; } return(1); }
fn atoi_simple(u8* s) -> u64 { u64 v=0; u64 i=0; while (s[i]>='0' && s[i]<='9') { v=v*10 + (u64)(s[i]-'0'); i=i+1; } return(v); }

fn cstr(u64 blob, u64 str_off, u64 str_sz, u32 off) -> u64 {
    if ((u64)off >= str_sz) { return(0); }
    u64 p = blob + str_off + off;
    u64 avail = str_sz - off;
    for (u64 i=0; i<avail; i++) { if (mem_load_u8(p+i) == 0) { return(p); } }
    return(0);
}

export fn wexp_load(u8* path, u64 data, u32 size) -> i32 {
    if (data==0 || size < P46_HEADER_SIZE) { return(-1); }
    if (mem_load_u8(data)!='P' || mem_load_u8(data+1)!='4' || mem_load_u8(data+2)!='6' || mem_load_u8(data+3)!=0) { return(-2); }
    if (mem_load_u8(data+4)!=1 || mem_load_u8(data+7)!=1) { return(-1); }
    u32 section_count = rd32(data+16);
    u64 strtab_offset = rd64(data+20);
    u64 strtab_size = rd64(data+28);
    u64 desc_end = P46_HEADER_SIZE + P46_DESC_SIZE*(u64)section_count;
    if (desc_end > (u64)size) { return(-1); }
    if (fits(strtab_offset,strtab_size,(u64)size)==0) { return(-1); }

    u32 scn = section_count; if (scn==0) { scn=1; }
    u64 secs = kmalloc((u64)scn*24);
    if (secs==0) { return(-1); }
    for (u32 i=0; i<section_count; i++) {
        u64 d = data + P46_HEADER_SIZE + (u64)i*P46_DESC_SIZE;
        u64 soff=rd64(d); u64 ssz=rd64(d+8); u32 st=rd32(d+16);
        mem_store_u64(secs + (u64)i*24, soff);
        mem_store_u64(secs + (u64)i*24 + 8, ssz);
        mem_store_u32(secs + (u64)i*24 + 16, st);
        if (fits(soff,ssz,(u64)size)==0) { kfree(secs); return(-1); }
    }

    u64 img=0; u32 img_sz=0;
    for (u32 _si=0; _si<section_count; _si++) { u64 _ss=secs+(u64)_si*24; if (mem_load_u32(_ss+16)==P46_SECTION_WEXP_IMAGE) { img=data+mem_load_u64(_ss); img_sz=(u32)mem_load_u64(_ss+8); break; } }
    if (img==0 || img_sz==0) { kfree(secs); return(-1); }

    u64 impd=0; u32 imp_sz=0;
    for (u32 _si2=0; _si2<section_count; _si2++) { u64 _ss2=secs+(u64)_si2*24; if (mem_load_u32(_ss2+16)==P46_SECTION_IMPORTS) { impd=data+mem_load_u64(_ss2); imp_sz=(u32)mem_load_u64(_ss2+8); break; } }
    u32 imp_count = 0; if (impd!=0 && imp_sz>=4) { imp_count = rd32(impd); }
    u32 tramp_cap = imp_count + 16;
    u32 tramp_off = (img_sz + 15) & ~15;
    u32 map_sz = tramp_off + tramp_cap*32;

    u64 image = kmalloc((u64)map_sz);
    if (image==0) { kfree(secs); return(-1); }
    memset(image,0,(u64)map_sz);
    memcpy(image,img,(u64)img_sz);

    u64 tr = kmalloc((u64)tramp_cap*136);
    if (tr==0) { kfree(image); kfree(secs); return(-1); }
    memset(tr,0,(u64)tramp_cap*136);
    u32 tr_n=0;

    u64 reld=0; u32 rel_sz=0;
    for (u32 _si3=0; _si3<section_count; _si3++) { u64 _ss3=secs+(u64)_si3*24; if (mem_load_u32(_ss3+16)==P46_SECTION_WEXP_RELOCS) { reld=data+mem_load_u64(_ss3); rel_sz=(u32)mem_load_u64(_ss3+8); break; } }
    if (reld!=0 && rel_sz>=4) {
        u32 rel_count = rd32(reld); u32 pos=4;
        for (u32 ri=0; ri<rel_count; ri++) {
            if (rel_sz-pos < 24) { break; }
            u64 roff=rd64(reld+pos); pos=pos+8;
            u32 rtype=rd32(reld+pos); pos=pos+4;
            u32 name_off=rd32(reld+pos); pos=pos+4;
            i64 addend=(i64)rd64(reld+pos); pos=pos+8;
            u32 need = 4; if (rtype==WEXP_RELOC_64) { need=8; }
            if (roff + (u64)need > (u64)img_sz) { continue; }
            u64 namep = cstr(data,strtab_offset,strtab_size,name_off);
            u64 target=0;
            if (namep!=0 && strstarts((u8*)namep,"@offset:")!=0) {
                target = image + atoi_simple((u8*)(namep+8));
            } else if (namep!=0) {
                
                u64 ed=0; u32 esz=0;
                for (u32 _si4=0; _si4<section_count; _si4++) { u64 _ss4=secs+(u64)_si4*24; if (mem_load_u32(_ss4+16)==P46_SECTION_EXPORTS) { ed=data+mem_load_u64(_ss4); esz=(u32)mem_load_u64(_ss4+8); break; } }
                i32 found=0;
                if (ed!=0 && esz>=4) {
                    u32 ec=rd32(ed); u32 ep=4;
                    for (u32 e=0; e<ec; e++) {
                        if (esz-ep < 33) { break; }
                        u32 en=rd32(ed+ep); ep=ep+4; ep=ep+4; ep=ep+4; u8 ek=mem_load_u8(ed+ep); ep=ep+1;
                        u64 ea=rd64(ed+ep); ep=ep+8; ep=ep+4; u32 pc=rd32(ed+ep); ep=ep+4; ep=ep+4; ep=ep+pc*4;
                        u64 enm=cstr(data,strtab_offset,strtab_size,en);
                        if (enm!=0 && ek==1 && streq((u8*)enm,(u8*)namep)!=0) { target=image+ea; found=1; break; }
                    }
                }
                if (found==0) {
                    u64 sym = kmod_resolve_symbol((u8*)namep);
                    if (sym!=0) {
                        i32 ti=-1;
                        for (u32 t=0; t<tr_n; t++) { if (streq((u8*)(tr+(u64)t*136),(u8*)namep)!=0) { ti=(i32)t; break; } }
                        if (ti<0 && tr_n<tramp_cap) {
                            ti=(i32)tr_n; tr_n=tr_n+1;
                            u64 tn=tr+(u64)ti*136;
                            memset(tn,0,128);
                            for (u64 ci=0; ci<127; ci++) { u8 c=mem_load_u8(namep+ci); mem_store_u8(tn+ci,c); if (c==0) { break; } }
                            u64 tp=image+tramp_off+(u64)ti*32;
                            mem_store_u8(tp,0x48); mem_store_u8(tp+1,0xB8);
                            for (u64 k=0; k<8; k++) { mem_store_u8(tp+2+k, (u8)((sym>>(k*8))&0xff)); }
                            mem_store_u8(tp+10,0xFF); mem_store_u8(tp+11,0xE0);
                            for (u64 k=12; k<32; k++) { mem_store_u8(tp+k,0xCC); }
                            mem_store_u64(tn+128,tp);
                        }
                        if (ti>=0) { target = mem_load_u64(tr+(u64)ti*136+128); }
                    } else {
                        print("[wexp] unresolved: "); print((u8*)namep); print("\n");
                    }
                }
            }
            if (rtype==WEXP_RELOC_64) {
                mem_store_u64(image+roff, target + (u64)addend);
            } else if (rtype==WEXP_RELOC_PC32) {
                i64 val = (i64)target + addend - (i64)(image+roff);
                mem_store_u32(image+roff, (u32)val);
            }
        }
    }

    
    u64 mod = kmalloc(256);
    if (mod==0) { kfree(tr); kfree(image); kfree(secs); return(-1); }
    memset(mod,0,256);

    for (u64 i=0; i<63; i++) { u8 c=mem_load_u8((u64)path+i); mem_store_u8(mod+i,c); if (c==0) { break; } }
    mem_store_u64(mod+64, image); 

    mem_store_u32(mod+96, map_sz); 

    u64 ed2=0; u32 esz2=0;
    for (u32 _si5=0; _si5<section_count; _si5++) { u64 _ss5=secs+(u64)_si5*24; if (mem_load_u32(_ss5+16)==P46_SECTION_EXPORTS) { ed2=data+mem_load_u64(_ss5); esz2=(u32)mem_load_u64(_ss5+8); break; } }
    if (ed2!=0 && esz2>=4) {
        u32 ec=rd32(ed2); u32 ep=4;
        for (u32 e=0; e<ec; e++) {
            if (esz2-ep < 33) { break; }
            u32 en=rd32(ed2+ep); ep=ep+4; ep=ep+4; ep=ep+4; u8 ek=mem_load_u8(ed2+ep); ep=ep+1;
            u64 ea=rd64(ed2+ep); ep=ep+8; ep=ep+4; u32 pc=rd32(ed2+ep); ep=ep+4; ep=ep+4; ep=ep+pc*4;
            u64 enm=cstr(data,strtab_offset,strtab_size,en);
            if (enm!=0 && ek==1 && (streq((u8*)enm,"module_init")!=0 || streq((u8*)enm,"init_module")!=0 || streq((u8*)enm,"_start")!=0)) {
                mem_store_u64(mod+128, image+ea); 
                break;
            }
        }
    }

    kmod_register_module(mod);
    print("[wexp] loaded "); print(path); print("\n");

    kfree(tr); kfree(secs);
    return(0);
}
