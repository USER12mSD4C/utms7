// Smoke test for the Wand-backed UTMS math/sort syscalls on real hardware.
#include "../../lib/libc.h"

static void out(const char* s) { write(1, s, strlen(s)); }

static void put_num(long v) {
    char buf[24];
    int i = 0;
    if (v == 0) { out("0"); return; }
    if (v < 0) { out("-"); v = -v; }
    while (v > 0) { buf[i++] = '0' + (v % 10); v /= 10; }
    while (i-- > 0) write(1, &buf[i], 1);
}

int main(int argc, char** argv) {
    (void)argc; (void)argv;
    int fails = 0;

    unsigned int a[8] = {9, 3, 7, 1, 8, 2, 6, 4};
    unsigned int expect_a[8] = {1, 2, 3, 4, 6, 7, 8, 9};
    long rc = utms_sort_u32(a, 8);
    if (rc != 8) fails++;
    for (unsigned i = 0; i < 8; i++) if (a[i] != expect_a[i]) fails++;

    int b[6] = {-5, 9, 0, -100, 42, 7};
    int expect_b[6] = {-100, -5, 0, 7, 9, 42};
    rc = utms_sort_i32(b, 6);
    if (rc != 6) fails++;
    for (unsigned i = 0; i < 6; i++) if (b[i] != expect_b[i]) fails++;

    unsigned long long keys[5] = {7, 2, 9, 2, 4};
    unsigned int vals[5] = {0, 1, 2, 3, 4};
    unsigned long long expect_k[5] = {2, 2, 4, 7, 9};
    unsigned int expect_v[5] = {1, 3, 4, 0, 2};
    rc = utms_sort_pairs(keys, vals, 5);
    if (rc != 5) fails++;
    for (unsigned i = 0; i < 5; i++) {
        if (keys[i] != expect_k[i] || vals[i] != expect_v[i]) fails++;
    }

    int x[4] = {3, -2, 5, 1};
    int y[4] = {2, 4, -1, 3};
    int z[4];
    long long dot = 0;
    rc = utms_vec_dot_i64(x, y, 4, &dot);
    if (rc != 0 || dot != -4) fails++;

    int mat[6] = {1, 2, 3, 4, 5, 6};
    int vec[3] = {1, 2, 3};
    rc = utms_matvec_i32(mat, vec, z, 2, 3);
    if (rc != 2 || z[0] != 14 || z[1] != 32) fails++;

    int aa[4]={1,2,3,4}, bb[4]={5,6,7,8}, cc[4]={0};
    rc = utms_ai_vec_mul_i32(aa,bb,cc,4);
    if (rc!=4 || cc[0]!=5 || cc[3]!=32) fails++;
    int fill[4]={0};
    utms_ai_vec_fill_i32(fill,4,42);
    if (fill[0]!=42 || fill[3]!=42) fails++;
    int mx[5]={-3,7,2,7,1}; unsigned int idx=99; int mval=0;
    utms_ai_argmax_i32(mx,5,&idx,&mval);
    if (idx!=1 || mval!=7) fails++;
    int A[6]={1,2,3,4,5,6}; int Bm[6]={7,8,9,10,11,12}; int Cm[4]={0};
    rc = utms_ai_matmul_i32(A,Bm,Cm,2,3,2);
    if (rc!=4 || Cm[0]!=58 || Cm[1]!=64 || Cm[2]!=139 || Cm[3]!=154) fails++;
    int Tin[6]={1,2,3,4,5,6}, Tout[6]={0};
    utms_ai_transpose_i32(Tin,Tout,2,3);
    if (Tout[0]!=1||Tout[1]!=4||Tout[2]!=2||Tout[3]!=5||Tout[4]!=3||Tout[5]!=6) fails++;

    out("mathtest: ");
    if (fails == 0) { out("PASSED (0 failures)\n"); return 0; }
    out("FAILED ("); put_num(fails); out(" failures)\n");
    return 1;
}
