# Host build: unit tests and the simulator. Run it in the project's build
# environment from anywhere: tools/env.sh make -C sim test
comma := ,
ROOT  := $(abspath $(dir $(lastword $(MAKEFILE_LIST)))..)
BUILD := $(ROOT)/build/host

CXX      ?= g++
# Objects from another compiler (this machine's own g++ against the container's)
# do not link or run together: start the build over when the compiler changes.
COMPILER := $(shell $(CXX) -dumpmachine) $(shell $(CXX) -dumpfullversion)
ifneq ($(COMPILER),$(file < $(BUILD)/compiler))
$(shell rm -rf $(BUILD) && mkdir -p $(BUILD) && echo '$(COMPILER)' > $(BUILD)/compiler)
endif
CXXFLAGS := -std=c++20 -O2 -g -Wall -Wextra -Werror -fno-exceptions -fno-rtti -I$(ROOT)/main \
            -I$(ROOT)/third_party/wamr/core/iwasm/include -I$(ROOT)/third_party/micro-ecc
DEPFLAGS  = -MMD -MP

# Portable source directories (relative to the repo root).
LIB_DIRS  := main/core main/gfx main/gfx/assets main/ui main/ui/controls main/sys main/svc main/platform/host
# The shell, the app registry and one directory per app.
LIB_DIRS  += main/sys/shell main/apps $(patsubst $(ROOT)/%/,%,$(wildcard $(ROOT)/main/apps/*/))
# Installed apps: the WebAssembly host.
LIB_DIRS  += main/wasm
TEST_DIR  := tests/unit
# Sources in TEST_DIR that carry their own main() instead of joining the test runner.
TEST_PROGRAMS := gfx_specimen

LIB_SRCS  := $(foreach d,$(LIB_DIRS),$(wildcard $(ROOT)/$(d)/*.cpp))
ALL_TEST_SRCS := $(wildcard $(ROOT)/$(TEST_DIR)/*.cpp)
TEST_SRCS := $(filter-out $(TEST_PROGRAMS:%=$(ROOT)/$(TEST_DIR)/%.cpp),$(ALL_TEST_SRCS))

# The simulator runner and its demo scene.
SIM_SRCS  := $(wildcard $(ROOT)/sim/*.cpp $(ROOT)/sim/demo/*.cpp $(ROOT)/sim/demo/gallery/*.cpp)

objs = $(patsubst $(ROOT)/%.cpp,$(1)/obj/%.o,$(2))
# Vendored C (see THIRD_PARTY_NOTICES.md): built as C, without this project's warnings.
C_SRCS := $(ROOT)/third_party/tjpgd/tjpgd.c
# micro-ecc (tools/vendor_uecc.sh), with its options in main/core/uecc_config.h.
UECC_SRCS := $(ROOT)/third_party/micro-ecc/uECC.c
C_SRCS += $(UECC_SRCS)
# WebAssembly Micro Runtime (tools/vendor_wamr.sh), with the options the
# firmware uses (main/wasm/wamr_config.h) and the Linux platform layer.
WAMR      := $(ROOT)/third_party/wamr
WAMR_ARCH := $(if $(findstring aarch64,$(COMPILER)),AARCH64,X86_64)
# The native-call bridge is assembly, one file per architecture.
WAMR_ASM  := $(WAMR)/core/iwasm/common/arch/invokeNative_$(if $(findstring aarch64,$(COMPILER)),aarch64,em64).s
WAMR_SRCS := $(sort $(shell find $(WAMR) -name '*.c' -not -path '*/platform/esp-idf/*'))
WAMR_CFLAGS := -include $(ROOT)/main/wasm/wamr_config.h \
    -DBUILD_TARGET_$(WAMR_ARCH) -DBH_PLATFORM_LINUX -D_GNU_SOURCE \
    -DWASM_HAVE_MREMAP=1 -DWASM_DISABLE_WRITE_GS_BASE=1 \
    $(addprefix -I$(WAMR)/core/,iwasm/include iwasm/common iwasm/interpreter shared/platform/linux \
                                shared/platform/include shared/mem-alloc shared/utils)
C_SRCS += $(WAMR_SRCS)
cobjs = $(patsubst $(ROOT)/%.c,$(1)/obj/%.o,$(C_SRCS)) $(patsubst $(ROOT)/%.s,$(1)/obj/%.o,$(WAMR_ASM))

.PHONY: all test test-asan specimen clean
all: test

# One rule set per variant so normal and sanitizer objects never mix.
# $(1) = variant output directory, $(2) = extra compile and link flags.
define variant
$(1)/obj/%.o: $(ROOT)/%.cpp
	@mkdir -p $$(@D)
	$$(CXX) $$(CXXFLAGS) $(2) $$(DEPFLAGS) -c $$< -o $$@

$(1)/obj/%.o: $(ROOT)/%.c
	@mkdir -p $$(@D)
	$$(CC) -O2 -g -w $(2) $$(VENDOR_CFLAGS) -c $$< -o $$@

$(1)/obj/%.o: $(ROOT)/%.s
	@mkdir -p $$(@D)
	$$(CC) -Wa,--noexecstack $(2) -c $$< -o $$@

$$(patsubst $(ROOT)/%.c,$(1)/obj/%.o,$$(UECC_SRCS)): VENDOR_CFLAGS := -include $(ROOT)/main/core/uecc_config.h
$$(patsubst $(ROOT)/%.c,$(1)/obj/%.o,$$(UECC_SRCS)): $(ROOT)/main/core/uecc_config.h
$$(patsubst $(ROOT)/%.c,$(1)/obj/%.o,$$(WAMR_SRCS)): VENDOR_CFLAGS := $$(WAMR_CFLAGS)
$$(patsubst $(ROOT)/%.c,$(1)/obj/%.o,$$(WAMR_SRCS)): $(ROOT)/main/wasm/wamr_config.h

$(1)/unit_tests: $$(call objs,$(1),$$(LIB_SRCS) $$(TEST_SRCS)) $$(call cobjs,$(1))
	$$(CXX) $$(CXXFLAGS) $(2) $$^ -o $$@

$(1)/gfx_specimen: $$(call objs,$(1),$$(LIB_SRCS) $(ROOT)/$(TEST_DIR)/gfx_specimen.cpp) $$(call cobjs,$(1))
	$$(CXX) $$(CXXFLAGS) $(2) $$^ -o $$@

$(1)/sim: $$(call objs,$(1),$$(LIB_SRCS) $$(SIM_SRCS)) $$(call cobjs,$(1))
	$$(CXX) $$(CXXFLAGS) $(2) $$^ -o $$@

-include $$(patsubst %.o,%.d,$$(call objs,$(1),$$(SIM_SRCS)))
-include $$(patsubst %.o,%.d,$$(call objs,$(1),$$(LIB_SRCS) $$(ALL_TEST_SRCS)))
endef

$(eval $(call variant,$(BUILD),))
$(eval $(call variant,$(BUILD)/asan,-fsanitize=address$(comma)undefined -fno-omit-frame-pointer))
# WAMR finds a native stack overflow by comparing a local's address with the
# thread's stack, which ASan's frames for use-after-return move to the heap; and
# its fast interpreter reads unaligned operands on purpose where the CPU allows it.
$(patsubst $(ROOT)/%.c,$(BUILD)/asan/obj/%.o,$(WAMR_SRCS)): \
    VENDOR_CFLAGS := $(WAMR_CFLAGS) --param asan-use-after-return=0 -fno-sanitize=alignment

test: $(BUILD)/unit_tests
	cd $(BUILD) && ./unit_tests

test-asan: $(BUILD)/asan/unit_tests
	cd $(BUILD)/asan && ./unit_tests

specimen: $(BUILD)/gfx_specimen
	cd $(BUILD) && ./gfx_specimen

clean:
	rm -rf $(ROOT)/build/host

# The simulator: build/host/sim reads console commands on stdin (tools/simctl.py).
.PHONY: sim test-ui
sim: $(BUILD)/sim

# Every scenario script, one after another; the first failure stops the run.
test-ui: $(BUILD)/sim
	@set -e; for script in $(sort $(wildcard $(ROOT)/tests/ui/test_*.py)); do \
		echo "== $$script"; python3 $$script; \
	done
