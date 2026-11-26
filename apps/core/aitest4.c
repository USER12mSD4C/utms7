#include "../../lib/libc.h"
static unsigned short f16(float x){ union{float f;unsigned u;}v;v.f=x; unsigned s=(v.u>>16)&0x8000u; int e=((v.u>>23)&0xFF)-127+15; unsigned m=v.u&0x7FFFFFu; if(e<=0)return (unsigned short)s; if(e>=31)return (unsigned short)(s|0x7C00u); return (unsigned short)(s|(e<<10)|(m>>13)); }
static float f16f(unsigned short h){ unsigned s=(h&0x8000u)<<16,e=(h>>10)&0x1F,m=h&0x3FF,u; if(e==0){if(m==0)u=s;else{e=127-15+1;while((m&0x400)==0){m<<=1;e--; }m&=0x3FF;u=s|(e<<23)|(m<<13);}} else if(e==31)u=s|0x7F800000u|(m<<13); else u=s|((e+(127-15))<<23)|(m<<13); union{unsigned u;float f;}v;v.u=u;return v.f; }
int main(void){
    int fails=0;
    int hv=utms_ai_buf_create(2,AI_DTYPE_F16);
    int hi=utms_ai_buf_create(2,AI_DTYPE_F16);
    int hs=utms_ai_buf_create(2,AI_DTYPE_F16);
    unsigned short V[1]={f16(0.0f)}, I[1]={f16(1.2f)}, S[1]={0};
    utms_ai_buf_write(hv,0,V,2); utms_ai_buf_write(hi,0,I,2); utms_ai_buf_write(hs,0,S,2);
    unsigned int p1=((unsigned int)f16(1.0f)<<16)|f16(0.9f);
    unsigned int p2=((unsigned int)f16(0.0f)<<16)|f16(0.0f);
    long rc=utms_ai_snn_lif_step_f16(hv,hi,hs,1,p1,p2);
    utms_ai_buf_read(hs,0,S,2); utms_ai_buf_read(hv,0,V,2);
    if(rc!=1) fails++;
    if(!(f16f(S[0])>0.5f)) fails++;
    utms_ai_buf_destroy(hv); utms_ai_buf_destroy(hi); utms_ai_buf_destroy(hs);

    int hw=utms_ai_buf_create(2,AI_DTYPE_F16), hg=utms_ai_buf_create(2,AI_DTYPE_F16);
    unsigned short W[1]={f16(1.0f)}, G[1]={f16(0.5f)};
    utms_ai_buf_write(hw,0,W,2); utms_ai_buf_write(hg,0,G,2);
    long rc2=utms_ai_sgd_step_f16(hw,hg,1,f16(0.1f));
    utms_ai_buf_read(hw,0,W,2);
    if(rc2!=1) fails++;
    if(!(f16f(W[0])>0.94f && f16f(W[0])<0.96f)) fails++;
    utms_ai_buf_destroy(hw); utms_ai_buf_destroy(hg);

    printf("aitest4: %s\n", fails==0?"PASSED":"FAILED");
    return fails==0?0:1;
}
