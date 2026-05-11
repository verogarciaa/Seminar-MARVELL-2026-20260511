// =============================================================================
// ex4_fsm_smbus/smbus_wrapper.h
// SMBus Wrapper Device - TLM-2.0 target that wraps SMBusController + SMBusSlave
//
// Memory map (base = 0x7F00000):
//   Offset 0x00 (REG_CMD,  16 bytes):
//     bits [15:8] = SMBus slave address to target
//     bits [ 7:0] = operation: 0=read, 1=write
//     Writing this register triggers the SMBus transaction.
//
//   Offset 0x10 (REG_DATA, 16 bytes):
//     Holds the value read from / written to the SMBus slave register.
//     On a write operation: the FSM key_data (16-bit) is written here first,
//     then the SMBus WRITE_WORD is issued to the slave.
//     On a read operation: after the SMBus READ_WORD, the result appears here.
//
// Toggle behavior:
//   The wrapper alternates between WRITE and READ on successive "open" events:
//     1st open -> WRITE  (write key_data to SMBus slave)
//     2nd open -> READ   (read back from SMBus slave, compare with written value)
//     3rd open -> WRITE  ...
//
// OK check:
//   After a READ, if the value read equals the value written in the previous
//   WRITE, prints "OK" to stdout.
//
// LT/AT switch: constructor parameter ModelingStyle (default LT).
// =============================================================================
#pragma once
#define SC_INCLUDE_DYNAMIC_PROCESSES
#include <systemc>
#include <tlm>
#include <tlm_utils/simple_target_socket.h>
#include <cstdint>
#include <iomanip>
#include <iostream>

// SMBus includes (from smbus_test folder)
#include "../smbus_test/smbus_bus.h"
#include "../smbus_test/smbus_controller.h"
#include "../smbus_test/smbus_slave.h"
#include "../smbus_test/smbus_payload.h"

// Register offsets within the wrapper
static const uint64_t WRAPPER_BASE    = 0x7F00000ULL;
static const uint64_t REG_CMD_OFFSET  = 0x00;
static const uint64_t REG_DATA_OFFSET = 0x10;

// SMBus slave address used internally
static const uint8_t  SMBUS_SLAVE_ADDR = 0x48;
// SMBus command code (register index on the slave)
static const uint8_t  SMBUS_REG_CODE   = 0x00;

