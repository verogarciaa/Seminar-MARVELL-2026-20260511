// =============================================================================
// smbus_timing_config.h
// SMBus Timing Configuration loaded from JSON (Table 2, SMBus Spec 3.3.1)
// =============================================================================
#pragma once
#include <systemc>
#include <string>
#include <fstream>
#include <stdexcept>
#include <iostream>

// Minimal JSON parser for timing config (no external deps)
namespace smbus {

struct SMBusTimingConfig {
    // All times stored in sc_time for direct use in simulation
    sc_core::sc_time tBUF;       // Bus free time between STOP and START
    sc_core::sc_time tHD_STA;    // Hold time after (REPEATED) START
    sc_core::sc_time tSU_STA;    // REPEATED START setup time
    sc_core::sc_time tSU_STO;    // STOP condition setup time
    sc_core::sc_time tHD_DAT;    // Data hold time
    sc_core::sc_time tSU_DAT;    // Data setup time
    sc_core::sc_time tTIMEOUT_min; // Clock low timeout min
    sc_core::sc_time tTIMEOUT_max; // Clock low timeout max
    sc_core::sc_time tLOW;       // Clock low period
    sc_core::sc_time tHIGH_min;  // Clock high period min
    sc_core::sc_time tHIGH_max;  // Clock high period max
    sc_core::sc_time tF;         // Fall time max
    sc_core::sc_time tR;         // Rise time max
    double           fSMB_kHz;   // Operating frequency

    // Default: 100kHz class from Table 2
    SMBusTimingConfig() {
        fSMB_kHz    = 100.0;
        tBUF        = sc_core::sc_time(4.7,  sc_core::SC_US);
        tHD_STA     = sc_core::sc_time(4.0,  sc_core::SC_US);
        tSU_STA     = sc_core::sc_time(4.7,  sc_core::SC_US);
        tSU_STO     = sc_core::sc_time(4.0,  sc_core::SC_US);
        tHD_DAT     = sc_core::sc_time(0,    sc_core::SC_NS);
        tSU_DAT     = sc_core::sc_time(250,  sc_core::SC_NS);
        tTIMEOUT_min= sc_core::sc_time(25,   sc_core::SC_MS);
        tTIMEOUT_max= sc_core::sc_time(35,   sc_core::SC_MS);
        tLOW        = sc_core::sc_time(4.7,  sc_core::SC_US);
        tHIGH_min   = sc_core::sc_time(4.0,  sc_core::SC_US);
        tHIGH_max   = sc_core::sc_time(50,   sc_core::SC_US);
        tF          = sc_core::sc_time(300,  sc_core::SC_NS);
        tR          = sc_core::sc_time(1000, sc_core::SC_NS);
    }

    // Load from JSON file (simple key:value parser)
    void load(const std::string& filename) {
        std::ifstream f(filename);
        if (!f.is_open()) {
            std::cerr << "[SMBusTiming] Cannot open " << filename
                      << " - using defaults (100kHz class)\n";
            return;
        }
        std::string line;
        auto get_val = [](const std::string& l) -> double {
            auto p = l.find(':');
            if (p == std::string::npos) return 0.0;
            std::string v = l.substr(p+1);
            // strip spaces, commas, quotes
            std::string clean;
            for (char c : v)
                if (std::isdigit(c) || c=='.' || c=='-') clean += c;
            return clean.empty() ? 0.0 : std::stod(clean);
        };
        while (std::getline(f, line)) {
            if (line.find("fSMB_kHz")       != std::string::npos) fSMB_kHz = get_val(line);
            if (line.find("tBUF_us")         != std::string::npos) tBUF      = sc_core::sc_time(get_val(line), sc_core::SC_US);
            if (line.find("tHD_STA_us")      != std::string::npos) tHD_STA   = sc_core::sc_time(get_val(line), sc_core::SC_US);
            if (line.find("tSU_STA_us")      != std::string::npos) tSU_STA   = sc_core::sc_time(get_val(line), sc_core::SC_US);
            if (line.find("tSU_STO_us")      != std::string::npos) tSU_STO   = sc_core::sc_time(get_val(line), sc_core::SC_US);
            if (line.find("tHD_DAT_ns")      != std::string::npos) tHD_DAT   = sc_core::sc_time(get_val(line), sc_core::SC_NS);
            if (line.find("tSU_DAT_ns")      != std::string::npos) tSU_DAT   = sc_core::sc_time(get_val(line), sc_core::SC_NS);
            if (line.find("tTIMEOUT_ms_min") != std::string::npos) tTIMEOUT_min = sc_core::sc_time(get_val(line), sc_core::SC_MS);
            if (line.find("tTIMEOUT_ms_max") != std::string::npos) tTIMEOUT_max = sc_core::sc_time(get_val(line), sc_core::SC_MS);
            if (line.find("tLOW_us")         != std::string::npos) tLOW      = sc_core::sc_time(get_val(line), sc_core::SC_US);
            if (line.find("tHIGH_us_min")    != std::string::npos) tHIGH_min = sc_core::sc_time(get_val(line), sc_core::SC_US);
            if (line.find("tHIGH_us_max")    != std::string::npos) tHIGH_max = sc_core::sc_time(get_val(line), sc_core::SC_US);
            if (line.find("tF_ns_max")       != std::string::npos) tF        = sc_core::sc_time(get_val(line), sc_core::SC_NS);
            if (line.find("tR_ns_max")       != std::string::npos) tR        = sc_core::sc_time(get_val(line), sc_core::SC_NS);
        }
        std::cout << "[SMBusTiming] Loaded from " << filename
                  << " (fSMB=" << fSMB_kHz << " kHz)\n";
    }

    // Full clock period (tLOW + tHIGH_min)
    sc_core::sc_time clk_period() const { return tLOW + tHIGH_min; }

    // One bit transfer time (AT: includes rise/fall)
    sc_core::sc_time bit_time_at() const { return tLOW + tHIGH_min + tR + tF; }

    // One byte transfer time (9 bits: 8 data + 1 ACK)
    sc_core::sc_time byte_time_lt() const { return clk_period() * 9; }
    sc_core::sc_time byte_time_at() const { return bit_time_at() * 9; }
};

} // namespace smbus
