// =============================================================================
// ex4_fsm_smbus/fsm_bridge.h
// FSM Bridge - monitors the FSM open_event and sends TLM to SmBusWrapperDevice
//
// When the FSM fires open_event:
//   1. Capture key_data from the FSM (the 16-bit accumulated button sequence)
//   2. Build a TLM WRITE transaction to WRAPPER_BASE + REG_CMD_OFFSET
//      - data[0] = operation (1=write, but wrapper toggles internally)
//      - data[1] = SMBUS_SLAVE_ADDR
//      Also pre-write key_data to REG_DATA_OFFSET so the wrapper can use it.
//   3. Assert reset to the FSM so it can accept a new sequence.
//
// The bridge runs as an SC_THREAD so it can use wait() and b_transport().
// =============================================================================
#pragma once
#define SC_INCLUDE_DYNAMIC_PROCESSES
#include <systemc>
#include <tlm>
#include <tlm_utils/simple_initiator_socket.h>
#include <iomanip>
#include <iostream>
#include "fsm.h"

// Forward declaration
struct SmBusWrapperDevice;

// Addresses
static const uint64_t BRIDGE_WRAPPER_BASE    = 0x7F00000ULL;
static const uint64_t BRIDGE_REG_CMD_OFFSET  = 0x00;
static const uint64_t BRIDGE_REG_DATA_OFFSET = 0x10;
static const uint8_t  BRIDGE_SLAVE_ADDR      = 0x48;

SC_MODULE(FsmBridge)
{
    // TLM initiator socket - sends transactions to SmBusWrapperDevice
    tlm_utils::simple_initiator_socket<FsmBridge> initiator_socket;

    // Reference to the FSM (to read key_data and open_event)
    fsm* m_fsm;

    // Output: reset signal driven to the FSM after open is processed
    sc_out<bool> fsm_reset_out;

    SC_HAS_PROCESS(FsmBridge);

    FsmBridge(sc_core::sc_module_name nm, fsm* fsm_inst)
        : sc_module(nm),
          initiator_socket("initiator_socket"),
          m_fsm(fsm_inst)
    {
        SC_THREAD(monitor_thread);
    }

    // =========================================================================
    // monitor_thread: waits for FSM open_event, then sends TLM transactions
    // =========================================================================
    void monitor_thread()
    {
        fsm_reset_out.write(false);

        while (true) {
            // Wait for the FSM to signal "open"
            wait(m_fsm->open_event);

            uint16_t kd = m_fsm->key_data;

            std::cout << "[" << sc_core::sc_time_stamp() << "] "
                      << "FsmBridge: open detected, key_data=0x"
                      << std::hex << std::setw(4) << std::setfill('0') << kd
                      << std::dec << "\n";

            // Step 1: Write key_data to REG_DATA so wrapper can use it
            {
                uint8_t buf[2] = { (uint8_t)(kd & 0xFF), (uint8_t)((kd >> 8) & 0xFF) };
                tlm::tlm_generic_payload trans;
                sc_core::sc_time delay = sc_core::SC_ZERO_TIME;
                trans.set_command(tlm::TLM_WRITE_COMMAND);
                trans.set_address(BRIDGE_WRAPPER_BASE + BRIDGE_REG_DATA_OFFSET);
                trans.set_data_ptr(buf);
                trans.set_data_length(2);
                trans.set_response_status(tlm::TLM_INCOMPLETE_RESPONSE);
                initiator_socket->b_transport(trans, delay);
            }

            // Step 2: Write to REG_CMD to trigger the SMBus transaction
            // data[0]=operation(1=write, wrapper toggles), data[1]=slave_addr
            {
                uint8_t buf[2] = { 0x01 /*write op*/, BRIDGE_SLAVE_ADDR };
                tlm::tlm_generic_payload trans;
                sc_core::sc_time delay = sc_core::SC_ZERO_TIME;
                trans.set_command(tlm::TLM_WRITE_COMMAND);
                trans.set_address(BRIDGE_WRAPPER_BASE + BRIDGE_REG_CMD_OFFSET);
                trans.set_data_ptr(buf);
                trans.set_data_length(2);
                trans.set_response_status(tlm::TLM_INCOMPLETE_RESPONSE);
                initiator_socket->b_transport(trans, delay);
            }

            // Step 3: Reset the FSM so it can accept a new sequence
            wait(sc_core::sc_time(20, sc_core::SC_NS));
            fsm_reset_out.write(true);
            wait(sc_core::sc_time(20, sc_core::SC_NS));
            fsm_reset_out.write(false);
        }
    }
};
