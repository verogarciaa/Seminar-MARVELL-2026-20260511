# =============================================================================
# Top-level Makefile for TLM-2.0 Tutorial
# Usage:
#   make all          - build all examples
#   make run          - build and run all examples
#   make clean        - remove all build artifacts
#   make ex=05        - build only example 05
#   make run ex=05    - build and run only example 05
#
# Requires:  module load gcc/13.2.0   (loaded automatically per recipe)
# =============================================================================

SHELL := /bin/bash

SYSTEMC_HOME ?= /usr/local/systemc
export SYSTEMC_HOME

# Source module system and load GCC 13.2.0 for every recipe shell
#MODULE_LOAD = source /etc/profile.d/modules.sh 2>/dev/null || source /usr/share/Modules/init/bash 2>/dev/null || true ; module load gcc/13.2.0 2>/dev/null || true ;
MODULE_LOAD = module load gcc/13.2.0 2>/dev/null || true ;
export MODULE_LOAD

EXAMPLES := \
    01_sc_basics           \
    02_tlm_concepts        \
    03_generic_payload     \
    04_sockets             \
    05_lt_basic            \
    06_temporal_decoupling \
    07_dmi                 \
    08_debug_transport     \
    09_at_basic            \
    10_peq                 \
    11_at_4phase           \
    12_router              \
    13_lt_at_adapter       \
    14_lt_system           \
    15_at_system

# If ex= is specified, filter to matching example(s)
ifdef ex
EXAMPLES := $(filter $(ex)_%,$(EXAMPLES))
ifeq ($(EXAMPLES),)
$(error No example matching '$(ex)'. Use the two-digit prefix, e.g. ex=05)
endif
endif

EXAMPLE_DIRS := $(addprefix examples/,$(EXAMPLES))

.PHONY: all run clean $(EXAMPLE_DIRS) $(addsuffix /run,$(EXAMPLE_DIRS)) $(addsuffix /clean,$(EXAMPLE_DIRS))

# ---- Build all ---------------------------------------------------------------
all: $(EXAMPLE_DIRS)

$(EXAMPLE_DIRS):
	@echo ""
	@echo ">>> Building $@ <<<"
	$(MODULE_LOAD) $(MAKE) -C $@

# ---- Run all -----------------------------------------------------------------
run: $(addsuffix /run,$(EXAMPLE_DIRS))

$(addsuffix /run,$(EXAMPLE_DIRS)):
	@echo ""
	@echo ">>> Running $(patsubst %/run,%,$@) <<<"
	$(MODULE_LOAD) $(MAKE) -C $(patsubst %/run,%,$@) run

# ---- Clean all ---------------------------------------------------------------
clean: $(addsuffix /clean,$(EXAMPLE_DIRS))

$(addsuffix /clean,$(EXAMPLE_DIRS)):
	$(MAKE) -C $(patsubst %/clean,%,$@) clean

# ---- Help --------------------------------------------------------------------
.PHONY: help
help:
	@echo "TLM-2.0 Tutorial Build System"
	@echo ""
	@echo "  make all            Build all examples"
	@echo "  make run            Build and run all examples"
	@echo "  make clean          Remove all build artifacts"
	@echo "  make ex=05          Build only example 05"
	@echo "  make run ex=05      Build and run only example 05"
	@echo ""
	@echo "  SYSTEMC_HOME=$(SYSTEMC_HOME)"
	@echo ""
	@echo "  GCC: loaded via  module load gcc/13.2.0"
	@echo ""
	@echo "Examples:"
	@for d in $(EXAMPLES); do echo "  $$d"; done
