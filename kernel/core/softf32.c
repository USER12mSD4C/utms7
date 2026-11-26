// Minimal soft-float f32 for kernel (no SSE). Enough for AI tensor ABI.
// Not a full IEEE754 implementation; handles normal cases used by GEMM/norm/softmax.
#include "softf32.h"

u32 sf32_from_f16(u16 h) {
    u32 sign = ((u32)h & 0x8000u) << 16;
    u32 exp  = (h >> 10) & 0x1Fu;
    u32 mant = (u32)h & 0x03FFu;
    if (exp == 0) {
        if (mant == 0) return sign;
        exp = 127 - 15 + 1;
        while ((mant & 0x0400u) == 0) { mant <<= 1; exp--; }
        mant &= 0x03FFu;
        return sign | (exp << 23) | (mant << 13);
    }
    if (exp == 31) return sign | 0x7F800000u | (mant << 13);
    return sign | ((exp + (127 - 15)) << 23) | (mant << 13);
}

u16 sf32_to_f16(u32 f) {
    u32 sign = (f >> 16) & 0x8000u;
    u32 exp  = (f >> 23) & 0xFFu;
    u32 mant = f & 0x007FFFFFu;
    if (exp == 0xFFu) return (u16)(sign | 0x7C00u | (mant ? ((mant >> 13) | 1u) : 0));
    int ne = (int)exp - 127 + 15;
    if (ne >= 31) return (u16)(sign | 0x7C00u);
    if (ne <= 0) {
        if (ne < -10) return (u16)sign;
        mant |= 0x00800000u;
        u32 shift = (u32)(14 - ne);
        u16 hm = (u16)(mant >> shift);
        if (shift > 0 && ((mant >> (shift - 1)) & 1u)) hm++;
        return (u16)(sign | hm);
    }
    u16 he = (u16)(ne << 10);
    u16 hm = (u16)(mant >> 13);
    if (mant & 0x00001000u) { hm++; if (hm == 0x0400u) { hm = 0; he = (u16)((ne + 1) << 10); if (ne + 1 >= 31) return (u16)(sign | 0x7C00u); } }
    return (u16)(sign | he | (hm & 0x03FFu));
}

static inline int sf32_is_zero(u32 a) { return (a & 0x7FFFFFFFu) == 0; }

static u32 sf32_pack(int sign, int exp, u32 mant) {
    if (mant == 0) return (u32)(sign << 31);
    while (mant >= 0x01000000u) { mant >>= 1; exp++; }
    while (mant < 0x00800000u) { mant <<= 1; exp--; if (exp <= -150) return (u32)(sign<<31); }
    if (exp >= 255) return (u32)(sign << 31) | 0x7F800000u;
    if (exp <= 0) { mant >>= (1 - exp); exp = 0; if (mant==0) return (u32)(sign<<31); }
    return ((u32)sign << 31) | ((u32)exp << 23) | (mant & 0x007FFFFFu);
}

u32 sf32_add(u32 a, u32 b) {
    int sa=a>>31, sb=b>>31;
    int ea=(a>>23)&0xFF, eb=(b>>23)&0xFF;
    u32 ma=a&0x007FFFFFu, mb=b&0x007FFFFFu;
    if (ea==0xFF) return a; if (eb==0xFF) return b;
    if (ea) ma|=0x00800000u; else ea=1;
    if (eb) mb|=0x00800000u; else eb=1;
    if (ea>eb) { int d=ea-eb; mb = d>=32?0:(mb>>d); eb=ea; }
    else if (eb>ea) { int d=eb-ea; ma = d>=32?0:(ma>>d); ea=eb; }
    int sign, exp=ea; u32 mant;
    if (sa==sb) { sign=sa; mant=ma+mb; }
    else if (ma>=mb) { sign=sa; mant=ma-mb; }
    else { sign=sb; mant=mb-ma; }
    return sf32_pack(sign, exp, mant);
}

u32 sf32_mul(u32 a, u32 b) {
    int sa=a>>31, sb=b>>31;
    int ea=(a>>23)&0xFF, eb=(b>>23)&0xFF;
    u32 ma=a&0x007FFFFFu, mb=b&0x007FFFFFu;
    if (ea==0xFF || eb==0xFF) return ((u32)(sa^sb)<<31)|0x7F800000u;
    if (ea==0 || (a&0x7FFFFFFFu)==0) return 0;
    if (eb==0 || (b&0x7FFFFFFFu)==0) return 0;
    ma|=0x00800000u; mb|=0x00800000u;
    u64 m=(u64)ma*(u64)mb;
    int exp=ea+eb-127;
    u32 mant;
    if (m & (1ULL<<47)) { mant=(u32)(m>>24); exp++; }
    else { mant=(u32)(m>>23); }
    /* round bit */
    if (m & (1ULL<<22)) mant++;
    return sf32_pack(sa^sb, exp, mant);
}

u32 sf32_div(u32 a, u32 b) {
    int sa=a>>31, sb=b>>31;
    int ea=(a>>23)&0xFF, eb=(b>>23)&0xFF;
    u32 ma=a&0x007FFFFFu, mb=b&0x007FFFFFu;
    if ((b&0x7FFFFFFFu)==0) return ((u32)(sa^sb)<<31)|0x7F800000u;
    if ((a&0x7FFFFFFFu)==0) return 0;
    if (ea==0xFF) return a;
    ma|=0x00800000u; mb|=0x00800000u;
    int exp=ea-eb+127;
    u64 num=((u64)ma)<<23;
    u32 mant=(u32)(num/mb);
    return sf32_pack(sa^sb, exp, mant);
}

