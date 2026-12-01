// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#include "vita_cpu_bridge.h"

#define GUEST_BASE 0x1000u

_Static_assert(sizeof(NightshadeVitaCpuContext) == 328, "Unexpected CPU context size");
_Static_assert(_Alignof(NightshadeVitaCpuContext) == 4, "Unexpected CPU context alignment");

static uint32_t read_code(void *opaque, uint32_t kind, uint32_t address,
                          uint8_t *destination, uint32_t length) {
    if (kind != NIGHTSHADE_VITA_CODE || address < GUEST_BASE)
        return 0;
    const uint32_t offset = address - GUEST_BASE;
    if (offset > 4 || length > 4 - offset)
        return 0;
    const uint8_t *code = opaque;
    for (uint32_t i = 0; i < length; ++i)
        destination[i] = code[offset + i];
    return 1;
}

static uint32_t refuse_write(void *opaque, uint32_t address, const uint8_t *source, uint32_t length) {
    (void)opaque;
    (void)address;
    (void)source;
    (void)length;
    return 0;
}

static int check(uint32_t instruction, uint64_t d0, uint32_t reason, uint32_t svc,
                 uint32_t expected_r0, uint64_t expected_d0) {
    uint8_t code[4] = {instruction, instruction >> 8, instruction >> 16, instruction >> 24};
    const NightshadeVitaCallbacks callbacks = {code, read_code, refuse_write, GUEST_BASE, 0};
    NightshadeVitaCpuContext context = {0};
    context.gpr[15] = GUEST_BASE;
    context.vfp_words[0] = d0;
    context.vfp_words[1] = d0 >> 32;
    context.cpsr = 0x10;
    NightshadeVitaThreadRegisters thread = {0x13579bdf, 0x2468ace0};
    NightshadeVitaOutcome outcome = {0};
    if (!nightshade_vita_cpu_run_v2(&context, &thread, &callbacks, 1, &outcome))
        return 1;
    const uint64_t result_d0 = ((uint64_t)context.vfp_words[1] << 32) | context.vfp_words[0];
    return outcome.attempted != 1 || outcome.reason != reason || outcome.detail != svc
        || context.gpr[0] != expected_r0 || result_d0 != expected_d0;
}

int nightshade_vita_sdk_driver(void) {
    return check(0xe3a0002a, 0, NIGHTSHADE_VITA_QUANTUM, 0, 42, 0) // MOV r0, #42
        || check(0xee1d0f70, 0, NIGHTSHADE_VITA_QUANTUM, 0, 0x2468ace0, 0) // MRC p15, 0, r0, c13, c0, 3
        || check(0xef000031, 0, NIGHTSHADE_VITA_SVC, 0x31, 0, 0) // SVC #0x31
        || check(0xe5900000, 0, NIGHTSHADE_VITA_MEMORY_FAULT, 0, 0, 0) // LDR r0, [r0]
        || check(0xe7f001f0, 0, NIGHTSHADE_VITA_UNDEFINED, 0, 0, 0) // UDF #0x10
        || check(0xeeb10bc0, UINT64_C(0x4022000000000000), NIGHTSHADE_VITA_QUANTUM, 0, 0,
                 UINT64_C(0x4008000000000000)) // VSQRT.F64 d0, d0
        || check(0xeeb10ac0, UINT64_C(0xc000000041100000), NIGHTSHADE_VITA_QUANTUM, 0, 0,
                 UINT64_C(0xc000000040400000)); // VSQRT.F32 s0, s0
}

#ifdef NIGHTSHADE_SDK_PROBE_HOST
#include <stdio.h>

int main(void) {
    const int result = nightshade_vita_sdk_driver();
    if (result == 0)
        puts("PASS: x86_64 interpreter archive returned expected ARM integer, SVC, fault and VFP results through the C bridge.");
    return result;
}
#endif
