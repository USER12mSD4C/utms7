// Host-side tests for the Wand math/radix fast paths.
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

extern uint32_t math_radix_u32(uint32_t* a, uint32_t n, uint32_t* tmp);
extern uint32_t math_sort_i32(uint32_t* a, uint32_t n, uint32_t* tmp);
extern uint32_t math_sort_pairs(uint64_t* keys, uint32_t* vals, uint32_t n,
                                uint64_t* tmp_keys, uint32_t* tmp_vals);
extern uint32_t math_vec_add_i32(uint32_t* a, uint32_t* b, uint32_t* out, uint32_t n);
extern uint32_t math_vec_sub_i32(uint32_t* a, uint32_t* b, uint32_t* out, uint32_t n);
extern uint32_t math_vec_scale_i32(uint32_t* a, uint32_t* out, uint32_t n, uint32_t scale);
extern uint32_t math_vec_relu_i32(uint32_t* a, uint32_t* out, uint32_t n);
extern uint64_t math_vec_dot_i64(uint32_t* a, uint32_t* b, uint32_t n);
extern uint64_t math_vec_sum_i64(uint32_t* a, uint32_t n);
extern uint32_t math_vec_max_i32(uint32_t* a, uint32_t n, uint32_t* out);
extern uint32_t math_matvec_i32(uint32_t* mat, uint32_t* vec, uint32_t* out,
                                uint32_t rows, uint32_t cols);

#define CHECK(cond, ...) do { if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); fails++; } } while (0)

static int fails;
static uint64_t state = 0x9e3779b97f4a7c15ULL;
static uint32_t rnd(void) {
    state ^= state << 13;
    state ^= state >> 7;
    state ^= state << 17;
    return (uint32_t)(state >> 16);
}

static int cmp_u32(const void* a, const void* b) {
    uint32_t x = *(const uint32_t*)a, y = *(const uint32_t*)b;
    return (x > y) - (x < y);
}
static int cmp_i32(const void* a, const void* b) {
    int32_t x = *(const int32_t*)a, y = *(const int32_t*)b;
    return (x > y) - (x < y);
}

static void test_radix_u32(void) {
    uint32_t a[300], tmp[300], expect[300];
    for (uint32_t n = 0; n <= 256; n++) {
        for (int trial = 0; trial < 100; trial++) {
            for (uint32_t i = 0; i < n; i++) {
                a[i] = rnd();
                if (trial % 4 == 0) a[i] &= 0xff;
                if (trial % 4 == 1) a[i] &= 0xffff;
                if (trial % 4 == 2) a[i] &= 0xffffff;
                expect[i] = a[i];
            }
            qsort(expect, n, sizeof(uint32_t), cmp_u32);
            CHECK(math_radix_u32(a, n, tmp) == n, "radix n=%u return", n);
            CHECK(memcmp(a, expect, n * sizeof(uint32_t)) == 0,
                  "radix n=%u trial=%d mismatch", n, trial);
        }
    }
}

static void test_sort_i32(void) {
    uint32_t a[200], tmp[200], expect[200];
    for (uint32_t n = 0; n <= 128; n++) {
        for (int trial = 0; trial < 100; trial++) {
            for (uint32_t i = 0; i < n; i++) {
                a[i] = rnd();
                expect[i] = a[i];
            }
            qsort(expect, n, sizeof(uint32_t), cmp_i32);
            math_sort_i32(a, n, tmp);
            CHECK(memcmp(a, expect, n * sizeof(uint32_t)) == 0,
                  "sort_i32 n=%u trial=%d mismatch", n, trial);
        }
    }
}

typedef struct { uint64_t key; uint32_t val; } pair_t;
static int cmp_pair(const void* a, const void* b) {
    const pair_t* x = a; const pair_t* y = b;
    if (x->key < y->key) return -1;
    if (x->key > y->key) return 1;
    if (x->val < y->val) return -1;
    if (x->val > y->val) return 1;
    return 0;
}

static void test_sort_pairs(void) {
    uint64_t keys[200], tmpk[200];
    uint32_t vals[200], tmpv[200];
    pair_t expect[200];
    for (uint32_t n = 0; n <= 150; n++) {
        for (int trial = 0; trial < 100; trial++) {
            for (uint32_t i = 0; i < n; i++) {
                keys[i] = rnd() % 17;          // many duplicates
                vals[i] = i;                   // stability sentinel
                expect[i].key = keys[i];
                expect[i].val = vals[i];
            }
            qsort(expect, n, sizeof(pair_t), cmp_pair);
            math_sort_pairs(keys, vals, n, tmpk, tmpv);
            for (uint32_t i = 0; i < n; i++) {
                CHECK(keys[i] == expect[i].key && vals[i] == expect[i].val,
                      "sort_pairs n=%u i=%u trial=%d mismatch", n, i, trial);
            }
        }
    }
}

static void test_vec(void) {
    uint32_t a[8] = {1, 2, 3, 4, 0xFFFFFFFFu, 10, 20, 30};
    uint32_t b[8] = {5, 5, 5, 5, 1, 0xFFFFFFF0u, 2, 7};
    uint32_t out[8];

    math_vec_add_i32(a, b, out, 8);
    CHECK(out[0] == 6 && out[4] == 0 && out[5] == 0xFFFFFFFAu, "vec_add");
    math_vec_sub_i32(a, b, out, 8);
    CHECK(out[0] == 0xFFFFFFFCu && out[1] == 0xFFFFFFFDu, "vec_sub");
    math_vec_scale_i32(a, out, 8, 3);
    CHECK(out[0] == 3 && out[4] == 0xFFFFFFFDu, "vec_scale");
    math_vec_relu_i32(a, out, 8);
    CHECK(out[0] == 1 && out[4] == 0 && out[7] == 30, "vec_relu");

    uint32_t x[4] = {0xFFFFFFFEu, 3, 0, 0xFFFFFFFFu};
    uint32_t y[4] = {2, 0xFFFFFFF9u, 12345, 0xFFFFFFFFu};
    CHECK(math_vec_dot_i64(x, y, 4) == (uint64_t)(-4 - 21 + 1),
          "vec_dot got %llx", (unsigned long long)math_vec_dot_i64(x, y, 4));
    CHECK(math_vec_sum_i64(x, 4) == (uint64_t)(-2 + 3 + 0 - 1), "vec_sum");

    uint32_t best = 0;
    CHECK(math_vec_max_i32(a, 8, &best) == 1 && best == 30, "vec_max got %u", best);
    CHECK(math_vec_max_i32(a, 0, &best) == 0, "vec_max empty");

    uint32_t mat[6] = {1, 2, 3, 4, 5, 6};
    uint32_t vec[3] = {1, 2, 3};
    math_matvec_i32(mat, vec, out, 2, 3);
    CHECK(out[0] == 14 && out[1] == 32, "matvec got %u,%u", out[0], out[1]);
}

int main(void) {
    test_radix_u32();
    test_sort_i32();
    test_sort_pairs();
    test_vec();
    if (fails == 0) {
        printf("math_fast tests PASSED (0 failures)\n");
        return 0;
    }
    printf("math_fast tests FAILED (%d failures)\n", fails);
    return 1;
}
