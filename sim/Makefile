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
CXXFLAGS := -std=c++20 -O2 -g -Wall -Wextra -Werror -fno-exceptions -fno-rtti -I$(ROOT)/main
DEPFLAGS  = -MMD -MP

# Portable source directories (relative to the repo root).
LIB_DIRS  := main/core main/gfx main/gfx/assets main/ui main/ui/controls main/sys main/svc main/platform/host
# The shell, the app registry and one directory per app.
LIB_DIRS  += main/sys/shell main/apps $(patsubst $(ROOT)/%/,%,$(wildcard $(ROOT)/main/apps/*/))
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
cobjs = $(patsubst $(ROOT)/%.c,$(1)/obj/%.o,$(C_SRCS))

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
	$$(CC) -O2 -g -w $(2) -c $$< -o $$@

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
