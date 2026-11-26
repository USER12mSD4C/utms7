#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

extern uint64_t sched_policy_key(uint64_t vruntime, uint64_t prio, uint64_t wait_ticks);
extern uint64_t sched_policy_sort(uint64_t* keys, uint32_t* slots, uint32_t n,
                                  uint64_t* tmp_keys, uint32_t* tmp_slots);
extern uint32_t sched_policy_pick(uint64_t* keys, uint32_t* slots, uint32_t n);

static uint64_t state = 0x123456789abcdefULL;
static uint64_t rnd(void) {
    state ^= state << 13;
    state ^= state >> 7;
    state ^= state << 17;
    return state;
}

int main(void) {
    uint64_t keys[64], tmpk[64], expect[64];
    uint32_t slots[64], tmps[64], slot_expect[64];
    int fails = 0;

    for (uint32_t n = 0; n <= 64; n++) {
        for (int trial = 0; trial < 200; trial++) {
            for (uint32_t i = 0; i < n; i++) {
                keys[i] = rnd();
                if (trial % 3 == 0) keys[i] &= 0xff;
                if (trial % 3 == 1) keys[i] &= 0xffff;
                slots[i] = (uint32_t)(rnd() & 0xffff);
            }
            memcpy(expect, keys, sizeof(keys));
            memcpy(slot_expect, slots, sizeof(slots));
            sched_policy_sort(keys, slots, n, tmpk, tmps);

            /* Stable reference: insertion sort on the paired arrays. */
            for (uint32_t i = 1; i < n; i++) {
                uint64_t k = expect[i];
                uint32_t s = slot_expect[i];
                uint32_t j = i;
                while (j > 0 && expect[j-1] > k) {
                    expect[j] = expect[j-1];
                    slot_expect[j] = slot_expect[j-1];
                    j--;
                }
                expect[j] = k;
                slot_expect[j] = s;
            }
            for (uint32_t i = 0; i < n; i++) {
                if (keys[i] != expect[i] || slots[i] != slot_expect[i]) {
                    printf("FAIL n=%u trial=%d i=%u key=%llx want=%llx slot=%u want=%u\n",
                           n, trial, i, (unsigned long long)keys[i],
                           (unsigned long long)expect[i], slots[i], slot_expect[i]);
                    fails++;
                    break;
                }
            }
            if (n > 0 && sched_policy_pick(expect, slot_expect, n) != slot_expect[0]) {
                printf("FAIL pick n=%u trial=%d\n", n, trial);
                fails++;
            }
        }
    }

    /* Key composition checks. */
    uint64_t a = sched_policy_key(1000, 5, 0);
    uint64_t b = sched_policy_key(1000, 6, 0);
    uint64_t c = sched_policy_key(1000, 5, 10);
    uint64_t d = sched_policy_key(0xFFFFFFFFFFFFFFFFULL, 63, 0);
    printf("keys: %016llx %016llx %016llx %016llx\n",
           (unsigned long long)a, (unsigned long long)b,
           (unsigned long long)c, (unsigned long long)d);
    if (!(a < b && c < a && (d >> 56) == 0x3f)) {
        printf("FAIL key composition\n");
        fails++;
    }

    printf("%s (%d failures)\n", fails ? "FAILED" : "PASSED", fails);
    return fails ? 1 : 0;
}
