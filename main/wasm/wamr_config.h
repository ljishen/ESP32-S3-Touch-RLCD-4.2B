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

// App::compile (wasm/runtime.cpp) loads with wasm_binary_freeable and frees the
// module's file when it returns. WAMR then copies names and data segments into
// the pool, and the fast interpreter runs its own translated code; these
// options would keep pointers into the freed file instead (the classic
// interpreter running the file in place, a lazy JIT compiling from it after
// the load, custom sections, the debugger's view of the file, GC string
// literals). The interpreter, JIT and GC conditions are those of WAMR's own
// wasm_runtime_is_underlying_binary_freeable.
// config.h fills in WAMR's defaults first; its guard keeps it to this once.
#include "../../third_party/wamr/core/config.h"
#if WASM_ENABLE_INTERP != 0 && WASM_ENABLE_FAST_INTERP == 0
#error "wasm_binary_freeable needs the fast interpreter: the classic one runs the module's file in place"
#endif
#if (WASM_ENABLE_JIT != 0 || WASM_ENABLE_FAST_JIT != 0) && WASM_ENABLE_LAZY_JIT != 0
#error "wasm_binary_freeable: a lazy JIT compiles from the module's file after App::compile frees it"
#endif
#if WASM_ENABLE_LOAD_CUSTOM_SECTION != 0
#error "wasm_binary_freeable: custom sections point into the module's file, which App::compile frees"
#endif
#if WASM_ENABLE_DEBUG_INTERP != 0
#error "wasm_binary_freeable: the debugger reads the module's file, which App::compile frees"
#endif
#if WASM_ENABLE_GC != 0 && WASM_ENABLE_STRINGREF != 0
#error "wasm_binary_freeable: GC string literals point into the module's file, which App::compile frees"
#endif
