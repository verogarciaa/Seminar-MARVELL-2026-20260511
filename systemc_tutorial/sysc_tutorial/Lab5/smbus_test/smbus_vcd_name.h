// =============================================================================
// smbus_vcd_name.h
// VCD trace filename generator
//
// Default filename: results/smbus_trace_<STYLE>_<NNN>.vcd
//   STYLE  = "LT" or "AT"
//   NNN    = 3-digit zero-padded incremental index (001, 002, ...)
//            starting from 001, incrementing until no existing file is found.
//   dir    = output directory, created automatically if it does not exist.
//            Defaults to "results".
//
// Usage:
//   std::string base = smbus_vcd_filename("AT");
//   // e.g. "results/smbus_trace_AT_003"
//   sc_trace_file* vcd = sc_create_vcd_trace_file(base.c_str());
//
// Note: sc_create_vcd_trace_file appends ".vcd" automatically.
// =============================================================================
#pragma once
#include <string>
#include <sstream>
#include <iomanip>
#include <iostream>
#include <sys/stat.h>
#include <errno.h>

namespace smbus {

// Returns true if the filesystem entry exists (file or directory).
inline bool path_exists(const std::string& path) {
    struct stat st;
    return (stat(path.c_str(), &st) == 0);
}

// Creates directory at 'dir' if it does not already exist.
// Prints a one-line message on creation or error.
// Returns true on success (or if the directory already existed).
inline bool ensure_dir(const std::string& dir) {
    if (path_exists(dir))
        return true;
    if (mkdir(dir.c_str(), 0755) == 0) {
        std::cout << "[VCD] Created output directory: " << dir << "\n";
        return true;
    }
    // mkdir failed — but a parallel process may have created it just now
    if (errno == EEXIST)
        return true;
    std::cerr << "[VCD] ERROR: could not create directory '" << dir
              << "': " << strerror(errno) << "\n";
    return false;
}

// Returns the next available VCD base path (without .vcd extension).
// Format: <dir>/smbus_trace_<style>_<NNN>
// The output directory is created automatically if it does not exist.
inline std::string smbus_vcd_filename(const std::string& style,
                                      const std::string& prefix = "smbus_trace",
                                      const std::string& dir    = "results")
{
    ensure_dir(dir);

    for (int n = 1; n <= 999; n++) {
        std::ostringstream oss;
        oss << dir << "/" << prefix << "_" << style << "_"
            << std::setw(3) << std::setfill('0') << n;
        std::string base = oss.str();
        if (!path_exists(base + ".vcd"))
            return base;
    }
    // Fallback (should never happen in practice)
    return dir + "/" + prefix + "_" + style + "_overflow";
}

} // namespace smbus
