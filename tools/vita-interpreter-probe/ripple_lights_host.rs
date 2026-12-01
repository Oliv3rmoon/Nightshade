// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
use std::collections::BTreeMap;
use std::{env, fs, path::Path};
use touchhle_arm_interpreter::{Cpu, CpuState, Mem, CPSR_THUMB, LR, PC, SP};

const IMAGE: u32 = 0x8100_0000;
const STACK: u32 = 0x8ff0_0000;
const TLS: u32 = 0x8ff1_0000;
const RAM: u32 = 0x9000_0000;
const WIDTH: usize = 960;
const HEIGHT: usize = 544;
const PIXELS: usize = WIDTH * HEIGHT;
const CROSS: u32 = 0x4000;
const CDRAM_RW: u32 = 0x0940_8060;
const INSTRUCTION_BUDGET: u64 = 100_000_000;

fn half(bytes: &[u8], off: usize) -> u16 {
    u16::from_le_bytes(bytes[off..off + 2].try_into().unwrap())
}

fn word(bytes: &[u8], off: usize) -> u32 {
    u32::from_le_bytes(bytes[off..off + 4].try_into().unwrap())
}

fn load_elf(memory: &mut Mem, binary: &[u8]) -> u32 {
    assert!((52..=1024 * 1024).contains(&binary.len()));
    assert_eq!(&binary[..7], b"\x7fELF\x01\x01\x01");
    assert_eq!((half(binary, 16), half(binary, 18)), (2, 40));
    let entry = word(binary, 24);
    let table = word(binary, 28) as usize;
    let records = half(binary, 44) as usize;
    assert!((1..=8).contains(&records));
    assert_eq!(half(binary, 42), 32);
    let record_bytes = table.checked_add(records * 32).unwrap();
    let mut entry_loaded = false;
    for item in binary[table..record_bytes].chunks_exact(32) {
        if word(item, 0) != 1 {
            continue;
        }
        let offset = word(item, 4) as usize;
        let address = word(item, 8);
        let len = word(item, 16);
        let memory_len = word(item, 20);
        let end = address.checked_add(memory_len).expect("ELF guest range");
        assert!(len <= memory_len && address >= IMAGE && end <= IMAGE + 0x1000_0000);
        let flags = word(item, 24);
        entry_loaded |= flags & 1 != 0 && (address..address + len).contains(&(entry & !1));
        memory.write_bytes(address, &binary[offset..offset + len as usize]);
    }
    assert!(entry_loaded);
    entry
}

fn branch(cpu: &mut Cpu, address: u32) {
    let state = (cpu.cpsr() & !CPSR_THUMB) | (address & 1) * CPSR_THUMB;
    cpu.regs_mut()[PC] = address & !1;
    cpu.set_cpsr(state);
}

fn read_u32(mem: &Mem, address: u32) -> u32 {
    word(&mem.read_bytes_vec(address, 4), 0)
}

struct Vita<'a> {
    mem: Mem,
    imports: Vec<(u32, &'a str)>,
    blocks: BTreeMap<u32, u32>,
    mutexes: BTreeMap<u32, u32>,
    next_addr: u32,
    next_fd: u32,
    framebuffer: Option<u32>,
    vblanks: u32,
    frames: usize,
    out: &'a Path,
}

