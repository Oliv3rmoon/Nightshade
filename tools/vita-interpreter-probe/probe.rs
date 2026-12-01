// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
//! Host feasibility tests for the pinned interpreter with original instruction streams.
//! Exercises its Rust API and default guest memory. Run with `cargo test --locked --release`.
#![cfg(test)]

use touchhle_arm_interpreter::{Cpu, CpuContext, CpuError, CpuState, Mem, CPSR_THUMB, PC, SP};

const ARM: u32 = 0x1000;
const THUMB: u32 = 0x1100;
const DATA: u32 = 0x1800;

fn write_words(mem: &mut Mem, start: u32, words: &[u32]) {
    for (index, word) in words.iter().enumerate() {
        mem.write_bytes(start + 4 * index as u32, &word.to_le_bytes());
    }
}

#[test]
fn arm_and_thumb_interwork_with_guest_memory_and_svc() {
    let mut mem = Mem::new();
    write_words(
        &mut mem,
        ARM,
        &[
            0xe3a0_002a, // MOV r0, #42
            0xe581_0000, // STR r0, [r1]
            0xe591_2000, // LDR r2, [r1]
            0xef00_0031, // SVC #0x31
            0xe12f_ff13, // BX r3
        ],
    );
    let thumb = [0x3201u16, 0xf241, 0x2434, 0x604a, 0xdf32];
    // ADDS r2, #1; MOVW r4, #0x1234; STR r2, [r1, #4]; SVC #0x32.
    for (index, word) in thumb.iter().enumerate() {
        mem.write_bytes(THUMB + 2 * index as u32, &word.to_le_bytes());
    }

    let mut cpu = Cpu::new(1);
    cpu.regs_mut()[PC] = ARM;
    cpu.regs_mut()[1] = DATA;
    cpu.regs_mut()[3] = THUMB | 1;
    let mut budget = 12;
    assert!(matches!(
        cpu.run_or_step(&mut mem, Some(&mut budget)),
        CpuState::Svc(0x31)
    ));
    assert_eq!(cpu.regs()[PC], ARM + 16);
    assert_eq!(cpu.regs()[2], 42);
    assert_eq!(budget, 8);
    assert_eq!(mem.read_bytes_vec(DATA, 4), 42u32.to_le_bytes());

    assert!(matches!(
        cpu.run_or_step(&mut mem, Some(&mut budget)),
        CpuState::Svc(0x32)
    ));
    assert_eq!(cpu.cpsr() & CPSR_THUMB, CPSR_THUMB);
    assert_eq!(cpu.regs()[PC], THUMB + 10);
    assert_eq!(cpu.regs()[4], 0x1234);
    assert_eq!(mem.read_bytes_vec(DATA + 4, 4), 43u32.to_le_bytes());
    assert_eq!(budget, 3);
}

#[test]
fn positive_budget_and_single_step_stop_a_loop() {
    let mut mem = Mem::new();
    write_words(&mut mem, ARM, &[0xe280_0001, 0xeaff_fffd]); // ADD r0, r0, #1; B to ADD.
    let mut cpu = Cpu::new(1);
    cpu.regs_mut()[PC] = ARM;
    let mut budget = 8;
    assert!(matches!(
        cpu.run_or_step(&mut mem, Some(&mut budget)),
        CpuState::Normal
    ));
    assert_eq!(budget, 0);
    assert_eq!(cpu.regs()[0], 4);
    assert_eq!(cpu.regs()[PC], ARM);
    assert!(matches!(cpu.run_or_step(&mut mem, None), CpuState::Normal));
    assert_eq!(cpu.regs()[0], 5);
    assert_eq!(cpu.regs()[PC], ARM + 4);
}

#[test]
fn reports_guest_null_memory_faults() {
    let mut mem = Mem::new();
    let mut cpu = Cpu::new(1);
    assert!(matches!(
        cpu.run_or_step(&mut mem, None),
        CpuState::Error(CpuError::MemoryError)
    ));
    write_words(&mut mem, ARM, &[0xe591_0000]); // LDR r0, [r1], with r1 still zero.
    cpu.regs_mut()[PC] = ARM;
    assert!(matches!(
        cpu.run_or_step(&mut mem, None),
        CpuState::Error(CpuError::MemoryError)
    ));
}

