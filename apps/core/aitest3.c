#include "../../lib/libc.h"
static unsigned short f16(float x){ union{float f;unsigned u;}v;v.f=x; unsigned s=(v.u>>16)&0x8000u; int e=((v.u>>23)&0xFF)-127+15; unsigned m=v.u&0x7FFFFFu; if(e<=0)return (unsigned short)s; if(e>=31)return (unsigned short)(s|0x7C00u); return (unsigned short)(s|(e<<10)|(m>>13)); }
static float f16f(unsigned short h){ unsigned s=(h&0x8000u)<<16,e=(h>>10)&0x1F,m=h&0x3FF,u; if(e==0){if(m==0)u=s;else{e=127-15+1;while((m&0x400)==0){m<<=1;e--; }m&=0x3FF;u=s|(e<<23)|(m<<13);}} else if(e==31)u=s|0x7F800000u|(m<<13); else u=s|((e+(127-15))<<23)|(m<<13); union{unsigned u;float f;}v;v.u=u;return v.f; }
int main(void){
    int fails=0;
    int hl=utms_ai_buf_create(4,AI_DTYPE_F16);
    int hlo=utms_ai_buf_create(2,AI_DTYPE_F16);
    int hg=utms_ai_buf_create(4,AI_DTYPE_F16);
    unsigned short L[2]={f16(2.0f),f16(0.0f)};
    utms_ai_buf_write(hl,0,L,4);
    long rc=utms_ai_cross_entropy_f16(hl,0,2,hlo,hg);
    unsigned short loss=0,g0=0,g1=0; utms_ai_buf_read(hlo,0,&loss,2); utms_ai_buf_read(hg,0,&g0,2); utms_ai_buf_read(hg,2,&g1,2);
    float lf=f16f(loss), g0f=f16f(g0), g1f=f16f(g1);
    printf("CE rc=%d l=%d g0=%d g1=%d\n",(int)rc,(int)(lf*1000),(int)(g0f*1000),(int)(g1f*1000));
    if(rc!=0) fails++;
    if(!(lf>0.05f && lf<0.25f)) fails++;
    if(!(g0f>-0.20f && g0f<-0.05f)) fails++;
    if(!(g1f>0.05f && g1f<0.20f)) fails++;
    utms_ai_buf_destroy(hl); utms_ai_buf_destroy(hlo); utms_ai_buf_destroy(hg);

    int hw=utms_ai_buf_create(2,AI_DTYPE_F16), hgr=utms_ai_buf_create(2,AI_DTYPE_F16), hm=utms_ai_buf_create(2,AI_DTYPE_F16), hv=utms_ai_buf_create(2,AI_DTYPE_F16);
    unsigned short W[1]={f16(1.0f)}, G[1]={f16(0.1f)}, M[1]={f16(0)}, V[1]={f16(0)};
    utms_ai_buf_write(hw,0,W,2); utms_ai_buf_write(hgr,0,G,2); utms_ai_buf_write(hm,0,M,2); utms_ai_buf_write(hv,0,V,2);
    long rc2=utms_ai_adam_step_f16(hw,hgr,hm,hv,1,f16(0.001f));
    utms_ai_buf_read(hw,0,W,2);
    float wf=f16f(W[0]);
    printf("AD rc=%d w=%d fails=%d\n",(int)rc2,(int)(wf*1000),fails);
    if(rc2!=1) fails++;
    if(!(wf < 1.0f && wf > -1.0f)) fails++;
    utms_ai_buf_destroy(hw); utms_ai_buf_destroy(hgr); utms_ai_buf_destroy(hm); utms_ai_buf_destroy(hv);

    printf("aitest3: %s\n", fails==0?"PASSED":"FAILED");
    return fails==0?0:1;
}