u32 sf32_sqrt(u32 a) {
    if ((a>>31) || (a&0x7FFFFFFFu)==0) return 0;
    int e=(a>>23)&0xFF; if (e==0xFF) return a;
    /* Newton-Raphson: x = 0.5*(x + a/x), 4 iterations in softf32 */
    u32 x = a;
    /* initial guess: halve exponent */
    x = (x >> 1) + 0x1FC00000u;
    for (int i=0;i<4;i++) x = sf32_mul(0x3F000000u, sf32_add(x, sf32_div(a,x)));
    return x;
}

int sf32_gt(u32 a, u32 b) {
    int sa=a>>31,sb=b>>31;
    if (sa!=sb) return sa==0 && (a&0x7FFFFFFFu || b&0x7FFFFFFFu);
    if (sa==0) return (a&0x7FFFFFFFu) > (b&0x7FFFFFFFu);
    return (a&0x7FFFFFFFu) < (b&0x7FFFFFFFu);
}

u32 sf32_from_i32(i32 v) {
    if (v==0) return 0;
    u32 sign = v<0?1:0; u32 m = v<0?(u32)(-v):(u32)v;
    int e=127+23;
    while (m>=0x01000000u) { m>>=1; e++; }
    while (m<0x00800000u) { m<<=1; e--; }
    return sf32_pack(sign,e,m);
}

u32 sf32_sub(u32 a, u32 b) { return sf32_add(a, b ^ 0x80000000u); }
int sf32_lt(u32 a, u32 b) { return sf32_gt(b, a); }

u32 sf32_log(u32 a) {
    /* natural log. a must be > 0. */
    int e = ((int)(a>>23)&0xFF) - 127;
    u32 m = (a & 0x007FFFFFu) | 0x3F800000u; /* [1,2) */
    /* log(m) ~ 2*sum_{k>=0 odd} (1/(k) * ((m-1)/(m+1))^k) , use 3 terms on y=(m-1)/(m+1) */
    u32 one = 0x3F800000u, two = 0x40000000u;
    u32 y = sf32_div(sf32_sub(m,one), sf32_add(m,one));
    u32 y2 = sf32_mul(y,y);
    u32 p = sf32_add(one, sf32_mul(y2, 0x3EAAAAABu)); /* 1/3 */
    p = sf32_add(p, sf32_mul(sf32_mul(y2,y2), 0x3E4CCCCDu)); /* 1/5 */
    u32 ln_m = sf32_mul(two, sf32_mul(y, p));
    u32 ln2 = 0x3F317218u; /* 0.69314718056 */
    return sf32_add(sf32_mul(sf32_from_i32(e), ln2), ln_m);
}

/* exp approximation for softmax/silu range: clamp to [-20,20] */
u32 sf32_exp(u32 a) {
    int sign=a>>31; int e=(a>>23)&0xFF; u32 m=a&0x007FFFFFu;
    if (e==0xFF) return sign?0:0x7F800000u;
    if (e==0 && m==0) return 0x3F800000u; /* 1.0 */
    /* convert to fixed-point-like rough float via simple range reduction */
    /* Use polynomial on x in float-ish: crude but sufficient for softmax stability */
    /* For now: if very negative return ~0, if very positive return big */
    /* Build rough value by interpreting; easier: use integer approx */
    float_approx: ;
    /* fallback: simple 2^k * polynomial using integer mantissa math */
    /* x = a as float; compute k=round(x/ln2), r=x-k*ln2, exp(r) ~ 1+r+r2/2+r3/6+r4/24 */
    /* Implement with sf32 ops */
    const u32 LN2 = 0x3F317218u; /* 0.693147 */
    const u32 INV_LN2 = 0x3FB8AA3Bu; /* 1.442695 */
    u32 ax = a & 0x7FFFFFFFu;
    /* clamp */
    if (sf32_gt(ax, 0x41A00000u)) return sign?0:0x7F800000u; /* 20 */
    u32 kf = sf32_mul(ax, INV_LN2);
    /* round kf to int */
    int ki; {
        int ke=(kf>>23)&0xFF; u32 km=kf&0x7FFFFF; if(ke==0){ki=0;} else { km|=0x800000; int sh=ke-127-23; if(sh>=0) ki=(int)(km<<sh); else { int rsh=-sh; ki=(int)(km>>rsh); if(rsh>0 && (km>>(rsh-1))&1) ki++; } }
    }
    if (sign) ki = -ki;
    /* r = a - ki*ln2 */
    u32 kfs = sf32_from_i32(ki);
    u32 r = sf32_add(a, (kfs & 0x80000000u) ? (kfs & 0x7FFFFFFFu) : (kfs | 0x80000000u)); /* a - ki*ln2 = a + (-ki*ln2) simpler: */
    r = sf32_add(a, sf32_mul(sf32_from_i32(-ki), LN2));
    /* poly: 1 + r*(1 + r*(0.5 + r*(1/6 + r/24))) */
    const u32 C1=0x3F800000u, C05=0x3F000000u, C16=0x3E2AAAABu, C24=0x3D2AAAABu;
    u32 p = sf32_add(C16, sf32_mul(r, C24));
    p = sf32_add(C05, sf32_mul(r,p));
    p = sf32_add(C1, sf32_mul(r,p));
    p = sf32_add(C1, sf32_mul(r,p));
    /* scale by 2^ki */
    int pe=(p>>23)&0xFF; if(pe==0||pe==0xFF) return p;
    int ne=pe+ki; if(ne<=0) return 0; if(ne>=255) return 0x7F800000u;
    return (p&0x807FFFFFu)|((u32)ne<<23);
}
