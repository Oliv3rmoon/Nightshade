// SPDX-License-Identifier: GPL-3.0-or-later
#include "Cafe/HW/Espresso/Interpreter/PPCInterpreterInternal.h"
#include "config/ActiveSettings.h"

int main() {
    if (ActiveSettings::GetCPUMode() != CPUMode::SinglecoreInterpreter)
        return 3;

    PPCInterpreter_t cpu{};
    constexpr uint32 pc = 0x02000000;
    constexpr uint32 operands = (3u << 21) | (1u << 16) | (2u << 11);
    constexpr uint32 fadd = (63u << 26) | operands | (21u << 1);
    constexpr uint32 psAdd = (4u << 26) | operands | (21u << 1);

    cpu.instructionPointer = pc;
    cpu.fpr[1].fpr = 1.25;
    cpu.fpr[2].fpr = 2.5;
    PPCInterpreter_FADD(&cpu, fadd);
    if (cpu.fpr[3].fpr != 3.75 || cpu.instructionPointer != pc + 4)
        return 1;

    cpu.fpr[1].fp0 = 1.5;
    cpu.fpr[1].fp1 = -4.0;
    cpu.fpr[2].fp0 = 2.0;
    cpu.fpr[2].fp1 = 1.75;
    PPCInterpreter_PS_ADD(&cpu, psAdd);
    if (cpu.fpr[3].fp0 != 3.5 || cpu.fpr[3].fp1 != -2.25 || cpu.instructionPointer != pc + 8)
        return 2;

    return 0;
}
