#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Mirrors the existing s_iop_aot_context ABI, so standalone CI does
 * not require a checkout of the R5900 runtime submodule. */
struct s_context
{
    uint32_t *gpr, *hi, *lo;
    uint8_t *ram;
    void *cpu;
    int (*read)(void *, uint32_t, uint32_t, uint32_t *);
    int (*write)(void *, uint32_t, uint32_t, uint32_t);
    uint32_t budget, executed, pc, next_pc, in_delay, branch_pc;
};
_Static_assert(offsetof(struct s_context, gpr) == 0, "gpr ABI");
_Static_assert(offsetof(struct s_context, hi) == 8, "hi ABI");
_Static_assert(offsetof(struct s_context, lo) == 16, "lo ABI");
_Static_assert(offsetof(struct s_context, ram) == 24, "RAM ABI");
_Static_assert(offsetof(struct s_context, cpu) == 32, "CPU ABI");
_Static_assert(offsetof(struct s_context, read) == 40, "read ABI");
_Static_assert(offsetof(struct s_context, write) == 48, "write ABI");
_Static_assert(offsetof(struct s_context, budget) == 56, "budget ABI");
_Static_assert(offsetof(struct s_context, executed) == 60, "executed ABI");
_Static_assert(offsetof(struct s_context, pc) == 64, "PC ABI");
_Static_assert(offsetof(struct s_context, next_pc) == 68, "next PC ABI");
_Static_assert(offsetof(struct s_context, in_delay) == 72, "delay ABI");
_Static_assert(offsetof(struct s_context, branch_pc) == 76, "branch ABI");
_Static_assert(sizeof(struct s_context) == 80, "context size");

uint32_t guest_entry(void *, uint32_t);

struct s_callbacks
{
    uint32_t accept, reads, writes, last_address, last_width, last_value;
    uint32_t trace[64], trace_size;
};

static void trace(struct s_callbacks *s, uint32_t kind, uint32_t address,
                  uint32_t width, uint32_t value)
{
    if (s->trace_size > 60u)
    {
        abort();
    }
    s->trace[s->trace_size++] = kind;
    s->trace[s->trace_size++] = address;
    s->trace[s->trace_size++] = width;
    s->trace[s->trace_size++] = value;
}

static int read_memory(void *cpu, uint32_t address, uint32_t width, uint32_t *value)
{
    struct s_callbacks *s = cpu;
    ++s->reads;
    s->last_address = address;
    s->last_width = width;
    trace(s, 1u, address, width, 0u);
    if (s->accept == 0u)
    {
        return 0;
    }
    *value = UINT32_C(0xa1b2c3d4) & (UINT32_MAX >> (32u - width * 8u));
    return 1;
}

static int write_memory(void *cpu, uint32_t address, uint32_t width, uint32_t value)
{
    struct s_callbacks *s = cpu;
    ++s->writes;
    s->last_address = address;
    s->last_width = width;
    s->last_value = value;
    trace(s, 2u, address, width, value);
    return (int)s->accept;
}

static void emit_word(uint32_t value)
{
    /* Canonical transcript: no host pointers, padding, or text formatting. */
    unsigned char bytes[4] = {
        (unsigned char)value, (unsigned char)(value >> 8),
        (unsigned char)(value >> 16), (unsigned char)(value >> 24)
    };
    if (fwrite(bytes, 1, sizeof(bytes), stdout) != sizeof(bytes))
    {
        abort();
    }
}

int main(void)
{
    static uint8_t ram[2u * 1024u * 1024u];
    const uint32_t starts[] = {0x10000u, 0x10010u, 0x10038u, 0x10050u,
                               0x10060u, 0x10068u, 0x1006cu, 0x20000u};
    const uint32_t budgets[] = {1u, 2u, 3u, 5u, 10u, 32u};
    const uint32_t values[][2] = {{7u, 3u}, {7u, 7u}, {0x80000000u, 0xffffffffu},
                                  {0xffffffffu, 0u}, {3u, 0u}, {0xfffffff9u, 3u},
                                  {0x7fffffffu, 1u}, {0x7fffffffu, 0xffffffffu}};
    const uint32_t addresses[] = {0x100u, 0x80200100u, 0x1f801000u, 0x101u};
    for (unsigned p = 0; p < sizeof(starts)/sizeof(starts[0]); ++p)
    for (unsigned b = 0; b < sizeof(budgets)/sizeof(budgets[0]); ++b)
    for (unsigned v = 0; v < sizeof(values)/sizeof(values[0]); ++v)
    for (unsigned a = 0; a < sizeof(addresses)/sizeof(addresses[0]); ++a)
    for (unsigned accept = 0; accept < 2u; ++accept)
    {
        uint32_t gpr[32] = {0};
        for (unsigned i = 1; i < 32u; ++i)
        {
            gpr[i] = 0x11220000u + i;
        }
        gpr[4] = values[v][0];
        gpr[5] = values[v][1];
        gpr[6] = addresses[a];
        gpr[31] = 0x30000u;
        uint32_t hi = 0xabcdu, lo = 0xdcabu;
        memset(ram, 0x5a, sizeof(ram));
        struct s_callbacks callbacks = {0};
        callbacks.accept = accept;
        struct s_context context = {gpr, &hi, &lo, ram, &callbacks,
            read_memory, write_memory, budgets[b], 0, 0, 0, 0, 0};
        const uint32_t reason = guest_entry(&context, starts[p]);
        if (gpr[0] != 0u || context.executed > context.budget || reason > 1u)
        {
            return 1;
        }
        if (starts[p] == 0x10000u && budgets[b] == 32u &&
            (reason != 0u || context.executed != 3u || gpr[8] != 42u ||
             gpr[9] != 43u || context.pc != 0x30000u))
        {
            return 2;
        }
        if (starts[p] == 0x1006cu && budgets[b] == 32u)
        {
            if (v == 2u || v == 6u)
            {
                if (reason != 1u || context.executed != 0u ||
                    context.pc != 0x1006cu || gpr[8] != 0x11220008u)
                {
                    return 4;
                }
            }
            if (v == 7u && (reason != 1u || context.executed != 1u ||
                            context.pc != 0x10070u || gpr[8] != 0x7ffffffeu))
            {
                return 5;
            }
        }
        emit_word(reason);
        emit_word(context.executed);
        emit_word(context.pc);
        emit_word(context.next_pc);
        emit_word(context.in_delay);
        emit_word(context.branch_pc);
        emit_word(hi);
        emit_word(lo);
        for (unsigned i = 0; i < 32u; ++i)
        {
            emit_word(gpr[i]);
        }
        emit_word(callbacks.reads);
        emit_word(callbacks.writes);
        emit_word(callbacks.last_address);
        emit_word(callbacks.last_width);
        emit_word(callbacks.last_value);
        emit_word(callbacks.trace_size);
        for (unsigned i = 0; i < callbacks.trace_size; ++i)
        {
            emit_word(callbacks.trace[i]);
        }
        /* Check all RAM: emit touched bytes and a deterministic whole-RAM hash.
         * Only the aligned word at 0x100 is targeted by fast-path stores. */
        uint64_t hash = UINT64_C(14695981039346656037);
        for (size_t i = 0; i < sizeof(ram); ++i)
        {
            hash = (hash ^ ram[i]) * UINT64_C(1099511628211);
        }
        emit_word((uint32_t)hash);
        emit_word((uint32_t)(hash >> 32));
        if (fwrite(ram + 0x100, 1, 16, stdout) != 16u)
        {
            return 3;
        }
    }
    return 0;
}
