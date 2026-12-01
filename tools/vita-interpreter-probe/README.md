<!-- SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon -->
<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Vita CPU interpreter host probe

Run the optimized probe with the checked-in dependency lockfile.

```sh
cargo test --locked --release --manifest-path tools/vita-interpreter-probe/Cargo.toml
```

The probe uses the pinned, MPL-2.0 `touchhle-arm-interpreter` crate through its
Rust API. It exercises ARM and Thumb interworking, SVC return and resume, guest
reads, writes and null faults, positive instruction budgets, single stepping,
VFP and context restoration, and two Thumb-2 NEON instructions emitted by the
VitaSDK build of the original Ripple Lights fixture.

This probe runs on the host with the crate's default guest memory. Integration
with Vita3K needs an entry point that accepts Vita3K's existing guest memory,
Vita thread-local registers and exclusive-monitor semantics. The pinned crate
executes one instruction if it receives a zero budget, so its caller must avoid
passing zero or the interpreter must handle zero explicitly. Native PS5 SDK
linking and Vita title execution require separate verification.
