// =============================================================================
// smbus_payload.h
// SMBus TLM-2.0 Generic Payload Extension
// Compliant with TLM-2.0 LRM (OSCI) and SMBus Spec 3.3.1
// =============================================================================
#pragma once
#include <tlm>
#include <cstdint>
#include <vector>
#include <string>

namespace smbus {

// SMBus transaction types per SMBus Spec 3.3.1 Section 5
enum class SMBusCmd : uint8_t {
    QUICK_COMMAND   = 0,
    SEND_BYTE       = 1,
    RECEIVE_BYTE    = 2,
    WRITE_BYTE      = 3,
    WRITE_WORD      = 4,
    READ_BYTE       = 5,
    READ_WORD       = 6,
    PROCESS_CALL    = 7,
    BLOCK_WRITE     = 8,
    BLOCK_READ      = 9
};

// SMBus bus phases for AT (approximately-timed) modeling
enum class SMBusPhase : uint8_t {
    IDLE = 0,
    START,
    ADDRESS,
    ACK_ADDR,
    COMMAND,
    ACK_CMD,
    DATA_WRITE,
    DATA_READ,
    ACK_DATA,
    REPEATED_START,
    STOP
};

// Modeling style switch
enum class ModelingStyle { LT, AT };

// SMBus TLM payload extension
// Extends tlm_generic_payload with SMBus-specific fields
struct SMBusExtension : public tlm::tlm_extension<SMBusExtension> {
    uint8_t         slave_addr;     // 7-bit slave address
    bool            rw;             // false=write, true=read
    uint8_t         command_code;   // SMBus command code
    SMBusCmd        cmd_type;       // Transaction type
    std::vector<uint8_t> data;      // Payload data bytes
    uint8_t         byte_count;     // For block transfers
    bool            use_pec;        // Packet Error Code
    uint8_t         pec_byte;       // PEC value
    SMBusPhase      phase;          // Current bus phase (AT)
    bool            ack;            // ACK/NACK result
    ModelingStyle   style;          // LT or AT

    SMBusExtension()
        : slave_addr(0), rw(false), command_code(0),
          cmd_type(SMBusCmd::SEND_BYTE), byte_count(0),
          use_pec(false), pec_byte(0),
          phase(SMBusPhase::IDLE), ack(true),
          style(ModelingStyle::LT) {}

    tlm::tlm_extension_base* clone() const override {
        return new SMBusExtension(*this);
    }
    void copy_from(const tlm::tlm_extension_base& ext) override {
        *this = static_cast<const SMBusExtension&>(ext);
    }

    std::string cmd_name() const {
        switch(cmd_type) {
            case SMBusCmd::QUICK_COMMAND:  return "QUICK_CMD";
            case SMBusCmd::SEND_BYTE:      return "SEND_BYTE";
            case SMBusCmd::RECEIVE_BYTE:   return "RECV_BYTE";
            case SMBusCmd::WRITE_BYTE:     return "WRITE_BYTE";
            case SMBusCmd::WRITE_WORD:     return "WRITE_WORD";
            case SMBusCmd::READ_BYTE:      return "READ_BYTE";
            case SMBusCmd::READ_WORD:      return "READ_WORD";
            case SMBusCmd::PROCESS_CALL:   return "PROC_CALL";
            case SMBusCmd::BLOCK_WRITE:    return "BLK_WRITE";
            case SMBusCmd::BLOCK_READ:     return "BLK_READ";
            default:                       return "UNKNOWN";
        }
    }
};

// Compute CRC-8 PEC as per SMBus spec
inline uint8_t compute_pec(const std::vector<uint8_t>& bytes) {
    uint8_t crc = 0;
    for (auto b : bytes) {
        crc ^= b;
        for (int i = 0; i < 8; i++)
            crc = (crc & 0x80) ? ((crc << 1) ^ 0x07) : (crc << 1);
    }
    return crc;
}

} // namespace smbus
