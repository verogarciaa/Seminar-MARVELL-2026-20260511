# =============================================================================
# ex1_mux/Makefile
# Requires: source ../setup_env.csh  (sets SYSTEMC_HOME, SYSTEMC_CXXFLAGS,
#                                      SYSTEMC_LDFLAGS, LD_LIBRARY_PATH)
# =============================================================================

CXX      = g++
CXXFLAGS = $(SYSTEMC_CXXFLAGS)
LDFLAGS  = $(SYSTEMC_LDFLAGS)

TARGET   = mux_sim
SRCS     = main.cpp Mux.cpp Mux_tb.cpp
OBJS     = $(SRCS:.cpp=.o)

.PHONY: all run clean check_env

all: check_env $(TARGET)

check_env:
ifndef SYSTEMC_HOME
	$(error SYSTEMC_HOME is not set. Run: source ../setup_env.csh)
endif

$(TARGET): $(OBJS)
	$(CXX) $(OBJS) $(LDFLAGS) -o $@

%.o: %.cpp
	$(CXX) $(CXXFLAGS) -c $< -o $@

run: $(TARGET)
	./$(TARGET)

clean:
	rm -f $(TARGET) $(OBJS) *.vcd
