#pragma once

// Bootstrap C layout for the extracted IOP-style emitter. This is not yet
// the PS1 runtime ABI; load-delay state and PS1 memory semantics are missing.
//
// A translated module covers a word-aligned guest byte range at a fixed base.
// Runtime activation and identity checks are not implemented in this repository.

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct s_r3000a_aot_context
{
    uint32_t* m_gpr;        // 32 guest GPRs (r0 must stay zero)
    uint32_t* m_hi;
    uint32_t* m_lo;
    uint8_t* m_ram;         // 2 MiB R3000A RAM
    void* m_cpu;            // opaque c_cpu for slow-path accesses
    // Non-RAM or faulting accesses. Zero requests interpreter fallback;
    // the runtime deliberately returns zero to preserve exact device timing.
    // Retain the callback layout for existing exact-budget libraries.
    int (*m_read)(void* cpu, uint32_t address, uint32_t width,
                  uint32_t* value);
    int (*m_write)(void* cpu, uint32_t address, uint32_t width,
                   uint32_t value);
    uint32_t m_budget;      // instruction budget for this call
    // Outputs: instructions retired and the architectural resume state.
    uint32_t m_executed;
    uint32_t m_pc;
    uint32_t m_next_pc;
    uint32_t m_in_delay;
    uint32_t m_branch_pc;
} s_r3000a_aot_context;

// Return values of a module entry.
enum
{
    // Leave translated code; resume (pc, next_pc) in the dispatcher.
    R3000A_AOT_EXIT = 0,
    // Interpret exactly the instruction at pc (syscall, COP0, overflow,
    // memory fault, unsupported encoding), then return to the dispatcher.
    R3000A_AOT_INTERPRET = 1
};

typedef uint32_t (*t_r3000a_aot_entry)(s_r3000a_aot_context* context, uint32_t pc);

typedef struct s_r3000a_aot_module
{
    const char* m_name;
    uint32_t m_base;        // first translated byte (module .text start)
    uint32_t m_size;        // translated bytes
    uint64_t m_hash;        // FNV-1a 64 of the translated bytes
    t_r3000a_aot_entry m_entry;
} s_r3000a_aot_module;

// Exported by a translated library.
typedef uint32_t (*t_r3000a_aot_module_count)(void);
typedef const s_r3000a_aot_module* (*t_r3000a_aot_modules)(void);

#ifdef __cplusplus
}
#endif
