// The build options of WebAssembly Micro Runtime (third_party/wamr), the same
// for the firmware (main/CMakeLists.txt) and the host build (sim/Makefile):
// both force-include this file into every WAMR source, and add on the command
// line only the target, the platform layer and that platform's own options
// (WASM_MEM_DUAL_BUS_MIRROR on the board, WASM_HAVE_MREMAP on Linux).
//
// The fast interpreter with instruction metering, and no WASI or libc, so an
// app reaches the system only through main/wasm. No bulk memory: one
// memory.fill or memory.copy of any length counts as one instruction, which
// would let an app slip its budget. Bounds are checked in software: Xtensa has
// no guard pages, and on the host it keeps WAMR working under ASan.
#pragma once

#define WASM_ENABLE_INTERP 1
#define WASM_ENABLE_FAST_INTERP 1
#define WASM_ENABLE_INSTRUCTION_METERING 1
#define WASM_ENABLE_BULK_MEMORY 0
#define WASM_ENABLE_SHRUNK_MEMORY 1
#define WASM_ENABLE_MULTI_MODULE 0
#define WASM_ENABLE_SHARED_MEMORY 0
#define WASM_ENABLE_MINI_LOADER 0
#define WASM_DISABLE_HW_BOUND_CHECK 1
#define WASM_DISABLE_STACK_HW_BOUND_CHECK 1

// The runtime's own structures come out of the pool given to wasm_runtime_full_init
// (wasm/runtime.cpp), not the system heap.
#define BH_MALLOC wasm_runtime_malloc
#define BH_FREE wasm_runtime_free
