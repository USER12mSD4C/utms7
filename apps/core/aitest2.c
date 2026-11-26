#include "../../lib/libc.h"
static void out(const char*s){write(1,s,strlen(s));}
static unsigned short f16(float x){ union{float f;unsigned u;}v;v.f=x; unsigned s=(v.u>>16)&0x8000u; int e=((v.u>>23)&0xFF)-127+15; unsigned m=v.u&0x7FFFFFu; if(e<=0)return (unsigned short)s; if(e>=31)return (unsigned short)(s|0x7C00u); return (unsigned short)(s|(e<<10)|(m>>13)); }
static float f16f(unsigned short h){ unsigned s=(h&0x8000u)<<16,e=(h>>10)&0x1F,m=h&0x3FF,u; if(e==0){if(m==0)u=s;else{e=127-15+1;while((m&0x400)==0){m<<=1;e--; }m&=0x3FF;u=s|(e<<23)|(m<<13);}} else if(e==31)u=s|0x7F800000u|(m<<13); else u=s|((e+(127-15))<<23)|(m<<13); union{unsigned u;float f;}v;v.u=u;return v.f; }
int main(void){
    int fails=0;
    int hw=utms_ai_buf_create(8,AI_DTYPE_I8);
    int hx=utms_ai_buf_create(8,AI_DTYPE_F16);
    int hs=utms_ai_buf_create(4,AI_DTYPE_F16);
    int ho=utms_ai_buf_create(4,AI_DTYPE_F16);
    signed char W[8]={1,2,3,4,  1,0,-1,0};
    unsigned short X[4]={f16(1),f16(1),f16(1),f16(1)};
    unsigned short S[2]={f16(1),f16(1)};
    utms_ai_buf_write(hw,0,W,8); utms_ai_buf_write(hx,0,X,8); utms_ai_buf_write(hs,0,S,4);
    long rc=utms_ai_gemv_q8_f16(hw,hx,hs,ho,4,2);
    unsigned short O[2]={0}; utms_ai_buf_read(ho,0,O,4);
    if(rc!=2) fails++;
    if(f16f(O[0])<9.5f||f16f(O[0])>10.5f) fails++;
    if(f16f(O[1])>-0.5f&&f16f(O[1])<0.5f){} else fails++;
    utms_ai_buf_destroy(hw); utms_ai_buf_destroy(hx); utms_ai_buf_destroy(hs); utms_ai_buf_destroy(ho);

    int hw4=utms_ai_buf_create(2,AI_DTYPE_I4);
    int hx4=utms_ai_buf_create(8,AI_DTYPE_F16);
    int hs4=utms_ai_buf_create(2,AI_DTYPE_F16);
    int ho4=utms_ai_buf_create(2,AI_DTYPE_F16);
    unsigned char W4[2]={ (unsigned char)((1+8) | ((2+8)<<4)), (unsigned char)((3+8)|((4+8)<<4)) };
    unsigned short X4[4]={f16(1),f16(1),f16(1),f16(1)};
    unsigned short S4[1]={f16(1)};
    utms_ai_buf_write(hw4,0,W4,2); utms_ai_buf_write(hx4,0,X4,8); utms_ai_buf_write(hs4,0,S4,2);
    if(utms_ai_gemv_q4_f16(hw4,hx4,hs4,ho4,4,1)!=1) fails++;
    unsigned short O4[1]={0}; utms_ai_buf_read(ho4,0,O4,2);
    if(f16f(O4[0])<9.5f||f16f(O4[0])>10.5f) fails++;
    utms_ai_buf_destroy(hw4); utms_ai_buf_destroy(hx4); utms_ai_buf_destroy(hs4); utms_ai_buf_destroy(ho4);

    /* Q8 grouped-scale GEMV: gs=4, 1x4, scale [1.0] */
    int hwg=utms_ai_buf_create(4,AI_DTYPE_I8);
    int hxg=utms_ai_buf_create(8,AI_DTYPE_F16);
    int hsg=utms_ai_buf_create(2,AI_DTYPE_F16);
    int hog=utms_ai_buf_create(2,AI_DTYPE_F16);
    signed char WG[4]={1,2,3,4}; unsigned short XG[4]={f16(1),f16(1),f16(1),f16(1)}; unsigned short SG[1]={f16(0.5f)};
    utms_ai_buf_write(hwg,0,WG,4); utms_ai_buf_write(hxg,0,XG,8); utms_ai_buf_write(hsg,0,SG,2);
    if(utms_ai_gemv_q8_f16_gs(hwg,hxg,hsg,hog,4,1,4)!=1) fails++;
    unsigned short OG[1]={0}; utms_ai_buf_read(hog,0,OG,2);
    if(f16f(OG[0])<4.5f||f16f(OG[0])>5.5f) fails++;
    utms_ai_buf_destroy(hwg); utms_ai_buf_destroy(hxg); utms_ai_buf_destroy(hsg); utms_ai_buf_destroy(hog);

    out("aitest2: "); if(fails==0){out("PASSED\n"); return 0;} out("FAILED\n"); return 1;
}