#[test]
fn vfp_operation_and_context_round_trip() {
    let mut mem = Mem::new();
    write_words(&mut mem, ARM, &[0xee30_1a20]); // VADD.F32 s2, s0, s1.
    let mut cpu = Cpu::new(1);
    cpu.regs_mut()[PC] = ARM;
    cpu.regs_mut()[SP] = DATA;
    cpu.extregs_mut()[0] = 1.5f32.to_bits();
    cpu.extregs_mut()[1] = 2.0f32.to_bits();
    cpu.set_fpscr(0x0040_0000);
    assert!(matches!(cpu.run_or_step(&mut mem, None), CpuState::Normal));
    assert_eq!(cpu.extregs()[2], 3.5f32.to_bits());

    let mut next = CpuContext::new();
    next.regs[PC] = THUMB;
    next.regs[SP] = DATA + 0x40;
    next.cpsr = cpu.cpsr() | CPSR_THUMB;
    next.extregs[2] = 10.0f32.to_bits();
    cpu.swap_context(&mut next);
    assert_eq!(cpu.regs()[PC], THUMB);
    assert_eq!(cpu.regs()[SP], DATA + 0x40);
    assert_eq!(cpu.cpsr() & CPSR_THUMB, CPSR_THUMB);
    assert_eq!(cpu.fpscr(), 0);
    assert_eq!(cpu.extregs()[2], 10.0f32.to_bits());
    cpu.swap_context(&mut next);
    assert_eq!(cpu.regs()[PC], ARM + 4);
    assert_eq!(cpu.regs()[SP], DATA);
    assert_eq!(cpu.cpsr() & CPSR_THUMB, 0);
    assert_eq!(cpu.fpscr(), 0x0040_0000);
    assert_eq!(cpu.extregs()[2], 3.5f32.to_bits());
}

#[test]
fn ripple_lights_neon_load_and_store_forms() {
    let mut mem = Mem::new();
    // Two vector instructions emitted by the unmodified VitaSDK fixture.
    let thumb = [0xf92du16, 0xaadf, 0xf943, 0x2a8d];
    // VLD1.64 {d10-d11}, [sp :64]; VST1.32 {d18-d19}, [r3]!
    for (index, word) in thumb.iter().enumerate() {
        mem.write_bytes(THUMB + 2 * index as u32, &word.to_le_bytes());
    }
    let input: [u8; 16] = std::array::from_fn(|i| (0x10 + i) as u8);
    let output: [u8; 16] = std::array::from_fn(|i| (0x40 + i) as u8);
    mem.write_bytes(DATA, &input);
    let mut cpu = Cpu::new(1);
    cpu.set_cpsr(cpu.cpsr() | CPSR_THUMB);
    cpu.regs_mut()[PC] = THUMB;
    cpu.regs_mut()[SP] = DATA;
    cpu.regs_mut()[3] = DATA + 0x40;
    for (index, word) in output.chunks_exact(4).enumerate() {
        cpu.extregs_mut()[36 + index] = u32::from_le_bytes(word.try_into().unwrap());
    }
    assert!(matches!(cpu.run_or_step(&mut mem, None), CpuState::Normal));
    assert_eq!(cpu.regs()[SP], DATA);
    for (index, word) in input.chunks_exact(4).enumerate() {
        assert_eq!(cpu.extregs()[20 + index].to_le_bytes(), word);
    }
    assert!(matches!(cpu.run_or_step(&mut mem, None), CpuState::Normal));
    assert_eq!(cpu.regs()[3], DATA + 0x50);
    assert_eq!(cpu.regs()[PC], THUMB + 8);
    assert_eq!(mem.read_bytes_vec(DATA + 0x40, 16), output);
}
