## SMBus TLM-2.0 SystemC Simulation
## Build system for smbus_test
## Requires: SystemC 3.0.0 with TLM-2.0 (built with GCC 13)

# ============================================================
# Configuration - adjust paths to your SystemC installation
# ============================================================
#SYSTEMC_HOME ?= /usr/local/systemc-2.3.3
#GCC13        := 
CXX          ?= $(GCC13)/bin/g++
CXXFLAGS     := -std=c++17 -O2 -Wall -Wno-unused-variable -Wno-overloaded-virtual \
                -DSC_ALLOW_DEPRECATED_IEEE_API
INCLUDES     := -I$(SYSTEMC_HOME)/include -I.
LDFLAGS      := -L$(SYSTEMC_HOME)/lib-linux64 -lsystemc -lm \
                -Wl,-rpath,$(SYSTEMC_HOME)/lib-linux64 \
                -Wl,-rpath,$(GCC13)/lib64

# ============================================================
# Targets
# ============================================================
TARGET    := smbus_sim
UT_TARGET := smbus_unit_test

HEADERS   := smbus_payload.h smbus_timing_config.h smbus_bus.h \
             smbus_controller.h smbus_slave.h

# ============================================================
all: $(TARGET) $(UT_TARGET)

# Main simulation binary
$(TARGET): smbus_top.cpp $(HEADERS)
	$(CXX) $(CXXFLAGS) $(INCLUDES) -o $@ smbus_top.cpp $(LDFLAGS)
	@echo "Build OK: $(TARGET)"

# Unit test binary
$(UT_TARGET): smbus_unit_test.cpp $(HEADERS)
	$(CXX) $(CXXFLAGS) $(INCLUDES) -o $@ smbus_unit_test.cpp $(LDFLAGS)
	@echo "Build OK: $(UT_TARGET)"

# ============================================================
# Run targets — main simulation
# ============================================================
run_lt: $(TARGET)
	./$(TARGET) --lt 2>&1 | tee sim_lt.log

run_at: $(TARGET)
	./$(TARGET) --at 2>&1 | tee sim_at.log

run_json: $(TARGET)
	./$(TARGET) --at --json=smbus_timing.json 2>&1 | tee sim_at_json.log

# ============================================================
# Run targets — unit tests
# LT mode (default timing: 100kHz min)
# ============================================================
test: $(UT_TARGET)
	./$(UT_TARGET) --lt --json=smbus_timing_100khz_min.json 2>&1 | tee ut_lt_100khz.log
	@echo "--- Unit test exit code: $$?"

test_lt: $(UT_TARGET)
	./$(UT_TARGET) --lt --json=smbus_timing_100khz_min.json 2>&1 | tee ut_lt_100khz.log

test_at: $(UT_TARGET)
	./$(UT_TARGET) --at --json=smbus_timing_100khz_min.json 2>&1 | tee ut_at_100khz.log

test_400khz_min: $(UT_TARGET)
	./$(UT_TARGET) --lt --json=smbus_timing_400khz_min.json 2>&1 | tee ut_lt_400khz_min.log

test_400khz_max: $(UT_TARGET)
	./$(UT_TARGET) --lt --json=smbus_timing_400khz_max.json 2>&1 | tee ut_lt_400khz_max.log

test_1mhz_min: $(UT_TARGET)
	./$(UT_TARGET) --lt --json=smbus_timing_1mhz_min.json 2>&1 | tee ut_lt_1mhz_min.log

test_1mhz_max: $(UT_TARGET)
	./$(UT_TARGET) --lt --json=smbus_timing_1mhz_max.json 2>&1 | tee ut_lt_1mhz_max.log

# Run all timing variants
test_all: $(UT_TARGET)
	@echo "=== Running all timing variants ==="
	./$(UT_TARGET) --lt --json=smbus_timing_100khz_min.json --seed=100 2>&1 | tee ut_100khz_min.log
	./$(UT_TARGET) --lt --json=smbus_timing_400khz_min.json --seed=200 2>&1 | tee ut_400khz_min.log
	./$(UT_TARGET) --lt --json=smbus_timing_400khz_max.json --seed=300 2>&1 | tee ut_400khz_max.log
	./$(UT_TARGET) --lt --json=smbus_timing_1mhz_min.json   --seed=400 2>&1 | tee ut_1mhz_min.log
	./$(UT_TARGET) --lt --json=smbus_timing_1mhz_max.json   --seed=500 2>&1 | tee ut_1mhz_max.log
	@echo "=== All variants complete ==="

# ============================================================
clean:
	rm -f $(TARGET) $(UT_TARGET) *.vcd *.log

# Remove all VCD traces from the results directory
clean_results:
	rm -f results/*.vcd
	@echo 'results/ VCD traces removed'

.PHONY: all run_lt run_at run_json \
        test test_lt test_at \
        test_400khz_min test_400khz_max \
        test_1mhz_min test_1mhz_max test_all \
        clean
