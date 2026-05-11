# SystemC TLM-2.0 Practical Guide
## Functional Simulation from First Principles

> **Goal:** Build a working mental model of TLM-2.0 by writing real C++ code.
> Each section maps to a numbered example under `examples/`.

---

## Table of Contents

1. [SystemC Refresher - Modules, Ports, Processes](#1-systemc-refresher---modules-ports-processes)
2. [What is TLM-2.0 and Why It Exists](#2-what-is-tlm-20-and-why-it-exists)
3. [The Generic Payload](#3-the-generic-payload)
4. [Sockets - The Glue Between Initiators and Targets](#4-sockets---the-glue-between-initiators-and-targets)
5. [Loosely-Timed (LT) - Blocking Transport](#5-loosely-timed-lt---blocking-transport)
6. [Temporal Decoupling](#6-temporal-decoupling)
7. [Direct Memory Interface (DMI)](#7-direct-memory-interface-dmi)
8. [Debug Transport](#8-debug-transport)
9. [Approximately-Timed (AT) - Non-Blocking Transport](#9-approximately-timed-at---non-blocking-transport)
10. [Payload Event Queues (PEQ)](#10-payload-event-queues-peq)
11. [AT - Full 4-Phase Handshake](#11-at---full-4-phase-handshake)
12. [Interconnect - Router / Bus Bridge](#12-interconnect---router--bus-bridge)
13. [LT <-> AT Adapters and Convenience Sockets](#13-lt---at-adapters-and-convenience-sockets)
14. [Complete System: CPU + Bus + Memory + Peripheral (LT)](#14-complete-system-cpu--bus--memory--peripheral-lt)
15. [Complete System: CPU + Bus + Memory + Peripheral (AT)](#15-complete-system-cpu--bus--memory--peripheral-at)

---

## 1. SystemC Refresher - Modules, Ports, Processes

Before touching TLM, you need to be comfortable with the SystemC simulation kernel.

### Modules

A `sc_module` is the basic building block - analogous to a Verilog `module` or a VHDL `entity`.
Modules are instantiated in a hierarchy; the top-level is created inside `sc_main`.

```cpp
SC_MODULE(MyBlock) {
    // ports, channels, sub-modules declared here
    SC_CTOR(MyBlock) {
        // connectivity and process registration
        SC_THREAD(my_thread);
    }
    void my_thread() { /* runs as a coroutine */ }
};
```

### Processes

| Type        | Trigger                          | Can call wait() |
|-------------|----------------------------------|-----------------|
| SC_THREAD   | Spawned once, runs until end     | Yes             |
| SC_METHOD   | Re-triggered by sensitivity list | No              |
| SC_CTHREAD  | Clocked thread (RTL)             | Yes             |

For TLM functional simulation you will almost exclusively use **`SC_THREAD`**.

### Time and Events

```cpp
wait(10, SC_NS);          // suspend for 10 ns
sc_event e;
e.notify(5, SC_NS);       // schedule notification
wait(e);                  // suspend until event fires
```

`sc_time_stamp()` returns the current simulation time.

### Key Rule

> The SystemC kernel is **cooperative**, not preemptive. A process runs until it calls `wait()`.
> No `wait()` => infinite loop => simulation hangs.

**-> Example 01:** `examples/01_sc_basics` - module, SC_THREAD, sc_event, time printing.

---

## 2. What is TLM-2.0 and Why It Exists

### The Problem with RTL Simulation

RTL simulation evaluates every flip-flop every clock cycle. For a 1 GHz SoC running an OS boot
(billions of cycles), RTL simulation is impractical - it would take weeks.

### TLM Abstraction Levels

```
RTL                       <- cycle-accurate, every signal toggled
  ^
Approximately-Timed (AT)  <- bus transactions with multiple timing points
  ^
Loosely-Timed (LT)        <- transactions with start/end time only
  ^
Untimed (UT)              <- no time, pure functional
```

TLM-2.0 standardizes the **LT and AT** levels with a common API so models from different vendors
can be connected.

### What TLM-2.0 Provides

- **Generic Payload** - a standard transaction object (address, data, command, response)
- **Sockets** - typed ports that carry transactions
- **Transport interfaces** - `b_transport` (blocking/LT) and `nb_transport` (non-blocking/AT)
- **DMI** - bypass mechanism for bulk memory access
- **Base Protocol** - rules governing the 4-phase AT handshake

### Simulation Speed vs. Accuracy

| Style | Typical speedup vs RTL | Use case                                      |
|-------|------------------------|-----------------------------------------------|
| LT    | 100x-1000x             | SW development, OS boot, algorithm validation |
| AT    | 10x-100x               | Bus bandwidth analysis, latency modeling      |
| RTL   | 1x                     | Timing closure, gate-level verification       |

**-> Example 02:** `examples/02_tlm_concepts` - illustrates the abstraction with a diagram printed
to stdout.

---

## 3. The Generic Payload

The `tlm_generic_payload` (GP) is the standard transaction object. Think of it as a bus transaction
descriptor.

### Key Fields

```cpp
tlm::tlm_generic_payload trans;

trans.set_command(tlm::TLM_WRITE_COMMAND);   // or TLM_READ_COMMAND
trans.set_address(0x1000);
trans.set_data_ptr(buf);                      // pointer to data buffer
trans.set_data_length(4);                     // bytes
trans.set_streaming_width(4);                 // = data_length for non-streaming
trans.set_byte_enable_ptr(nullptr);           // nullptr = all bytes enabled
trans.set_dmi_allowed(false);
trans.set_response_status(tlm::TLM_INCOMPLETE_RESPONSE);
```

### Response Status

| Value                        | Meaning                            |
|------------------------------|------------------------------------|
| TLM_OK_RESPONSE              | Transaction completed successfully |
| TLM_INCOMPLETE_RESPONSE      | Not yet processed (initial state)  |
| TLM_GENERIC_ERROR_RESPONSE   | Target reported an error           |
| TLM_ADDRESS_ERROR_RESPONSE   | Address not mapped                 |
| TLM_COMMAND_ERROR_RESPONSE   | Command not supported              |

### Memory Management

The GP uses a **reference-counting** mechanism. For LT, the initiator typically allocates the GP
on the stack - it is valid for the duration of the blocking call. For AT, the GP must remain valid
across multiple `nb_transport` calls; use `acquire()` / `release()`.

```cpp
// LT - stack allocation is fine
tlm::tlm_generic_payload trans;
sc_time delay = SC_ZERO_TIME;
socket->b_transport(trans, delay);

// AT - heap allocation with reference counting
tlm::tlm_generic_payload* p = new tlm::tlm_generic_payload;
p->acquire();
// ... pass through nb_transport calls ...
p->release();  // deletes when ref count reaches 0
```

### Extensions

The GP supports user-defined extensions via `tlm_extension<T>`:

```cpp
struct MyExt : tlm::tlm_extension<MyExt> {
    int my_field;
    tlm_extension_base* clone() const override { return new MyExt(*this); }
    void copy_from(tlm_extension_base const& ext) override {
        my_field = static_cast<MyExt const&>(ext).my_field;
    }
};
trans.set_extension(new MyExt());
```

**-> Example 03:** `examples/03_generic_payload` - create, fill, inspect, and print a GP;
demonstrate extensions.

---

## 4. Sockets - The Glue Between Initiators and Targets

Sockets replace raw `sc_port`/`sc_export` pairs. They bundle the transport interface, DMI
interface, and debug interface into a single connection point.

### Socket Types

```cpp
#include "tlm_utils/simple_initiator_socket.h"
#include "tlm_utils/simple_target_socket.h"

tlm_utils::simple_initiator_socket<MyInitiator> isock;  // in initiator
tlm_utils::simple_target_socket<MyTarget>       tsock;  // in target
```

The template parameter is the **owner module** - used for callback registration.

### Connecting Sockets

```cpp
// In sc_main or a parent module:
initiator.isock.bind(target.tsock);
```

### Callback Registration (simple sockets)

`simple_initiator_socket` and `simple_target_socket` from `tlm_utils` let you register member
functions as callbacks instead of implementing full interface classes:

```cpp
// In target constructor:
tsock.register_b_transport(this, &MyTarget::b_transport);
tsock.register_get_direct_mem_ptr(this, &MyTarget::get_direct_mem_ptr);
tsock.register_transport_dbg(this, &MyTarget::transport_dbg);

// In initiator constructor (for backward path):
isock.register_invalidate_direct_mem_ptr(this, &MyInitiator::invalidate_dmi);
```

### Socket Hierarchy

```
tlm_initiator_socket  (base, requires manual interface implementation)
  +-- simple_initiator_socket  (tlm_utils, callback-based - use this)

tlm_target_socket     (base)
  +-- simple_target_socket     (tlm_utils, callback-based - use this)
```

**-> Example 04:** `examples/04_sockets` - minimal initiator + target connected via sockets,
single write transaction.

---

## 5. Loosely-Timed (LT) - Blocking Transport

LT is the **recommended starting point**. It is simple, fast, and sufficient for most
SW-development virtual platforms.

### The b_transport Interface

```cpp
// Initiator calls:
sc_time delay = SC_ZERO_TIME;
socket->b_transport(trans, delay);
// After return: trans.get_response_status() == TLM_OK_RESPONSE
// delay holds the annotated latency

// Target implements:
void b_transport(tlm::tlm_generic_payload& trans, sc_time& delay) {
    // decode address, perform operation
    // annotate delay (do NOT call wait() here in simple LT)
    delay += sc_time(10, SC_NS);
    trans.set_response_status(tlm::TLM_OK_RESPONSE);
}
```

### The Timing Contract

- The initiator passes a `delay` value - the **time annotation**.
- The target **adds** to it (never subtracts).
- The initiator is responsible for calling `wait(delay)` after `b_transport` returns if it wants
  simulation time to advance.
- The target must **not** call `wait()` inside `b_transport` in pure LT - doing so would break
  temporal decoupling.

### Read vs. Write

```cpp
// Write
uint32_t data = 0xDEADBEEF;
trans.set_command(tlm::TLM_WRITE_COMMAND);
trans.set_data_ptr(reinterpret_cast<unsigned char*>(&data));

// Read
uint32_t result;
trans.set_command(tlm::TLM_READ_COMMAND);
trans.set_data_ptr(reinterpret_cast<unsigned char*>(&result));
socket->b_transport(trans, delay);
// result now contains the read data
```

### Error Handling

Always check the response after `b_transport`:

```cpp
if (trans.is_response_error()) {
    SC_REPORT_ERROR("TLM", trans.get_response_string().c_str());
}
```

**-> Example 05:** `examples/05_lt_basic` - initiator writes then reads back from a simple memory
target; prints values and timestamps.

---

## 6. Temporal Decoupling

Temporal decoupling is the key technique that makes LT fast. Instead of synchronizing with the
kernel at every transaction, an initiator runs **ahead of simulation time** by up to a **quantum**.

### The Quantum Keeper

```cpp
#include "tlm_utils/tlm_quantumkeeper.h"

tlm_utils::tlm_quantumkeeper qk;
qk.set_global_quantum(sc_time(1, SC_US));  // set once, globally
qk.reset();  // call at start of each thread

// In the initiator thread:
socket->b_transport(trans, qk.get_local_time());
qk.inc(sc_time(10, SC_NS));   // account for transaction latency

if (qk.need_sync()) {
    qk.sync();   // calls wait(), advances simulation time
}
```

### How It Works

```
Simulation time:  0 --------------------------------- 1us ------
Local time:       0--10ns--20ns--30ns--...--1us(sync)--10ns--...
                  ^
                  transactions run without kernel involvement
```

- `qk.get_local_time()` returns the local offset from current simulation time.
- `qk.inc()` advances the local offset.
- `qk.need_sync()` returns true when local time >= quantum.
- `qk.sync()` calls `wait(local_time)` and resets the offset.

### Rules

1. The global quantum must be set **before** `sc_start()`.
2. All initiators sharing a bus should use the **same global quantum**.
3. Targets must **not** call `wait()` in `b_transport` - they only annotate the delay.
4. The initiator must eventually sync - never let local time grow unbounded.

### When Not to Use Temporal Decoupling

- When you need cycle-accurate interrupt latency.
- When modeling a target that has internal state that changes with time (use AT instead).

**-> Example 06:** `examples/06_temporal_decoupling` - initiator with quantum keeper running 100
transactions; compare simulation time with/without decoupling.

---

## 7. Direct Memory Interface (DMI)

DMI allows an initiator to obtain a **direct pointer** to target memory, bypassing the transport
layer entirely for subsequent accesses. This is the single biggest performance optimization in LT.

### Flow

```
1. Initiator calls b_transport -> target sets dmi_allowed = true
2. Initiator calls get_direct_mem_ptr -> gets dmi_data (ptr + range + latency)
3. Initiator uses memcpy/direct pointer for all accesses in that range
4. Target calls invalidate_direct_mem_ptr when the region changes
```

### Target Side

```cpp
// In b_transport, hint that DMI is available:
trans.set_dmi_allowed(true);

// Implement get_direct_mem_ptr:
bool get_direct_mem_ptr(tlm::tlm_generic_payload& trans,
                        tlm::tlm_dmi& dmi_data) {
    dmi_data.set_dmi_ptr(mem);
    dmi_data.set_start_address(0);
    dmi_data.set_end_address(MEM_SIZE - 1);
    dmi_data.set_read_latency(sc_time(5, SC_NS));
    dmi_data.set_write_latency(sc_time(5, SC_NS));
    dmi_data.allow_read_write();
    return true;
}
```

### Initiator Side

```cpp
tlm::tlm_dmi dmi_data;
if (trans.is_dmi_allowed()) {
    if (socket->get_direct_mem_ptr(trans, dmi_data)) {
        // Cache the pointer
        dmi_ptr   = dmi_data.get_dmi_ptr();
        dmi_start = dmi_data.get_start_address();
        dmi_end   = dmi_data.get_end_address();
    }
}

// Later, use directly:
if (addr >= dmi_start && addr <= dmi_end) {
    memcpy(dmi_ptr + (addr - dmi_start), &data, 4);
    wait(dmi_data.get_write_latency());
} else {
    socket->b_transport(trans, delay);
}
```

### Invalidation

```cpp
// Target invalidates (e.g., memory-mapped register changed):
socket->invalidate_direct_mem_ptr(0, MEM_SIZE - 1);

// Initiator callback:
void invalidate_dmi(sc_dt::uint64 start, sc_dt::uint64 end) {
    if (dmi_end >= start && dmi_start <= end)
        dmi_ptr = nullptr;  // force re-request
}
```

**-> Example 07:** `examples/07_dmi` - memory target with DMI; initiator measures
transactions/second with and without DMI.

---

## 8. Debug Transport

The debug transport interface provides a **zero-time, non-intrusive** way to read/write memory -
useful for debuggers, monitors, and test infrastructure.

```cpp
// Initiator:
unsigned int n = socket->transport_dbg(trans);
// n = number of bytes actually transferred

// Target:
unsigned int transport_dbg(tlm::tlm_generic_payload& trans) {
    // No timing, no side effects on simulation state
    uint64_t addr = trans.get_address();
    unsigned char* ptr = trans.get_data_ptr();
    unsigned int len = trans.get_data_length();
    if (trans.get_command() == tlm::TLM_READ_COMMAND)
        memcpy(ptr, mem + addr, len);
    else
        memcpy(mem + addr, ptr, len);
    return len;
}
```

### Key Properties

- Does **not** advance simulation time.
- Does **not** trigger side effects (no interrupt generation, no FIFO pop).
- Can be called from `sc_main` before `sc_start()` to pre-load memory.
- Returns the number of bytes transferred (0 = not supported).

**-> Example 08:** `examples/08_debug_transport` - use transport_dbg to pre-load a memory before
simulation starts, then verify with b_transport reads.

---

## 9. Approximately-Timed (AT) - Non-Blocking Transport

AT models the **pipeline stages** of a bus transaction. Instead of one blocking call, the
transaction progresses through phases, each scheduled at a specific simulation time.

### The Four Phases

```
Initiator                            Target
    |                                   |
    |---- nb_transport_fw(BEGIN_REQ) -->|  "I am starting a request"
    |                                   |
    |<--- nb_transport_bw(END_REQ) -----|  "I have accepted the request"
    |                                   |
    |<--- nb_transport_bw(BEGIN_RESP) --|  "Here is the response"
    |                                   |
    |---- nb_transport_fw(END_RESP) --->|  "I have consumed the response"
    |                                   |
```

### Return Values

`nb_transport` returns a `tlm_sync_enum`:

| Value        | Meaning                                          |
|--------------|--------------------------------------------------|
| TLM_ACCEPTED | Phase change noted, no immediate callback        |
| TLM_UPDATED  | Phase has been updated in the return value       |
| TLM_COMPLETED| Transaction is complete, no further callbacks    |

### Minimal AT Target (single-phase shortcut)

A target can complete the transaction immediately by returning `TLM_UPDATED` with `END_RESP` and
a delay:

```cpp
tlm::tlm_sync_enum nb_transport_fw(tlm::tlm_generic_payload& trans,
                                   tlm::tlm_phase& phase,
                                   sc_time& delay) {
    if (phase == tlm::BEGIN_REQ) {
        // Process immediately
        // ... do the work ...
        trans.set_response_status(tlm::TLM_OK_RESPONSE);
        phase = tlm::END_RESP;
        delay = sc_time(10, SC_NS);
        return tlm::TLM_UPDATED;  // shortcut: skip intermediate phases
    }
    return tlm::TLM_ACCEPTED;
}
```

### Initiator AT Thread Pattern

```cpp
void thread() {
    tlm::tlm_generic_payload* trans = new tlm::tlm_generic_payload;
    trans->acquire();
    // fill trans...

    tlm::tlm_phase phase = tlm::BEGIN_REQ;
    sc_time delay = SC_ZERO_TIME;

    tlm::tlm_sync_enum status = socket->nb_transport_fw(*trans, phase, delay);

    if (status == tlm::TLM_UPDATED && phase == tlm::END_RESP) {
        wait(delay);  // transaction done in one shot
    } else {
        wait(end_response_event);  // wait for backward path callback
    }
    trans->release();
}
```

**-> Example 09:** `examples/09_at_basic` - AT initiator + target with the single-phase shortcut
(TLM_UPDATED/END_RESP).

---

## 10. Payload Event Queues (PEQ)

A **Payload Event Queue** (`tlm_utils::peq_with_cb_and_phase`) is the standard mechanism for
scheduling AT transactions at future simulation times without blocking.

### Why PEQs?

In AT, `nb_transport` must return **immediately** (no `wait()` allowed). But the target needs to
process the transaction after some latency. The PEQ bridges this gap:

```
nb_transport_fw called -> put trans in PEQ with delay
                          | (kernel advances time)
                          v
PEQ fires callback     -> process trans, call nb_transport_bw
```

### Usage

```cpp
#include "tlm_utils/peq_with_cb_and_phase.h"

// In module declaration:
tlm_utils::peq_with_cb_and_phase<MyTarget> peq;

// In constructor:
MyTarget(sc_module_name n) : peq(this, &MyTarget::peq_cb) { ... }

// In nb_transport_fw:
tlm::tlm_sync_enum nb_transport_fw(tlm::tlm_generic_payload& trans,
                                   tlm::tlm_phase& phase, sc_time& delay) {
    trans.acquire();
    peq.notify(trans, phase, delay);  // schedule for later
    return tlm::TLM_ACCEPTED;
}

// PEQ callback - called by kernel at the right simulation time:
void peq_cb(tlm::tlm_generic_payload& trans, const tlm::tlm_phase& phase) {
    if (phase == tlm::BEGIN_REQ) {
        // process transaction
        tlm::tlm_phase bw_phase = tlm::BEGIN_RESP;
        sc_time delay = sc_time(5, SC_NS);
        tlm::tlm_sync_enum status = socket->nb_transport_bw(trans, bw_phase, delay);
        if (status == tlm::TLM_COMPLETED) trans.release();
    }
}
```

**-> Example 10:** `examples/10_peq` - target uses PEQ to model a 2-cycle pipeline; multiple
in-flight transactions.

---

## 11. AT - Full 4-Phase Handshake

The full 4-phase protocol models **pipelined buses** where the request and response channels are
independent. This is the most accurate TLM-2.0 model.

### Protocol Rules (Base Protocol)

1. BEGIN_REQ  -> sent by initiator, only one outstanding at a time.
2. END_REQ    -> sent by target (or returned immediately), signals request accepted.
3. BEGIN_RESP -> sent by target when data is ready.
4. END_RESP   -> sent by initiator to release the response slot.

### Initiator State Machine

```
IDLE
  | send BEGIN_REQ
  v
WAIT_END_REQ
  | receive END_REQ (bw callback)
  v
WAIT_BEGIN_RESP
  | receive BEGIN_RESP (bw callback)
  v
SEND_END_RESP
  | send END_RESP (fw call)
  v
IDLE
```

### Pipelining

A pipelined initiator can send a new `BEGIN_REQ` as soon as it receives `END_REQ` for the
previous one - it does not need to wait for `BEGIN_RESP`. This models a split-transaction bus.

```cpp
// After receiving END_REQ:
end_req_event.notify();    // unblock the initiator thread to send next request

// After receiving BEGIN_RESP:
begin_resp_event.notify(); // unblock response handler
```

### Exclusion Rule

The initiator must not have more than one transaction in the BEGIN_REQ -> END_REQ window at a
time (unless the target explicitly supports it). Use a mutex or event to enforce this.

**-> Example 11:** `examples/11_at_4phase` - full 4-phase AT with pipelined initiator sending 4
transactions; target uses PEQ; trace all phase transitions.

---

## 12. Interconnect - Router / Bus Bridge

Real systems have multiple initiators and targets connected through an interconnect. In TLM-2.0,
a router is a module with **multiple target sockets** (one per initiator) and **multiple initiator
sockets** (one per target).

### Address Map

```cpp
struct AddrRange { uint64_t base, size; int target_idx; };

AddrRange map[] = {
    { 0x0000, 0x1000, 0 },  // Memory
    { 0x1000, 0x0100, 1 },  // UART
    { 0x2000, 0x0100, 2 },  // Timer
};
```

### Router b_transport

```cpp
void b_transport(int id, tlm::tlm_generic_payload& trans, sc_time& delay) {
    uint64_t addr = trans.get_address();
    for (auto& r : map) {
        if (addr >= r.base && addr < r.base + r.size) {
            trans.set_address(addr - r.base);  // offset address
            isock[r.target_idx]->b_transport(trans, delay);
            trans.set_address(addr);           // restore
            return;
        }
    }
    trans.set_response_status(tlm::TLM_ADDRESS_ERROR_RESPONSE);
}
```

### Multi-Socket Declaration

```cpp
// Array of sockets using tagged simple sockets:
tlm_utils::simple_target_socket_tagged<Router>    tsock[N_INIT];
tlm_utils::simple_initiator_socket_tagged<Router> isock[N_TARG];

// Register with tag (id) to know which socket was called:
tsock[i].register_b_transport(this, &Router::b_transport, i);
```

**-> Example 12:** `examples/12_router` - 2 initiators, 1 router, 3 targets (memory, UART stub,
timer stub); each initiator accesses different targets.

---

## 13. LT <-> AT Adapters and Convenience Sockets

When connecting an LT initiator to an AT target (or vice versa), you need an **adapter**.
TLM-2.0 provides these in `tlm_utils`.

### simple_initiator_socket and simple_target_socket

These already handle the conversion internally when you use them with the `b_transport` callback -
they implement both `b_transport` and `nb_transport`, converting between them automatically.

### Explicit Adapters

```cpp
#include "tlm_utils/simple_initiator_socket.h"

// An LT initiator socket can call b_transport on an AT target socket
// because simple_target_socket implements b_transport by internally
// calling nb_transport with the 4-phase protocol.
```

### tlm_quantumkeeper + AT

When an LT initiator (with quantum keeper) is connected to an AT target via an adapter, the
adapter converts the blocking call into the 4-phase protocol and blocks until END_RESP. The
quantum keeper's local time is used as the initial delay annotation.

### Passthrough Sockets

For interconnects that need to forward transactions without modification:

```cpp
#include "tlm_utils/passthrough_target_socket.h"
// Forwards all calls to a registered callback without buffering
```

**-> Example 13:** `examples/13_lt_at_adapter` - LT initiator connected to AT target through the
automatic adapter in simple sockets; verify correct timing.

---

## 14. Complete System: CPU + Bus + Memory + Peripheral (LT)

Putting it all together in LT: a CPU model, a bus router, a RAM, and a simple UART peripheral.

### System Architecture

```
+---------+     +---------+     +----------+
|  CPU    |---->|  Bus    |---->|  RAM     |  0x0000_0000 - 0x0000_FFFF
|(initiator)    | Router  |---->|  UART    |  0x4000_0000
+---------+     +---------+     +----------+
```

### CPU Model

The CPU model is an `SC_THREAD` that:
1. Writes a string to the UART TX register.
2. Reads it back from a loopback buffer.
3. Writes a pattern to RAM.
4. Reads it back and verifies.
5. Uses DMI for bulk RAM access.
6. Reports timing.

### UART Peripheral

A minimal UART with:
- TX_DATA register (write -> enqueue character)
- RX_DATA register (read  -> dequeue character, loopback)
- STATUS  register (bit 0 = RX not empty)

### What This Example Demonstrates

- Full LT system integration
- Address decoding in the router
- DMI for RAM, transport for UART
- Temporal decoupling with quantum keeper
- Peripheral with internal state

**-> Example 14:** `examples/14_lt_system` - complete LT system simulation.

---

## 15. Complete System: CPU + Bus + Memory + Peripheral (AT)

The same system as Example 14, rebuilt in AT to model bus pipeline behavior.

### What Changes vs. LT

| Aspect         | LT (Ex. 14)      | AT (Ex. 15)           |
|----------------|------------------|-----------------------|
| Transport      | b_transport      | nb_transport          |
| Timing         | Annotated delay  | Scheduled via PEQ     |
| Pipelining     | No               | Yes (split transaction)|
| Quantum keeper | Yes              | No                    |
| Complexity     | Low              | Medium                |

### Bus Pipeline Model

The AT router models a simple pipelined bus:
- Address phase : 1 cycle  (BEGIN_REQ  -> END_REQ)
- Data phase    : 2 cycles (END_REQ    -> BEGIN_RESP)
- Acknowledge   : 1 cycle  (BEGIN_RESP -> END_RESP)

### Performance Comparison

At the end of simulation, both examples print:
- Total simulation time
- Number of transactions
- Effective bandwidth

This lets you compare the timing accuracy of LT vs. AT for the same workload.

**-> Example 15:** `examples/15_at_system` - complete AT system simulation with pipeline timing.

---

## Build System

### Prerequisites

```bash
# SystemC must be installed. Set:
export SYSTEMC_HOME=/path/to/systemc
export LD_LIBRARY_PATH=$SYSTEMC_HOME/lib-linux64:$LD_LIBRARY_PATH
```

### Directory Structure

```
tutorial/
+-- README.md                  <- this file
+-- Makefile                   <- top-level, builds all examples
+-- examples/
    +-- 01_sc_basics/
    |   +-- main.cpp
    |   +-- Makefile
    +-- 02_tlm_concepts/
    |   +-- main.cpp
    |   +-- Makefile
    ... (one folder per example)
```

### Top-Level Makefile Usage

```bash
make all          # build all examples
make run          # build and run all examples
make clean        # remove all build artifacts
make ex=05        # build only example 05
make run ex=05    # build and run only example 05
```

### Per-Example Makefile Usage

```bash
cd examples/05_lt_basic
make              # build
make run          # build and run
make clean        # clean
```

---

## Quick Reference

### LT Checklist

- [ ] Use simple_initiator_socket / simple_target_socket
- [ ] Register b_transport callback on target
- [ ] Target only annotates delay, never calls wait()
- [ ] Initiator calls wait(delay) after b_transport (or uses quantum keeper)
- [ ] Check trans.is_response_error() after every transaction
- [ ] Use DMI for bulk memory access
- [ ] Set global quantum before sc_start()

### AT Checklist

- [ ] nb_transport_fw and nb_transport_bw must return immediately (no wait())
- [ ] Use PEQ to schedule future phase transitions
- [ ] Call trans.acquire() when passing ownership, trans.release() when done
- [ ] Respect the exclusion rule: one BEGIN_REQ at a time
- [ ] Handle all return values: TLM_ACCEPTED, TLM_UPDATED, TLM_COMPLETED
- [ ] Always send END_RESP to complete the transaction

### Common Pitfalls

| Pitfall                            | Symptom                          | Fix                                      |
|------------------------------------|----------------------------------|------------------------------------------|
| wait() in target b_transport       | Breaks temporal decoupling       | Annotate delay only                      |
| Forgetting acquire()/release() AT  | Memory leak or use-after-free    | Always pair them                         |
| Not checking response status       | Silent data corruption           | Always check is_response_error()         |
| Global quantum not set             | No speedup from temporal decoupl.| Call set_global_quantum() before sc_start|
| Stack-allocated GP in AT           | Crash when callback fires        | Use heap + acquire()/release()           |
| Missing END_RESP                   | Simulation hangs                 | Always complete the 4-phase handshake    |

---

*References:*
- *TLM-2.0 Language Reference Manual* - /proj/mkit/m1dp3/m1dpcopilot/docs/SYSTEMC/TLM_2_0_LRM.pdf
- *IEEE 1666-2023 SystemC Standard*  - /proj/mkit/m1dp3/m1dpcopilot/docs/SYSTEMC/SystemC_LRM_version300_1666-2023.pdf
