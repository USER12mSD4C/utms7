#include "../../lib/libc.h"

static void out(const char* s){ write(1,s,strlen(s)); }
static void pn(long v){ char b[24]; int i=0; if(v==0){out("0");return;} if(v<0){out("-");v=-v;} while(v>0){b[i++]='0'+(v%10);v/=10;} while(i--)write(1,&b[i],1);} 

static unsigned short f16(float x){
    union{float f; unsigned u;} v; v.f=x; unsigned sign=(v.u>>16)&0x8000u; int exp=((v.u>>23)&0xFF)-127+15; unsigned mant=v.u&0x7FFFFFu;
    if(exp<=0) return (unsigned short)sign;
    if(exp>=31) return (unsigned short)(sign|0x7C00u);
    return (unsigned short)(sign|(exp<<10)|(mant>>13));
}
static float f16f(unsigned short h){
    unsigned sign=(h&0x8000u)<<16; unsigned exp=(h>>10)&0x1F; unsigned mant=h&0x3FF;
    unsigned u;
    if(exp==0){ if(mant==0) u=sign; else { exp=127-15+1; while((mant&0x400)==0){mant<<=1;exp--; } mant&=0x3FF; u=sign|(exp<<23)|(mant<<13);} }
    else if(exp==31) u=sign|0x7F800000u|(mant<<13);
    else u=sign|((exp+(127-15))<<23)|(mant<<13);
    union{unsigned u; float f;} v; v.u=u; return v.f;
}

int main(int argc,char**argv){
    (void)argc;(void)argv;
    int fails=0;
    int ha=utms_ai_buf_create(8, AI_DTYPE_F16);
    int hb=utms_ai_buf_create(8, AI_DTYPE_F16);
    int ho=utms_ai_buf_create(8, AI_DTYPE_F16);
    if(ha<=0||hb<=0||ho<=0){ out("aitest: alloc fail\n"); return 1; }
    unsigned short a[4]={f16(1),f16(2),f16(3),f16(4)};
    unsigned short b[4]={f16(5),f16(6),f16(7),f16(8)};
    if(utms_ai_buf_write(ha,0,a,8)!=8) fails++;
    if(utms_ai_buf_write(hb,0,b,8)!=8) fails++;
    if(utms_ai_add_f16(ha,hb,ho,4)!=4) fails++;
    unsigned short o[4]={0};
    if(utms_ai_buf_read(ho,0,o,8)!=8) fails++;
    if(f16f(o[0])<5.9f||f16f(o[0])>6.1f) fails++;
    if(f16f(o[3])<11.9f||f16f(o[3])>12.1f) fails++;

    /* gemm 2x2 * 2x2 */
    int hmA=utms_ai_buf_create(8,AI_DTYPE_F16), hmB=utms_ai_buf_create(8,AI_DTYPE_F16), hmO=utms_ai_buf_create(8,AI_DTYPE_F16);
    unsigned short A[4]={f16(1),f16(2),f16(3),f16(4)};
    unsigned short Bm[4]={f16(5),f16(6),f16(7),f16(8)};
    utms_ai_buf_write(hmA,0,A,8); utms_ai_buf_write(hmB,0,Bm,8);
    if(utms_ai_gemm_f16_f32(hmA,hmB,hmO,2,2,2)!=4) fails++;
    unsigned short Om[4]={0}; utms_ai_buf_read(hmO,0,Om,8);
    if(f16f(Om[0])<18.9f||f16f(Om[0])>19.1f) fails++; /* 1*5+2*7=19 */
    if(f16f(Om[3])<49.9f||f16f(Om[3])>50.1f) fails++; /* 3*6+4*8=50 */

    utms_ai_buf_destroy(ha); utms_ai_buf_destroy(hb); utms_ai_buf_destroy(ho);
    utms_ai_buf_destroy(hmA); utms_ai_buf_destroy(hmB); utms_ai_buf_destroy(hmO);
    out("aitest: "); if(fails==0){out("PASSED\n"); return 0;} out("FAILED "); pn(fails); out("\n"); return 1;
}
