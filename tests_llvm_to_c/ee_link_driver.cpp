#include "ee_dispatcher.h"
#include "ee_runtime.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace
{
#if defined(_WIN32)
using t_library = HMODULE;

t_library open_library(const char* path)
{
    return LoadLibraryA(path);
}

FARPROC load_symbol(t_library library, const char* name)
{
    return GetProcAddress(library, name);
}

bool close_library(t_library library)
{
    return FreeLibrary(library) != 0;
}
#else
using t_library = void*;

t_library open_library(const char* path)
{
    return dlopen(path, RTLD_NOW | RTLD_LOCAL);
}

void* load_symbol(t_library library, const char* name)
{
    return dlsym(library, name);
}

bool close_library(t_library library)
{
    return dlclose(library) == 0;
}
#endif
}

int main(int argc, char** argv)
{
    if (argc != 2)
    {
        return 1;
    }
    const t_library library = open_library(argv[1]);
    if (library == nullptr)
    {
#if defined(_WIN32)
        std::fprintf(stderr, "LoadLibrary failed: %lu\n", static_cast<unsigned long>(GetLastError()));
#else
        std::fprintf(stderr, "%s\n", dlerror());
#endif
        return 1;
    }
    using t_run = uint32_t (*)(ee::s_ee_cpu_state*, ee::s_ee_runtime*,
        uint32_t, uint32_t*, uint32_t*, uint32_t*);
    using t_resolve = ee::t_ee_translated_entry (*)(uint32_t);
    using t_owner = uint32_t (*)(uint32_t, ee::t_ee_translated_entry);
    const auto run = reinterpret_cast<t_run>(load_symbol(library, "ee_game_run"));
    const auto resolve = reinterpret_cast<t_resolve>(load_symbol(library, "ee_game_resolve_entry"));
    const auto owner = reinterpret_cast<t_owner>(load_symbol(library, "ee_game_resolve_owner"));
    if (!run || !resolve || !owner || !resolve(0x100008u) || !resolve(0x100040u) ||
        owner(0x100008u, resolve(0x100008u)) != 0x100008u ||
        owner(0x100040u, resolve(0x100040u)) != 0x100040u)
    {
        return 1;
    }
    for (uint32_t input = 0; input < 64u; ++input)
    {
        ee::s_ee_cpu_state cpu{};
        ee::s_ee_runtime runtime{};
        cpu.m_pc = 0x100008u;
        cpu.m_gpr[4].m_lo = input;
        uint32_t count = 0u, pc = 0u, status = 0u;
        const uint32_t reason = run(&cpu, &runtime, 16u, &count, &pc, &status);
        if (pc != 0u || cpu.m_pc != 0u || cpu.m_gpr[2].m_lo != input + 9u ||
            cpu.m_gpr[4].m_lo != input + 1u || count < 2u ||
            status != static_cast<uint32_t>(ee::e_ee_dispatch_status::EXITED) ||
            reason != static_cast<uint32_t>(ee::e_ee_exit_reason::EE_EXIT_RETURN))
        {
            std::fprintf(stderr, "dispatch failed: input=%u count=%u pc=%x v0=%llu status=%u reason=%u\n",
                input, count, pc, static_cast<unsigned long long>(cpu.m_gpr[2].m_lo),
                status, reason);
            return 1;
        }
        std::printf("%u %u %u %u %llu", input, count, status, reason,
            static_cast<unsigned long long>(runtime.m_guest_instruction_attempts));
        for (const auto& reg : cpu.m_gpr)
        {
            std::printf(" %016llx %016llx", static_cast<unsigned long long>(reg.m_lo),
                static_cast<unsigned long long>(reg.m_hi));
        }
        std::puts("");
    }
    return close_library(library) ? 0 : 1;
}
