// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#include "libco.h"
#include <assert.h>
#include <stdint.h>
#include <stdio.h>

static cothread_t parent, first, second;
static unsigned first_count, second_count;
static void worker_first(void) {
    volatile uint64_t stack[64];
    for (unsigned n=0; n<64; ++n) stack[n]=UINT64_C(0x123456789abcdef0)+n;
    for (;;) {
        assert(co_active()==first);
        for (unsigned n=0; n<64; ++n) assert(stack[n]==UINT64_C(0x123456789abcdef0)+n);
        ++first_count;
        co_switch(second);
        assert(co_active()==first && first_count==second_count);
        co_switch(parent);
    }
}
static void worker_second(void) {
    volatile uint64_t stack[64];
    for (unsigned n=0; n<64; ++n) stack[n]=UINT64_C(0xfedcba9876543210)-n;
    for (;;) {
        assert(co_active()==second);
        for (unsigned n=0; n<64; ++n) assert(stack[n]==UINT64_C(0xfedcba9876543210)-n);
        ++second_count;
        co_switch(first);
    }
}
int main(void) {
    parent=co_active();
    first=co_create(128*1024,worker_first);
    second=co_create(128*1024,worker_second);
    assert(parent && first && second && co_serializable());
    for (unsigned i=1; i<=50000; ++i) {
        co_switch(first);
        assert(co_active()==parent && first_count==i && second_count==i);
    }
    co_delete(second); co_delete(first);
    puts("PASS: static System V coroutines, 150000 switches, nested handoffs and preserved stack locals");
}
