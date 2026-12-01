// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
// Original host fixture. Compile against untouched Vita3K libretro public CPUContext
// from WizzardSK/vita3k-libretro at 5ca83a84d636d7f35ea5091763d18e11af914d4d.

#include "vita_cpu_bridge.h"

#include <cpu/common.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cassert>
#include <cstddef>
#include <cstdio>
#include <cstring>

static_assert(sizeof(NightshadeVitaCpuContext) == 328 && alignof(NightshadeVitaCpuContext) == 4);
static_assert(offsetof(NightshadeVitaCpuContext, gpr) == 0);
static_assert(offsetof(NightshadeVitaCpuContext, vfp_words) == 64);
static_assert(offsetof(NightshadeVitaCpuContext, cpsr) == 320);
static_assert(offsetof(NightshadeVitaCpuContext, fpscr) == 324);
static_assert(sizeof(NightshadeVitaOutcome) == 12 && alignof(NightshadeVitaOutcome) == 4);
static_assert(sizeof(NightshadeVitaCallbacks) == 32 && alignof(NightshadeVitaCallbacks) == 8);
static_assert(offsetof(NightshadeVitaCallbacks, opaque) == 0 && offsetof(NightshadeVitaCallbacks, read) == 8);
static_assert(offsetof(NightshadeVitaCallbacks, write) == 16 && offsetof(NightshadeVitaCallbacks, minimum_address) == 24);
static_assert(offsetof(NightshadeVitaCallbacks, reserved) == 28);

namespace {
constexpr uint32_t kPageSize = 4096;
constexpr uint32_t kCode = 0x1000;
constexpr uint32_t kData = 0x4000;

struct Page {
    std::array<uint8_t, kPageSize> data{};
    uint32_t access = 0;
};

enum { kRead = 1, kExecute = 2, kWrite = 4 };

struct Memory {
    Page code_low{{}, kRead | kExecute};
    Page data_high{{}, kRead | kWrite};
    std::array<uint8_t, kPageSize> unrelated{};
    Page code_high{{}, kRead | kExecute};
    Page data_low{{}, kRead | kWrite};
    unsigned code_reads = 0;
    unsigned data_reads = 0;
    unsigned writes = 0;

    Page *page(uint32_t address) {
        switch (address / kPageSize) {
        case 1: return &code_low;
        case 2: return &code_high;
        case 4: return &data_low;
        case 5: return &data_high;
        default: return nullptr;
        }
    }

    bool allowed(uint32_t address, uint32_t length, uint32_t access) {
        if (address < kPageSize || length == 0 || length > 8 || uint64_t(address) + length > (1ull << 32))
            return false;
        for (uint32_t i = 0; i < length; ++i) {
            const auto *p = page(address + i);
            if (!p || (p->access & access) == 0)
                return false;
        }
        return true;
    }

    uint8_t &byte(uint32_t address) {
        return page(address)->data[address % kPageSize];
    }

    void plant32(uint32_t address, uint32_t instruction) {
        for (unsigned i = 0; i < 4; ++i)
            byte(address + i) = static_cast<uint8_t>(instruction >> (8 * i));
    }

    static uint32_t read(void *opaque, uint32_t kind, uint32_t address, uint8_t *out, uint32_t length) noexcept {
        auto &self = *static_cast<Memory *>(opaque);
        if (kind == NIGHTSHADE_VITA_CODE)
            ++self.code_reads;
        else if (kind == NIGHTSHADE_VITA_DATA)
            ++self.data_reads;
        else
            return 0;
        if (!self.allowed(address, length, kind == NIGHTSHADE_VITA_CODE ? kExecute : kRead))
            return 0;
        for (uint32_t i = 0; i < length; ++i)
            out[i] = self.byte(address + i);
        return 1;
    }

    static uint32_t write(void *opaque, uint32_t address, const uint8_t *in, uint32_t length) noexcept {
        auto &self = *static_cast<Memory *>(opaque);
        ++self.writes;
        if (!self.allowed(address, length, kWrite))
            return 0;
        for (uint32_t i = 0; i < length; ++i)
            self.byte(address + i) = in[i];
        return 1;
    }
};

NightshadeVitaCpuContext ToWire(const CPUContext &state) {
    NightshadeVitaCpuContext wire{};
    std::copy(state.cpu_registers.begin(), state.cpu_registers.end(), wire.gpr);
    const auto vfp = std::bit_cast<std::array<uint32_t, 64>>(state.fpu_registers);
    std::copy(vfp.begin(), vfp.end(), wire.vfp_words);
    wire.cpsr = state.cpsr;
    wire.fpscr = state.fpscr;
    return wire;
}

void Check(const NightshadeVitaOutcome &result, uint32_t reason, uint32_t detail, uint32_t attempted) {
    assert(result.reason == reason);
    assert(result.detail == detail);
    assert(result.attempted == attempted);
}
}