impl Vita<'_> {
    fn display(&mut self, params: u32, sync: u32) {
        let f = self.mem.read_bytes_vec(params, 24);
        let address = word(&f, 4);
        assert_eq!(word(&f, 0), 24);
        assert_eq!(word(&f, 8), WIDTH as u32);
        assert_eq!(word(&f, 12), 0);
        assert_eq!(word(&f, 16), WIDTH as u32);
        assert_eq!(word(&f, 20), HEIGHT as u32);
        assert_eq!(sync, 1);
        assert_eq!(Some(address), self.framebuffer);
        let pixels = self.mem.read_bytes_vec(address, PIXELS * 4);
        let expected = [0xffbd581e, 0xff20b8ef, 0xffbd581e][self.frames];
        let mut image = format!("P6\n{WIDTH} {HEIGHT}\n255\n").into_bytes();
        for (index, pixel) in pixels.chunks_exact(4).enumerate() {
            let x = index % WIDTH;
            let y = index / WIDTH;
            let want = if x < 480 && y < 272 {
                expected
            } else if (x / 80 + y / 68) % 2 != 0 {
                0xff25406a
            } else {
                0xff653214
            };
            assert_eq!(word(pixel, 0), want, "frame {}, ({x}, {y})", self.frames);
            image.extend_from_slice(&pixel[..3]);
        }
        fs::write(self.out.join(format!("ripple-{}.ppm", self.frames)), image).unwrap();
        println!(
            "frame {}: {WIDTH}x{HEIGHT}, all ABGR pixels match, top-left {expected:#010x}",
            self.frames
        );
        self.frames += 1;
    }

    fn import(&mut self, id: u32, cpu: &mut Cpu) -> Result<Option<u32>, String> {
        let [a, b, c, d] = cpu.regs()[..4].try_into().unwrap();
        let &(thunk, name) = self.imports.get(id as usize).unwrap();
        assert_eq!(cpu.regs()[PC], thunk + 4);
        if !name.starts_with("sceCtrlPeek") && !name.starts_with("sceDisplayWait") {
            println!("SDK {name}({a:#x}, {b:#x}, {c:#x}, {d:#x})");
        }
        let value = match name {
            "sceKernelAllocMemBlock" => {
                assert!((1..=0x0800_0000).contains(&c));
                let address = self.next_addr;
                self.next_addr = address.checked_add((c + 0xffff) & !0xffff).unwrap();
                assert!(self.next_addr <= 0xb000_0000);
                let id = self.blocks.len() as u32 + 1;
                self.blocks.insert(id, address);
                if b == CDRAM_RW {
                    assert_eq!(c, 0x20_0000);
                    assert_eq!(self.framebuffer.replace(address), None);
                }
                id
            }
            "sceKernelGetMemBlockBase" => {
                self.mem.write_bytes(b, &self.blocks[&a].to_le_bytes());
                0
            }
            "sceKernelGetTLSAddr" => {
                assert!(a <= 255);
                TLS + a * 8
            }
            "sceKernelGetThreadId" | "sceKernelCreateMutex" => 1,
            "sceKernelCreateLwMutex" => {
                assert!(self.mutexes.insert(a, d).is_none());
                0
            }
            "sceKernelUnlockLwMutex" => {
                let count = self.mutexes.get_mut(&a).unwrap();
                *count = count.checked_sub(b).unwrap();
                0
            }
            "sceIoOpen" => {
                let text = self.mem.read_bytes_vec(a, 32);
                let end = text.iter().position(|&byte| byte == 0).unwrap();
                let name = std::str::from_utf8(&text[..end]).unwrap();
                if name != "tty0:" || self.next_fd >= 3 {
                    return Err(format!("unsupported diagnostic device {name}"));
                }
                let fd = self.next_fd;
                self.next_fd += 1;
                fd
            }
            "sceDisplaySetFrameBuf" => {
                self.display(a, b);
                0
            }
            "sceCtrlSetSamplingMode" => 0,
            "sceCtrlPeekBufferPositive" => {
                assert_eq!((a, c), (0, 1));
                let mut pad = [0; 32];
                if (2..4).contains(&self.vblanks) {
                    pad[8..12].copy_from_slice(&CROSS.to_le_bytes());
                }
                pad[12..16].fill(128);
                self.mem.write_bytes(b, &pad);
                1
            }
            "sceDisplayWaitVblankStart" => {
                self.vblanks += 1;
                0
            }
            "sceKernelExitProcess" => return Ok(Some(a)),
            other => {
                return Err(format!(
                    "unimplemented VitaSDK import {other}, guest LR={:#010x}",
                    cpu.regs()[LR]
                ))
            }
        };
        cpu.regs_mut()[0] = value;
        let ret = cpu.regs()[LR];
        branch(cpu, ret);
        Ok(None)
    }
}

fn main() -> Result<(), String> {
    let args = env::args_os().skip(1).collect::<Vec<_>>();
    assert_eq!(
        args.len(),
        3,
        "expected authored ELF, SDK nm output and an output directory"
    );
    let binary = fs::read(&args[0]).unwrap();
    let symbols = fs::read_to_string(&args[1]).unwrap();
    let mut vita = Vita {
        mem: Mem::new(),
        imports: Vec::new(),
        blocks: BTreeMap::new(),
        mutexes: BTreeMap::new(),
        next_addr: RAM,
        next_fd: 0,
        framebuffer: None,
        vblanks: 0,
        frames: 0,
        out: Path::new(&args[2]),
    };
    let entry = load_elf(&mut vita.mem, &binary);
    for line in symbols.lines() {
        let tokens: Vec<_> = line.split_whitespace().collect();
        if tokens.len() != 3 || tokens[1] != "T" || !tokens[2].starts_with("sce") {
            continue;
        }
        let address = u32::from_str_radix(tokens[0], 16).unwrap();
        assert!((IMAGE..IMAGE + 0x100000).contains(&address));
        // The VitaSDK import thunk begins with a zero word. Resolve this thunk
        // in emulated memory by giving it an ordinary synthetic SVC dispatch.
        assert_eq!(read_u32(&vita.mem, address), 0);
        assert_eq!(read_u32(&vita.mem, address + 12), 0xe320_f000);
        vita.mem.write_bytes(
            address,
            &(0xef00_0000 | vita.imports.len() as u32).to_le_bytes(),
        );
        vita.imports.push((address, tokens[2]));
    }
    let mut cpu = Cpu::new(1);
    cpu.regs_mut()[SP] = STACK;
    branch(&mut cpu, entry);
    let mut budget = INSTRUCTION_BUDGET;
    while budget != 0 {
        match cpu.run_or_step(&mut vita.mem, Some(&mut budget)) {
            CpuState::Svc(id) => {
                if let Some(status) = vita.import(id, &mut cpu)? {
                    assert_eq!((status, vita.frames, vita.vblanks), (0, 3, 240));
                    println!(
                        "Guest exit {status}, three exact frames, {} vblanks, {} instructions",
                        vita.vblanks,
                        INSTRUCTION_BUDGET - budget
                    );
                    return Ok(());
                }
            }
            CpuState::Normal => break,
            CpuState::Error(error) => {
                let pc = cpu.regs()[PC];
                let near = vita.mem.read_bytes_vec(pc.saturating_sub(8), 16);
                return Err(format!(
                    "{error:?} at PC {pc:#010x}, LR {:#010x}, cpsr {:#010x}, nearby {near:02x?}",
                    cpu.regs()[LR],
                    cpu.cpsr()
                ));
            }
        }
    }
    Err(format!(
        "instruction budget exhausted at {:#010x}",
        cpu.regs()[PC]
    ))
}
