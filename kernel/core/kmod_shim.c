#include "../include/types.h"

int kmod_call_entry(u64 entry) {
    int (*fn)(void) = (int (*)(void))entry;
    return fn();
}