int main() {
    Memory memory;
    NightshadeVitaCallbacks callbacks{&memory, Memory::read, Memory::write, kPageSize, 0};
    NightshadeVitaOutcome result{99, 99, 99};
    CPUContext vita_context;
    vita_context.cpsr = 0x60000010;
    vita_context.fpscr = 0x00400000;
    vita_context.cpu_registers[0] = 0x8fe30052;
    vita_context.cpu_registers[1] = kData + kPageSize - 2;
    vita_context.set_sp(0x512c);
    vita_context.set_lr(0x1234);
    vita_context.set_pc(kCode);
    std::array<uint32_t, 64> vfp{};
    vfp[0] = 0x7fc09358;
    vfp[1] = 0x80000000;
    vfp[63] = 0x7f800731;
    vita_context.fpu_registers = std::bit_cast<std::array<float, 64>>(vfp);
    auto cpu = ToWire(vita_context);
    const auto start = cpu;
    assert(nightshade_vita_cpu_run_v1(&cpu, &callbacks, NIGHTSHADE_VITA_MAX_STEPS + 1, &result) == 0);
    callbacks.reserved = 1;
    assert(nightshade_vita_cpu_run_v1(&cpu, &callbacks, 1, &result) == 0);
    callbacks.reserved = 0;
    assert(nightshade_vita_cpu_run_v1(&cpu, &callbacks, 0, &result) == 1);
    Check(result, NIGHTSHADE_VITA_QUANTUM, 0, 0);
    assert(std::memcmp(&cpu, &start, sizeof(cpu)) == 0);
    assert(memory.code_reads == 0 && memory.data_reads == 0 && memory.writes == 0);

    memory.plant32(kCode, 0xe5810000); // STR r0, [r1]
    memory.plant32(kCode + 4, 0xe5912000); // LDR r2, [r1]
    memory.plant32(kCode + 8, 0xef000027); // SVC #0x27
    assert(nightshade_vita_cpu_run_v1(&cpu, &callbacks, 1, &result) == 1);
    Check(result, NIGHTSHADE_VITA_QUANTUM, 0, 1);
    assert(cpu.gpr[15] == kCode + 4 && cpu.gpr[2] == 0);
    assert(memory.writes == 1 && memory.data_reads == 0 && memory.code_reads == 1);
    assert(memory.data_low.data[kPageSize - 2] == 0x52 && memory.data_low.data.back() == 0x00);
    assert(memory.data_high.data[0] == 0xe3 && memory.data_high.data[1] == 0x8f);
    assert(std::all_of(memory.unrelated.begin(), memory.unrelated.end(), [](uint8_t b) { return b == 0; }));

    assert(nightshade_vita_cpu_run_v1(&cpu, &callbacks, 8, &result) == 1);
    Check(result, NIGHTSHADE_VITA_SVC, 0x27, 2);
    assert(cpu.gpr[2] == cpu.gpr[0] && cpu.gpr[15] == kCode + 12);
    assert(cpu.gpr[13] == 0x512c && cpu.gpr[14] == 0x1234);
    assert(cpu.cpsr == start.cpsr && cpu.fpscr == vita_context.fpscr);
    assert(std::equal(vfp.begin(), vfp.end(), cpu.vfp_words));
    assert(memory.code_reads == 3 && memory.data_reads == 1 && memory.writes == 1);

    cpu = start;
    cpu.gpr[0] = 0x5e525152;
    memory.data_high.access = kRead;
    assert(nightshade_vita_cpu_run_v1(&cpu, &callbacks, 3, &result) == 1);
    Check(result, NIGHTSHADE_VITA_MEMORY_FAULT, 0, 1);
    assert(memory.data_low.data[kPageSize - 2] == 0x52 && memory.data_low.data.back() == 0x00);
    assert(memory.data_high.data[0] == 0xe3 && memory.data_high.data[1] == 0x8f);
    assert(memory.writes == 2);

    cpu = start;
    cpu.gpr[1] = 0xfffffffe;
    assert(nightshade_vita_cpu_run_v1(&cpu, &callbacks, 1, &result) == 1);
    Check(result, NIGHTSHADE_VITA_MEMORY_FAULT, 0, 1);
    assert(memory.writes == 2);
    cpu = start;
    cpu.gpr[1] = 0x0fff;
    assert(nightshade_vita_cpu_run_v1(&cpu, &callbacks, 1, &result) == 1);
    Check(result, NIGHTSHADE_VITA_MEMORY_FAULT, 0, 1);
    assert(memory.writes == 2);

    cpu = start;
    cpu.gpr[15] = kData;
    assert(nightshade_vita_cpu_run_v1(&cpu, &callbacks, 1, &result) == 1);
    Check(result, NIGHTSHADE_VITA_MEMORY_FAULT, 0, 1); // Readable data is not executable.
    assert(memory.data_reads == 1);

    constexpr uint32_t kThumb = kCode + kPageSize - 2;
    memory.plant32(kThumb, 0x2434f241); // MOVW r4, #0x1234, straddling both guest code pages.
    memory.byte(kThumb + 4) = 0x39;
    memory.byte(kThumb + 5) = 0xdf; // SVC #0x39
    vita_context.set_pc(kThumb | 1);
    cpu = ToWire(vita_context);
    assert(nightshade_vita_cpu_run_v1(&cpu, &callbacks, 8, &result) == 1);
    Check(result, NIGHTSHADE_VITA_SVC, 0x39, 2);
    assert(cpu.gpr[4] == 0x1234 && cpu.gpr[15] == kThumb + 6 && (cpu.cpsr & 0x20) != 0);
    memory.code_high.access = kRead;
    cpu = ToWire(vita_context);
    assert(nightshade_vita_cpu_run_v1(&cpu, &callbacks, 8, &result) == 1);
    Check(result, NIGHTSHADE_VITA_MEMORY_FAULT, 0, 1);
    assert(cpu.gpr[4] == 0);

    memory.plant32(kCode, 0x0f00e851); // LDREX r0, [r1]
    vita_context.set_pc(kCode | 1);
    cpu = ToWire(vita_context);
    assert(nightshade_vita_cpu_run_v1(&cpu, &callbacks, 1, &result) == 1);
    Check(result, NIGHTSHADE_VITA_UNDEFINED, 0, 1);
    assert(memory.data_reads == 1 && memory.writes == 2);

    NightshadeVitaThreadRegisters thread{0x9abcfedc, 0x24681357};
    cpu = start;
    cpu.gpr[1] = 0xf0f01234;
    memory.plant32(kCode, 0xee1d0f70); // MRC p15, 0, r0, c13, c0, 3
    memory.plant32(kCode + 4, 0xee0d1f50); // MCR p15, 0, r1, c13, c0, 2
    memory.plant32(kCode + 8, 0x1e1d3f50); // MRCNE p15, 0, r3, c13, c0, 2; Z is set.
    assert(nightshade_vita_cpu_run_v2(&cpu, &thread, &callbacks, 0, &result) == 1);
    Check(result, NIGHTSHADE_VITA_QUANTUM, 0, 0);
    assert(thread.tpidrurw == 0x9abcfedc && thread.tpidruro == 0x24681357);
    assert(nightshade_vita_cpu_run_v2(&cpu, &thread, &callbacks, 3, &result) == 1);
    Check(result, NIGHTSHADE_VITA_QUANTUM, 0, 3);
    assert(cpu.gpr[0] == 0x24681357 && cpu.gpr[3] == start.gpr[3]);
    assert(cpu.gpr[15] == kCode + 12 && cpu.cpsr == start.cpsr);
    assert(thread.tpidrurw == 0xf0f01234 && thread.tpidruro == 0x24681357);

    memory.plant32(kCode, 0x2f50ee1d); // Thumb MRC p15, 0, r2, c13, c0, 2
    memory.plant32(kCode + 4, 0x4f70ee0d); // Thumb MCR p15, 0, r4, c13, c0, 3
    memory.plant32(kCode + 8, 0xff50ee1d); // Invalid Thumb MRC with PC as Rt.
    cpu.gpr[15] = kCode;
    cpu.gpr[4] = 0x10293847;
    cpu.cpsr |= 0x20;
    assert(nightshade_vita_cpu_run_v2(&cpu, &thread, &callbacks, 3, &result) == 1);
    Check(result, NIGHTSHADE_VITA_UNDEFINED, 0, 3);
    assert(cpu.gpr[2] == 0xf0f01234 && cpu.gpr[15] == kCode + 8);
    assert(thread.tpidrurw == 0xf0f01234 && thread.tpidruro == 0x10293847);

    auto other_cpu = start;
    other_cpu.cpsr |= 0x20;
    NightshadeVitaThreadRegisters other_thread{0x76543210, 0x12345678};
    assert(nightshade_vita_cpu_run_v2(&other_cpu, &other_thread, &callbacks, 1, &result) == 1);
    Check(result, NIGHTSHADE_VITA_QUANTUM, 0, 1);
    assert(other_cpu.gpr[2] == 0x76543210 && other_thread.tpidruro == 0x12345678);
    assert(thread.tpidrurw == 0xf0f01234 && thread.tpidruro == 0x10293847);
    memory.plant32(kCode, 0xbf30bf00); // NOP, WFI
    memory.plant32(kCode + 4, 0xbf00203a); // MOVS r0, #0x3a, NOP
    cpu = start;
    cpu.cpsr |= 0x20;
    assert(nightshade_vita_cpu_run_v2(&cpu, &thread, &callbacks, 3, &result) == 1);
    Check(result, NIGHTSHADE_VITA_WFI, 0, 2);
    assert(cpu.gpr[0] == start.gpr[0] && cpu.gpr[15] == kCode + 4);
    assert(nightshade_vita_cpu_run_v2(&cpu, &thread, &callbacks, 1, &result) == 1);
    Check(result, NIGHTSHADE_VITA_QUANTUM, 0, 1);
    assert(cpu.gpr[0] == 0x3a && cpu.gpr[15] == kCode + 6);

    cpu = start;
    cpu.cpsr |= 0x20;
    assert(nightshade_vita_cpu_run_v1(&cpu, &callbacks, 3, &result) == 1);
    Check(result, NIGHTSHADE_VITA_QUANTUM, 0, 3);
    assert(cpu.gpr[0] == 0x3a && cpu.gpr[15] == kCode + 6);

    memory.plant32(kCode, 0xbf30bf08); // IT EQ, WFI
    cpu = start;
    cpu.cpsr |= 0x20;
    assert(nightshade_vita_cpu_run_v2(&cpu, &thread, &callbacks, 3, &result) == 1);
    Check(result, NIGHTSHADE_VITA_WFI, 0, 2);
    assert(cpu.gpr[15] == kCode + 4 && (cpu.cpsr & 0x0600fc00) == 0);
    cpu = start;
    cpu.cpsr = (cpu.cpsr | 0x20) & ~(1u << 30);
    assert(nightshade_vita_cpu_run_v2(&cpu, &thread, &callbacks, 3, &result) == 1);
    Check(result, NIGHTSHADE_VITA_QUANTUM, 0, 3);
    assert(cpu.gpr[0] == 0x3a && cpu.gpr[15] == kCode + 6 && (cpu.cpsr & 0x0600fc00) == 0);

    // A Thumb guest calls the same ARM SVC/MOV return stub Vita3K installs.
    memory.plant32(kCode, 0xe802f000); // Thumb BLX to kCode + 8
    memory.plant32(kCode + 4, 0xdf332037); // Thumb MOVS r0, #0x37; SVC #0x33
    memory.plant32(kCode + 8, 0xef000000); // ARM SVC #0
    memory.plant32(kCode + 12, 0xe1a0f00e); // ARM MOV pc, lr
    cpu = start;
    cpu.cpsr |= 0x20;
    assert(nightshade_vita_cpu_run_v2(&cpu, &thread, &callbacks, 8, &result) == 1);
    Check(result, NIGHTSHADE_VITA_SVC, 0, 2);
    assert(cpu.gpr[15] == kCode + 12 && cpu.gpr[14] == (kCode + 5) && (cpu.cpsr & 0x20) == 0);

    const auto import_return = cpu;
    assert(nightshade_vita_cpu_run_v2(&cpu, &thread, &callbacks, 8, &result) == 1);
    Check(result, NIGHTSHADE_VITA_SVC, 0x33, 3);
    assert(cpu.gpr[0] == 0x37 && cpu.gpr[15] == kCode + 8 && (cpu.cpsr & 0x20) != 0);

    cpu = import_return;
    cpu.gpr[14] = kCode + 14;
    assert(nightshade_vita_cpu_run_v2(&cpu, &thread, &callbacks, 1, &result) == 1);
    Check(result, NIGHTSHADE_VITA_UNDEFINED, 0, 1);
    assert(cpu.gpr[15] == kCode + 12 && (cpu.cpsr & 0x20) == 0);
    std::puts("PASS: ARMv7 MOV pc, lr returns from an ARM service stub to Thumb");

    std::puts("PASS: Thumb WFI stops the v2 slice at the following PC and preserves v1 and IT behavior");
    std::puts("PASS: A32 and Thumb Vita thread registers across separate ABI slices");

    std::puts("PASS: C++ Vita register wire, no-op and bounded quanta, ARM and split-page Thumb, SVC and exact advance");
    std::puts("PASS: non-contiguous memory reads/writes, no partial writes on refusal, code/data permissions, null and 32-bit overflow");
    std::puts("PASS: host callback mode refuses local-only guest exclusive instruction");
}