SC_MODULE(SmBusWrapperDevice)
{
    // TLM target socket - receives transactions from the FSM bridge
    tlm_utils::simple_target_socket<SmBusWrapperDevice> target_socket;

    // Internal SMBus infrastructure
    smbus::SMBusBus*        m_bus;
    smbus::SMBusController* m_ctrl;
    smbus::SMBusSlave*      m_slave;

    // Internal registers (16 bytes each, we use the first 2 bytes)
    uint8_t reg_cmd [16];   // [1]=slave_addr, [0]=operation
    uint8_t reg_data[16];   // [1:0] = 16-bit data value

    // Toggle state: false=next is WRITE, true=next is READ
    bool m_next_is_read;

    // Last written value (for OK comparison)
    uint16_t m_last_written;

    // Modeling style
    smbus::ModelingStyle m_style;

    // Arbiter (single slave, simple passthrough)
    // We use a minimal inline arbiter via direct socket binding
    // (controller socket -> slave socket directly, single slave)

    SC_HAS_PROCESS(SmBusWrapperDevice);

    SmBusWrapperDevice(sc_core::sc_module_name nm,
                       smbus::ModelingStyle style = smbus::ModelingStyle::LT,
                       const std::string& timing_json = "")
        : sc_module(nm),
          target_socket("target_socket"),
          m_next_is_read(false),
          m_last_written(0),
          m_style(style)
    {
        // Zero-init registers
        std::memset(reg_cmd,  0, sizeof(reg_cmd));
        std::memset(reg_data, 0, sizeof(reg_data));

        // Create shared SMBus bus
        m_bus  = new smbus::SMBusBus("smbus_bus");

        // Create controller and slave
        m_ctrl  = new smbus::SMBusController("smbus_ctrl",
                                              m_bus, style, timing_json);
        m_slave = new smbus::SMBusSlave("smbus_slave",
                                         SMBUS_SLAVE_ADDR,
                                         m_bus, style, timing_json);

        // Bind controller socket directly to slave socket (single slave)
        m_ctrl->socket.bind(m_slave->socket);

        // Register TLM transport
        target_socket.register_b_transport(this, &SmBusWrapperDevice::b_transport);
    }

    ~SmBusWrapperDevice() {
        delete m_ctrl;
        delete m_slave;
        delete m_bus;
    }

    // =========================================================================
    // b_transport: called by the FSM bridge
    //
    // The FSM bridge writes to REG_CMD to trigger a transaction.
    // Address encoding:
    //   trans.address = WRAPPER_BASE + offset
    //   offset 0x00 = REG_CMD  write -> triggers SMBus operation
    //   offset 0x10 = REG_DATA read  -> returns last read value
    // =========================================================================
    void b_transport(tlm::tlm_generic_payload& trans, sc_core::sc_time& delay)
    {
        uint64_t addr   = trans.get_address();
        uint64_t offset = addr - WRAPPER_BASE;
        uint8_t* ptr    = trans.get_data_ptr();
        unsigned len    = trans.get_data_length();

        if (trans.get_command() == tlm::TLM_WRITE_COMMAND) {
            if (offset == REG_CMD_OFFSET && len >= 2) {
                // Write to REG_CMD: ptr[1]=slave_addr, ptr[0]=operation
                reg_cmd[0] = ptr[0];  // operation
                reg_cmd[1] = ptr[1];  // slave_addr
                uint8_t  slave_addr = reg_cmd[1];
                uint8_t  operation  = reg_cmd[0]; // 0=read, 1=write (from FSM)
                // But we toggle internally regardless of what FSM says:
                do_smbus_transaction(slave_addr, delay);
                trans.set_response_status(tlm::TLM_OK_RESPONSE);
            } else if (offset == REG_DATA_OFFSET && len >= 2) {
                reg_data[0] = ptr[0];
                reg_data[1] = ptr[1];
                trans.set_response_status(tlm::TLM_OK_RESPONSE);
            } else {
                trans.set_response_status(tlm::TLM_ADDRESS_ERROR_RESPONSE);
            }
        } else if (trans.get_command() == tlm::TLM_READ_COMMAND) {
            if (offset == REG_DATA_OFFSET && len >= 2) {
                ptr[0] = reg_data[0];
                ptr[1] = reg_data[1];
                trans.set_response_status(tlm::TLM_OK_RESPONSE);
            } else {
                trans.set_response_status(tlm::TLM_ADDRESS_ERROR_RESPONSE);
            }
        } else {
            trans.set_response_status(tlm::TLM_COMMAND_ERROR_RESPONSE);
        }
    }

private:
    // =========================================================================
    // do_smbus_transaction: toggle between WRITE and READ
    //
    // The FSM bridge writes the key_data into reg_data before calling here.
    // On WRITE: send key_data to SMBus slave via WRITE_WORD
    // On READ:  read back from SMBus slave via READ_WORD, compare with written
    // =========================================================================
    void do_smbus_transaction(uint8_t slave_addr, sc_core::sc_time& delay)
    {
        if (!m_next_is_read) {
            // --- WRITE ---
            uint16_t val = (uint16_t)(reg_data[0] | ((uint16_t)reg_data[1] << 8));
            m_last_written = val;

            std::vector<uint8_t> data = { reg_data[0], reg_data[1] };
            bool ok = m_ctrl->execute(slave_addr,
                                      smbus::SMBusCmd::WRITE_WORD,
                                      SMBUS_REG_CODE,
                                      data,
                                      false /*rw=write*/);

            std::cout << "[" << sc_core::sc_time_stamp() << "] "
                      << "SmBusWrapper WRITE"
                      << " slave=0x" << std::hex << (int)slave_addr
                      << " data=0x"  << std::setw(4) << std::setfill('0') << val
                      << " ok=" << ok << std::dec << "\n";

            m_next_is_read = true;  // next time: READ

        } else {
            // --- READ ---
            std::vector<uint8_t> data = { 0, 0 };
            bool ok = m_ctrl->execute(slave_addr,
                                      smbus::SMBusCmd::READ_WORD,
                                      SMBUS_REG_CODE,
                                      data,
                                      true /*rw=read*/);

            uint16_t read_val = (uint16_t)(data[0] | ((uint16_t)data[1] << 8));

            // Update reg_data with read result
            reg_data[0] = data[0];
            reg_data[1] = data[1];

            std::cout << "[" << sc_core::sc_time_stamp() << "] "
                      << "SmBusWrapper READ"
                      << " slave=0x" << std::hex << (int)slave_addr
                      << " data=0x"  << std::setw(4) << std::setfill('0') << read_val
                      << " ok=" << ok << std::dec << "\n";

            // OK check: read value must equal last written value
            if (ok && read_val == m_last_written) {
                std::cout << ">>> OK: read back 0x"
                          << std::hex << std::setw(4) << std::setfill('0') << read_val
                          << " matches written 0x"
                          << std::setw(4) << std::setfill('0') << m_last_written
                          << std::dec << "\n";
            } else {
                std::cout << ">>> MISMATCH: read=0x"
                          << std::hex << std::setw(4) << std::setfill('0') << read_val
                          << " written=0x"
                          << std::setw(4) << std::setfill('0') << m_last_written
                          << std::dec << "\n";
            }

            m_next_is_read = false;  // next time: WRITE
        }
        (void)delay;
    }
};
