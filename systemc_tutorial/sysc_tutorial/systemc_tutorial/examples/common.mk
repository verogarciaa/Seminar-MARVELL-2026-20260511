# Per-example Makefile template
# Variables that must be set before including this file:
#   TARGET        - name of the output binary
#   SYSTEMC_HOME  - path to SystemC installation
#   SRCS          - list of .cpp source files (default: main.cpp)

SRCS     ?= main.cpp

SHELL    := /bin/bash

CXX      := g++

SC_CXXFLAGS := -std=c++17 -Wall -Wno-overloaded-virtual -g \
               -I$(SYSTEMC_HOME)/include \
               -I$(SYSTEMC_HOME)/include/tlm_utils

SC_LDFLAGS  := -L$(SYSTEMC_HOME)/lib-linux64 -lsystemc \
               -Wl,-rpath,$(SYSTEMC_HOME)/lib-linux64

OBJS := $(SRCS:.cpp=.o)

# Source module init + load gcc/13.2.0 inside each recipe shell
MODULE_LOAD = source /etc/profile.d/modules.sh 2>/dev/null \
              || source /usr/share/Modules/init/bash 2>/dev/null \
              || true ; module load gcc/13.2.0 2>/dev/null || true ;

# Derive the gcc 13 lib64 dir at runtime so libstdc++.so.6 is found
GCC13_LIB = $$(source /etc/profile.d/modules.sh 2>/dev/null; module load gcc/13.2.0 2>/dev/null; dirname $$(g++ --print-file-name=libstdc++.so))

.PHONY: all run clean

all: $(TARGET)

$(TARGET): $(OBJS)
	$(MODULE_LOAD) $(CXX) $(SC_CXXFLAGS) -o $@ $^ $(SC_LDFLAGS)

%.o: %.cpp
	$(MODULE_LOAD) $(CXX) $(SC_CXXFLAGS) -c -o $@ $<

run: all
	$(MODULE_LOAD) LD_LIBRARY_PATH=$(SYSTEMC_HOME)/lib-linux64:$(GCC13_LIB):$$LD_LIBRARY_PATH ./$(TARGET)

clean:
	rm -f $(OBJS) $(TARGET)
