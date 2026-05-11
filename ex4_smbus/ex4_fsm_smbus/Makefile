# =============================================================================
# ex4_fsm_smbus/Makefile
# Builds the ex4 FSM + SMBus Wrapper simulation.
#
# Requires SystemC 3.0.0 with TLM-2.0.
# Uses the same GCC and SystemC as smbus_test.
#
# Usage:
#   make          -> build (LT default)
#   make run      -> run with LT
#   make run_at   -> run with AT
#   make clean
# =============================================================================

#SYSTEMC_HOME ?= /
#GCC13        := /
CXX          ?= $(GCC13)/bin/g++

CXXFLAGS := -std=c++17 -O2 -Wall -Wno-unused-variable -Wno-overloaded-virtual \
            -DSC_ALLOW_DEPRECATED_IEEE_API \
            -DSC_INCLUDE_DYNAMIC_PROCESSES
INCLUDES := -I$(SYSTEMC_HOME)/include -I. -I../smbus_test
LDFLAGS  := -L$(SYSTEMC_HOME)/lib-linux64 -lsystemc -lm \
            -Wl,-rpath,$(SYSTEMC_HOME)/lib-linux64 \
            -Wl,-rpath,$(GCC13)/lib64

TARGET := fsm_sim
SRCS   := main.cpp fsm.cpp fsm_tb.cpp
OBJS   := $(SRCS:.cpp=.o)

SMBUS_HEADERS := ../smbus_test/smbus_bus.h \
                 ../smbus_test/smbus_controller.h \
                 ../smbus_test/smbus_slave.h \
                 ../smbus_test/smbus_payload.h \
                 ../smbus_test/smbus_timing_config.h

LOCAL_HEADERS := fsm.h fsm_tb.h smbus_wrapper.h fsm_bridge.h

.PHONY: all run run_at clean check_env

all: check_env $(TARGET)

check_env:
ifndef SYSTEMC_HOME
	$(error SYSTEMC_HOME is not set)
endif

$(TARGET): $(OBJS)
	$(CXX) $(OBJS) $(LDFLAGS) -o $@
	@echo "Build OK: $(TARGET)"

%.o: %.cpp $(LOCAL_HEADERS) $(SMBUS_HEADERS)
	$(CXX) $(CXXFLAGS) $(INCLUDES) -c $< -o $@

run: $(TARGET)
	./$(TARGET) --lt

run_at: $(TARGET)
	./$(TARGET) --at

clean:
	rm -f $(TARGET) $(OBJS) *.vcd *.log
