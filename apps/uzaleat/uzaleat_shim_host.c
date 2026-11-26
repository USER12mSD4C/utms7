/* Host-buildable copy of the ULEAT2 converter/info logic. Keep in sync with uzaleat_shim.c core. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <sys/stat.h>

#define UZALEAT_MAGIC_UL2 0x00324C55u
#define UZALEAT_MAGIC_ULEAT 0x554C4541u
#define UZALEAT_ULEAT2_VERSION 1u
enum uz_dtype { UZ_DTYPE_F16=1,UZ_DTYPE_I8=2,UZ_DTYPE_I4=3,UZ_DTYPE_BF16=4,UZ_DTYPE_F32_LEGACY=16 };

typedef struct { uint32_t magic,version,flags,n_tensors,n_meta,reserved; uint64_t tensor_table_off,meta_off,data_off,total_size; } uz_u2_header_t;
typedef struct { uint32_t name_off,name_len,dtype,ndim; uint64_t dims[8]; uint64_t data_off,data_bytes; uint32_t quant_group,flags; } uz_u2_tensor_t;
typedef struct { uint32_t key_off,key_len,val_off,val_len; } uz_u2_meta_t;

static uint32_t rd_u32_le(const uint8_t* p){ return (uint32_t)p[0]|((uint32_t)p[1]<<8)|((uint32_t)p[2]<<16)|((uint32_t)p[3]<<24); }
static uint64_t rd_u64_le(const uint8_t* p){ return (uint64_t)rd_u32_le(p)|((uint64_t)rd_u32_le(p+4)<<32); }
static int read_file(const char* path,uint8_t** out,size_t* out_len){ *out=NULL;*out_len=0; FILE*f=fopen(path,"rb"); if(!f) return -1; fseek(f,0,SEEK_END); long sz=ftell(f); fseek(f,0,SEEK_SET); if(sz<0){fclose(f);return -1;} uint8_t*buf=(uint8_t*)malloc((size_t)sz?sz:1); if(!buf){fclose(f);return -1;} if(sz>0 && fread(buf,1,(size_t)sz,f)!=(size_t)sz){free(buf);fclose(f);return -1;} fclose(f); *out=buf; *out_len=(size_t)sz; return 0; }
static int write_file(const char* path,const uint8_t* data,size_t len){ FILE*f=fopen(path,"wb"); if(!f) return -1; if(len>0 && fwrite(data,1,len,f)!=len){fclose(f);return -1;} fclose(f); return 0; }
static uint16_t f32_to_f16(float v){ union{float f; uint32_t u;}x; x.f=v; uint32_t u=x.u, sign=(u>>16)&0x8000u, mant=u&0x007fffffu; int32_t exp=(int32_t)((u>>23)&0xff)-127+15;
 if(exp>=0x1f){ if(exp==128+15 && mant) return (uint16_t)(sign|0x7e00u); return (uint16_t)(sign|0x7c00u);} 
 if(exp<=0){ if(exp<-10) return (uint16_t)sign; mant=(mant|0x00800000u)>>(1-exp); if(mant&0x00001000u) mant+=0x00002000u; return (uint16_t)(sign|(mant>>13)); }
 if(mant&0x00001000u){ mant+=0x00002000u; if(mant&0x00800000u){ mant=0; exp++; if(exp>=0x1f) return (uint16_t)(sign|0x7c00u);} }
 return (uint16_t)(sign|(((uint32_t)exp&0x1f)<<10)|(mant>>13)); }

int uz_uleat_to_uleat2(const char* in_path,const char* out_path){
 uint8_t* in=NULL; size_t in_len=0; if(read_file(in_path,&in,&in_len)<0) return -1; if(in_len<24){free(in);return -2;}
 uint32_t magic=rd_u32_le(in); if(magic!=UZALEAT_MAGIC_ULEAT){free(in);return -3;}
 uint64_t tensor_count=rd_u64_le(in+8), meta_count=rd_u64_le(in+16); size_t off=24;
 typedef struct{uint32_t k_off,k_len,v_off,v_len; uint8_t type;} meta_tmp_t;
 meta_tmp_t* metas=(meta_tmp_t*)calloc(meta_count?meta_count:1,sizeof(meta_tmp_t)); if(!metas){free(in);return -4;}
 for(uint64_t i=0;i<meta_count;i++){ if(off+4>in_len){free(metas);free(in);return -5;} uint32_t kl=rd_u32_le(in+off); off+=4; if(off+kl+1+8>in_len){free(metas);free(in);return -5;} metas[i].k_off=(uint32_t)off; metas[i].k_len=kl; off+=kl; metas[i].type=in[off++]; uint64_t vl=rd_u64_le(in+off); off+=8; if(off+vl>in_len){free(metas);free(in);return -5;} metas[i].v_off=(uint32_t)off; metas[i].v_len=(uint32_t)vl; off+=(size_t)vl; }
 typedef struct{uint32_t name_off,name_len,nd; uint64_t dims[8]; uint64_t f32_off,f32_bytes;} ten_tmp_t;
 ten_tmp_t* tens=(ten_tmp_t*)calloc(tensor_count?tensor_count:1,sizeof(ten_tmp_t)); if(!tens){free(metas);free(in);return -4;}
 for(uint64_t i=0;i<tensor_count;i++){ if(off+4>in_len){free(tens);free(metas);free(in);return -6;} uint32_t nl=rd_u32_le(in+off); off+=4; if(off+nl+4>in_len){free(tens);free(metas);free(in);return -6;} tens[i].name_off=(uint32_t)off; tens[i].name_len=nl; off+=nl; tens[i].nd=rd_u32_le(in+off); off+=4; if(tens[i].nd>8){free(tens);free(metas);free(in);return -6;} uint64_t count=1; for(uint32_t d=0;d<8;d++) tens[i].dims[d]=0; for(uint32_t d=0;d<tens[i].nd;d++){ if(off+8>in_len){free(tens);free(metas);free(in);return -6;} tens[i].dims[d]=rd_u64_le(in+off); off+=8; count*=tens[i].dims[d]?tens[i].dims[d]:1; } tens[i].f32_off=(uint64_t)off; tens[i].f32_bytes=count*4; if(off+tens[i].f32_bytes>in_len){free(tens);free(metas);free(in);return -6;} off+=(size_t)tens[i].f32_bytes; }
 size_t header_sz=sizeof(uz_u2_header_t), tensor_table_sz=sizeof(uz_u2_tensor_t)*(size_t)tensor_count, meta_table_sz=sizeof(uz_u2_meta_t)*(size_t)meta_count;
 size_t names_sz=0; for(uint64_t i=0;i<tensor_count;i++) names_sz+=tens[i].name_len+1; for(uint64_t i=0;i<meta_count;i++) names_sz+=metas[i].k_len+1+metas[i].v_len;
 size_t data_sz=0; for(uint64_t i=0;i<tensor_count;i++) data_sz+=(size_t)(tens[i].f32_bytes/2);
 size_t tensor_table_off=header_sz, meta_off=tensor_table_off+tensor_table_sz, blob_off=meta_off+meta_table_sz, data_off2=blob_off+names_sz, total=data_off2+data_sz;
 uint8_t* out=(uint8_t*)calloc(total?total:1,1); if(!out){free(tens);free(metas);free(in);return -4;}
 uz_u2_header_t hdr; memset(&hdr,0,sizeof(hdr)); hdr.magic=UZALEAT_MAGIC_UL2; hdr.version=UZALEAT_ULEAT2_VERSION; hdr.n_tensors=(uint32_t)tensor_count; hdr.n_meta=(uint32_t)meta_count; hdr.tensor_table_off=tensor_table_off; hdr.meta_off=meta_off; hdr.data_off=data_off2; hdr.total_size=total; memcpy(out,&hdr,sizeof(hdr));
 size_t blob_cur=blob_off, data_cur=data_off2;
 for(uint64_t i=0;i<tensor_count;i++){ uz_u2_tensor_t te; memset(&te,0,sizeof(te)); te.name_off=(uint32_t)blob_cur; te.name_len=tens[i].name_len; memcpy(out+blob_cur,in+tens[i].name_off,tens[i].name_len); blob_cur+=tens[i].name_len; out[blob_cur++]=0; te.dtype=UZ_DTYPE_F16; te.ndim=tens[i].nd; for(uint32_t d=0;d<8;d++) te.dims[d]=tens[i].dims[d]; te.data_off=(uint64_t)data_cur; te.data_bytes=tens[i].f32_bytes/2; uint64_t n=tens[i].f32_bytes/4; for(uint64_t j=0;j<n;j++){ uint32_t u=rd_u32_le(in+(size_t)tens[i].f32_off+j*4); union{uint32_t u; float f;}fv; fv.u=u; uint16_t h=f32_to_f16(fv.f); out[data_cur++]=(uint8_t)(h&0xff); out[data_cur++]=(uint8_t)((h>>8)&0xff);} memcpy(out+tensor_table_off+i*sizeof(uz_u2_tensor_t),&te,sizeof(te)); }
 for(uint64_t i=0;i<meta_count;i++){ uz_u2_meta_t me; memset(&me,0,sizeof(me)); me.key_off=(uint32_t)blob_cur; me.key_len=metas[i].k_len; memcpy(out+blob_cur,in+metas[i].k_off,metas[i].k_len); blob_cur+=metas[i].k_len; out[blob_cur++]=0; me.val_off=(uint32_t)blob_cur; me.val_len=metas[i].v_len; memcpy(out+blob_cur,in+metas[i].v_off,metas[i].v_len); blob_cur+=metas[i].v_len; memcpy(out+meta_off+i*sizeof(uz_u2_meta_t),&me,sizeof(me)); }
 int rc=write_file(out_path,out,total); free(out); free(tens); free(metas); free(in); return rc;
}

int uz_uleat2_info(const char* path){ uint8_t* buf=NULL; size_t len=0; if(read_file(path,&buf,&len)<0) return -1; if(len<sizeof(uz_u2_header_t)){free(buf);return -2;} uz_u2_header_t hdr; memcpy(&hdr,buf,sizeof(hdr)); if(hdr.magic!=UZALEAT_MAGIC_UL2){free(buf);return -3;} printf("uleat2 magic=UL2 version=%u tensors=%u meta=%u total=%llu\n", hdr.version,hdr.n_tensors,hdr.n_meta,(unsigned long long)hdr.total_size); for(uint32_t i=0;i<hdr.n_tensors && i<64;i++){ uz_u2_tensor_t te; memcpy(&te,buf+(size_t)hdr.tensor_table_off+i*sizeof(te),sizeof(te)); char name[128]; uint32_t nl=te.name_len<127?te.name_len:127; memcpy(name,buf+te.name_off,nl); name[nl]=0; printf("  [%u] %s dtype=%u nd=%u bytes=%llu dims=", i,name,te.dtype,te.ndim,(unsigned long long)te.data_bytes); for(uint32_t d=0;d<te.ndim&&d<8;d++) printf("%llu%s",(unsigned long long)te.dims[d], d+1<te.ndim?"x":""); printf("\n"); } free(buf); return 0; }
