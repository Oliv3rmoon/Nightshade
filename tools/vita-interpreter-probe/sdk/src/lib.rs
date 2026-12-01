// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
// C ABI for the local freestanding copy of touchhle-arm-interpreter.
// Upstream pin and MPL-2.0 notices are retained in touchhle-freestanding.patch and its input.

#![no_std]

use core::ffi::c_void;
use core::mem::{align_of, offset_of, size_of};
use core::panic::PanicInfo;
use touchhle_arm_interpreter::{Cpu, CpuContext, CpuError, CpuState, GuestMem};

const DATA: u32 = 0;
const CODE: u32 = 1;
const MAX_STEPS: u32 = 1024;
const MAX_ACCESS_BYTES: usize = 8;

extern "C" {
    fn abort() -> !;
}

#[panic_handler]
fn panic(_: &PanicInfo<'_>) -> ! {
    unsafe { abort() }
}

type Read = unsafe extern "C" fn(*mut c_void, u32, u32, *mut u8, u32) -> u32;
type Write = unsafe extern "C" fn(*mut c_void, u32, *const u8, u32) -> u32;

#[repr(C)]
#[derive(Clone, Copy)]
pub struct Callbacks {
    opaque: *mut c_void,
    read: Option<Read>,
    write: Option<Write>,
    minimum_address: u32,
    reserved: u32,
}

#[repr(C)]
#[derive(Clone, Copy)]
pub struct ThreadRegisters {
    tpidrurw: u32,
    tpidruro: u32,
}

#[repr(C)]
pub struct Outcome {
    reason: u32,
    detail: u32,
    attempted: u32,
}

const _: () = {
    assert!(size_of::<CpuContext>() == 328 && align_of::<CpuContext>() == 4);
    assert!(offset_of!(CpuContext, regs) == 0 && offset_of!(CpuContext, extregs) == 64);
    assert!(offset_of!(CpuContext, cpsr) == 320 && offset_of!(CpuContext, fpscr) == 324);
    assert!(size_of::<ThreadRegisters>() == 8 && align_of::<ThreadRegisters>() == 4);
    assert!(size_of::<Outcome>() == 12 && align_of::<Outcome>() == 4);
    assert!(size_of::<Callbacks>() == 32 && align_of::<Callbacks>() == 8);
    assert!(offset_of!(Callbacks, opaque) == 0 && offset_of!(Callbacks, read) == 8);
    assert!(offset_of!(Callbacks, write) == 16 && offset_of!(Callbacks, minimum_address) == 24);
    assert!(offset_of!(Callbacks, reserved) == 28);
};

struct GuestCopy {
    opaque: *mut c_void,
    read: Read,
    write: Write,
    minimum_address: u32,
}

impl GuestCopy {
    fn valid_range(&self, address: u32, length: usize) -> bool {
        address >= self.minimum_address
            && (1..=MAX_ACCESS_BYTES).contains(&length)
            && address as u64 + length as u64 <= (1u64 << 32)
    }

    fn read_kind(&mut self, access: u32, address: u32, destination: &mut [u8]) -> bool {
        self.valid_range(address, destination.len())
            && unsafe {
                (self.read)(
                    self.opaque,
                    access,
                    address,
                    destination.as_mut_ptr(),
                    destination.len() as u32,
                )
            } == 1
    }
}

impl GuestMem for GuestCopy {
    fn fetch(&mut self, address: u32, destination: &mut [u8]) -> bool {
        self.read_kind(CODE, address, destination)
    }

    fn read(&mut self, address: u32, destination: &mut [u8]) -> bool {
        self.read_kind(DATA, address, destination)
    }

    fn write(&mut self, address: u32, source: &[u8]) -> bool {
        self.valid_range(address, source.len())
            && unsafe { (self.write)(self.opaque, address, source.as_ptr(), source.len() as u32) }
                == 1
    }
}

/// Run one bounded slice using caller-owned context and guest memory.
///
/// # Safety
/// All three pointers must refer to on-stack or otherwise live, aligned, disjoint
/// objects shared with exactly this call. The host callbacks may use only their
/// own opaque state and the supplied buffer for the duration of each call.
#[no_mangle]
pub unsafe extern "C" fn nightshade_vita_cpu_run_v1(
    context: *mut CpuContext,
    callbacks: *const Callbacks,
    limit: u32,
    outcome: *mut Outcome,
) -> u32 {
    unsafe { run_slice(context, None, callbacks, limit, outcome) }
}

/// Run a slice preserving the Vita thread-local CP15 registers.
///
/// # Safety
/// The four pointers must be live, aligned, disjoint C ABI objects. Callbacks
/// follow the same contract as `nightshade_vita_cpu_run_v1`.
#[no_mangle]
pub unsafe extern "C" fn nightshade_vita_cpu_run_v2(
    context: *mut CpuContext,
    thread: *mut ThreadRegisters,
    callbacks: *const Callbacks,
    limit: u32,
    outcome: *mut Outcome,
) -> u32 {
    if thread.is_null() || !thread.is_aligned() {
        return 0;
    }
    unsafe { run_slice(context, Some(&mut *thread), callbacks, limit, outcome) }
}

unsafe fn run_slice(
    context: *mut CpuContext,
    thread: Option<&mut ThreadRegisters>,
    callbacks: *const Callbacks,
    limit: u32,
    outcome: *mut Outcome,
) -> u32 {
    if context.is_null()
        || callbacks.is_null()
        || outcome.is_null()
        || !context.is_aligned()
        || !callbacks.is_aligned()
        || !outcome.is_aligned()
        || limit > MAX_STEPS
    {
        return 0;
    }
    let callbacks = unsafe { callbacks.read() };
    let (Some(read), Some(write)) = (callbacks.read, callbacks.write) else {
        return 0;
    };
    if callbacks.minimum_address < 4096
        || callbacks.minimum_address % 4096 != 0
        || callbacks.reserved != 0
    {
        return 0;
    }
    if limit == 0 {
        unsafe {
            outcome.write(Outcome {
                reason: 0,
                detail: 0,
                attempted: 0,
            })
        };
        return 1;
    }

    let mut memory = GuestCopy {
        opaque: callbacks.opaque,
        read,
        write,
        minimum_address: callbacks.minimum_address,
    };
    let mut cpu = Cpu::new_in_place(callbacks.minimum_address / 4096);
    let mut state = unsafe { context.read() };
    cpu.swap_context(&mut state);
    if let Some(registers) = thread.as_deref() {
        cpu.set_thread_registers(registers.tpidrurw, registers.tpidruro);
        cpu.stop_at_wfi();
    }
    let mut remaining = u64::from(limit);
    let (reason, detail) = match cpu.run_or_step(&mut memory, Some(&mut remaining)) {
        CpuState::Normal => (0, 0),
        CpuState::Svc(number) => (1, number),
        CpuState::WaitForInterrupt => (5, 0),
        CpuState::Error(CpuError::MemoryError) => (2, 0),
        CpuState::Error(CpuError::UndefinedInstruction) => (3, 0),
        CpuState::Error(CpuError::Breakpoint) => (4, 0),
    };
    cpu.swap_context(&mut state);
    if let Some(registers) = thread {
        (registers.tpidrurw, registers.tpidruro) = cpu.thread_registers();
    }
    unsafe {
        context.write(state);
        outcome.write(Outcome {
            reason,
            detail,
            attempted: limit - remaining as u32,
        });
    }
    1
}
