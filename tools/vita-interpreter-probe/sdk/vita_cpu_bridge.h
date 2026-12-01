// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
// Fixed-width C interface shared by the SDK and host probes.

#ifndef NIGHTSHADE_VITA_CPU_BRIDGE_H
#define NIGHTSHADE_VITA_CPU_BRIDGE_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
    NIGHTSHADE_VITA_DATA = 0,
    NIGHTSHADE_VITA_CODE = 1,
    NIGHTSHADE_VITA_MAX_STEPS = 1024
};

enum {
    NIGHTSHADE_VITA_QUANTUM = 0,
    NIGHTSHADE_VITA_SVC = 1,
    NIGHTSHADE_VITA_MEMORY_FAULT = 2,
    NIGHTSHADE_VITA_UNDEFINED = 3,
    NIGHTSHADE_VITA_BREAKPOINT = 4,
    NIGHTSHADE_VITA_WFI = 5
};

typedef struct {
    uint32_t gpr[16];
    uint32_t vfp_words[64];
    uint32_t cpsr;
    uint32_t fpscr;
} NightshadeVitaCpuContext;

typedef struct {
    uint32_t tpidrurw;
    uint32_t tpidruro;
} NightshadeVitaThreadRegisters;

/*
 * A successful copy returns 1. A refused copy returns 0. Read/fetch must fill
 * the buffer on success. Write must validate the complete range before any
 * guest write. The caller owns mapping lifetime, access checks and thread
 * coordination. Host callbacks must not throw, reenter the same slice, or
 * retain a temporary buffer. Data reads and instruction fetches are distinct.
 */
typedef uint32_t (*NightshadeVitaRead)(void *, uint32_t kind, uint32_t address,
    uint8_t *destination, uint32_t length);
typedef uint32_t (*NightshadeVitaWrite)(void *, uint32_t address,
    const uint8_t *source, uint32_t length);

typedef struct {
    void *opaque;
    NightshadeVitaRead read;
    NightshadeVitaWrite write;
    uint32_t minimum_address;
    uint32_t reserved;
} NightshadeVitaCallbacks;

typedef struct {
    uint32_t reason;
    uint32_t detail; /* SVC immediate when reason == NIGHTSHADE_VITA_SVC */
    uint32_t attempted; /* Includes the instruction that stopped or faulted. */
} NightshadeVitaOutcome;

/*
 * Context, callbacks and outcome are disjoint and live until return. Return 0
 * means invalid arguments. Return 1 means outcome and context are available.
 * Limit 0 consumes no instructions. Check host stop requests between calls.
 *
 * Version 1 carries general and floating-point registers across slices.
 * Version 2 also carries the simulated Vita thread-local CP15 registers in a
 * separate object and reports Thumb WFI after advancing PC. The single-owner
 * exclusive opcodes are refused.
 */
uint32_t nightshade_vita_cpu_run_v1(NightshadeVitaCpuContext *context,
    const NightshadeVitaCallbacks *callbacks, uint32_t limit, NightshadeVitaOutcome *outcome);

uint32_t nightshade_vita_cpu_run_v2(NightshadeVitaCpuContext *context,
    NightshadeVitaThreadRegisters *thread, const NightshadeVitaCallbacks *callbacks,
    uint32_t limit, NightshadeVitaOutcome *outcome);

#ifdef __cplusplus
}
#endif
#endif
