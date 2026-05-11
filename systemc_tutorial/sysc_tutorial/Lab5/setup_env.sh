#!/usr/bin/env bash
# =============================================================================
# setup_env.sh  SystemC environment setup for Lab5 HLS exercises
#
# Usage:
#   source setup_env.sh
#
# Loads the SystemC module (version 2023-10-31) and derives all compiler/
# linker variables needed to build the three lab exercises.
# =============================================================================

# --- Load SystemC via the module system
module load systemc/2023-10-31

if [ $? -ne 0 ]; then
    echo "[setup_env] ERROR: 'module load systemc/2023-10-31' failed."
    echo "[setup_env] Make sure the module system is initialised (source /etc/profile.d/modules.sh)"
    return 1 2>/dev/null || exit 1
fi

# --- After module load, SYSTEMC (set by the app config) points to the install root
#     Derive the canonical SYSTEMC_HOME from it.
if [ -n "$SYSTEMC" ]; then
    export SYSTEMC_HOME="$SYSTEMC"
else
    echo "[setup_env] WARNING: \$SYSTEMC not set after module load; trying SYSTEMC_HOME as-is."
fi

# --- Library path so the dynamic linker finds libsystemc.so at runtime
export LD_LIBRARY_PATH="$SYSTEMC_HOME/lib-linux64:$LD_LIBRARY_PATH"

# --- Compiler shorthand (matches the lab guide compile command)
export SYSTEMC_CXXFLAGS="-std=c++03 -I. -I$SYSTEMC_HOME/include"
export SYSTEMC_LDFLAGS="-L. -L$SYSTEMC_HOME/lib-linux64 -Wl,-rpath=$SYSTEMC_HOME/lib-linux64 -lsystemc -lm"

echo "[setup_env] Loaded module  : systemc/2023-10-31"
echo "[setup_env] SYSTEMC_HOME   = $SYSTEMC_HOME"
echo "[setup_env] LD_LIBRARY_PATH= $LD_LIBRARY_PATH"
echo ""
echo "[setup_env] To compile a project manually:"
echo "  g++ \$SYSTEMC_CXXFLAGS <your_files.cpp> \$SYSTEMC_LDFLAGS -o <output>"
echo ""
echo "[setup_env] Or use the Makefile in each exercise directory:"
echo "  cd ex1_mux     && make"
echo "  cd ex2_counter && make"
echo "  cd ex3_fsm     && make"
