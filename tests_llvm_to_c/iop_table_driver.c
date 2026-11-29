#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dlfcn.h>

typedef uint32_t (*t_entry)(void *, uint32_t);
struct s_module
{
    const char *name;
    uint32_t base, size;
    uint64_t hash;
    t_entry entry;
};
_Static_assert(sizeof(struct s_module) == 32, "descriptor stride");
_Static_assert(offsetof(struct s_module, hash) == 16, "hash offset");
_Static_assert(offsetof(struct s_module, entry) == 24, "entry offset");

struct s_context
{
    uint32_t *gpr, *hi, *lo;
    uint8_t *ram;
    void *cpu;
    int (*read)(void *, uint32_t, uint32_t, uint32_t *);
    int (*write)(void *, uint32_t, uint32_t, uint32_t);
    uint32_t budget, executed, pc, next_pc, in_delay, branch_pc;
};
_Static_assert(sizeof(struct s_context) == 80, "context ABI");

int main(int argc, char **argv)
{
    if (argc != 2)
    {
        return 1;
    }
    void *library = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
    if (library == NULL)
    {
        fprintf(stderr, "%s\n", dlerror());
        return 2;
    }
    uint32_t (*count)(void) = (uint32_t (*)(void))dlsym(library, "iop_aot_module_count");
    const struct s_module *(*modules)(void) =
        (const struct s_module *(*)(void))dlsym(library, "iop_aot_modules");
    if (!count || !modules || count() != 2u)
    {
        return 3;
    }
    const struct s_module *table = modules();
    if (!table || strcmp(table[0].name, "synthetic") ||
        strcmp(table[1].name, "region-alias") ||
        table[0].base != 0x10000u || table[0].size != 0x7cu ||
        table[1].base != 0x10014u || table[1].size != 4u ||
        table[0].hash != UINT64_C(0x89abcdef01234567) ||
        table[1].hash != UINT64_C(0xfedcba9876543210) ||
        table[0].entry != (t_entry)dlsym(library, "guest_entry") ||
        table[1].entry != (t_entry)dlsym(library, "guest_entry_region_1") ||
        !table[0].entry || !table[1].entry)
    {
        return 4;
    }
    uint32_t gpr[32] = {0}, hi = 9u, lo = 11u;
    struct s_context context = {gpr, &hi, &lo, NULL, NULL, NULL, NULL,
                                32u, 0, 0, 0, 0, 0};
    gpr[31] = 0x30000u;
    if (table[0].entry(&context, table[0].base) != 0u ||
        context.executed != 3u || gpr[8] != 42u || gpr[9] != 43u ||
        context.pc != 0x30000u)
    {
        return 5;
    }
    context.budget = 1u;
    if (table[1].entry(&context, table[1].base) != 0u ||
        context.executed != 1u || gpr[8] != 11u ||
        context.pc != 0x10018u)
    {
        return 6;
    }
    puts("IOP registration and callable relocations: PASS");
    return dlclose(library) != 0;
}
