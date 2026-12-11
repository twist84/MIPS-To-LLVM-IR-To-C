#include "ee_orc_native.h"

#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace
{
    using t_guest = std::uint32_t (*)(void*, void*);

    std::uint32_t hot(void* cpu, void*)
    {
        return *static_cast<std::uint32_t*>(cpu) + 1u;
    }

    std::uint32_t cold(void* cpu, void*)
    {
        return *static_cast<std::uint32_t*>(cpu) + 2u;
    }

    bool exercise(t_guest entry)
    {
        bool passed = entry != nullptr;
        if (passed)
        {
            for (unsigned i = 0; i < 100; ++i)
            {
                std::uint32_t value = i < 90 ? 0u : 1u;
                const auto before = value;
                const auto result = entry(&value, nullptr);
                passed = passed && value == before && result == (before == 0 ? 1u : 3u);
            }
        }
        return passed;
    }

    bool native_arm(const std::filesystem::path& path, bool unload)
    {
#ifdef _WIN32
        const auto library = LoadLibraryW(path.c_str());
        const auto entry = library ? reinterpret_cast<t_guest>(GetProcAddress(library, "guest_pgo_probe")) : nullptr;
#else
        const auto library = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
        const auto entry = library ? reinterpret_cast<t_guest>(dlsym(library, "guest_pgo_probe")) : nullptr;
#endif
        bool passed = exercise(entry);
        if (library && unload)
        {
#ifdef _WIN32
            passed = FreeLibrary(library) != 0 && passed;
#else
            passed = dlclose(library) == 0 && passed;
#endif
        }
        return passed;
    }

    bool orc_training(const std::filesystem::path& path, const char* profile)
    {
        std::ifstream input(path, std::ios::binary);
        const std::string ir{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
        const s_ee_orc_import imports[]{
            {"ee_pgo_hot", reinterpret_cast<std::uintptr_t>(&hot)},
            {"ee_pgo_cold", reinterpret_cast<std::uintptr_t>(&cold)}};
        char error[1024]{};
        auto* session = ee_orc_create_training(1, imports, 2, error, sizeof(error));
        if (!session)
        {
            std::cerr << error << '\n';
            return false;
        }
        const auto address = ee_orc_compile(session, 4, "guest_pgo_probe", ir.data(), ir.size(), error, sizeof(error));
        std::string second_ir = ir;
        const auto position = second_ir.find("guest_pgo_probe");
        if (position == std::string::npos)
        {
            ee_orc_destroy(session);
            return false;
        }
        second_ir.replace(position, std::strlen("guest_pgo_probe"), "guest_pgo_second");
        const auto second = ee_orc_compile(session, 8, "guest_pgo_second",
            second_ir.data(), second_ir.size(), error, sizeof(error));
        std::size_t hits{}, misses{}, writes{};
        bool passed = exercise(reinterpret_cast<t_guest>(address)) &&
            exercise(reinterpret_cast<t_guest>(second)) &&
            !ee_orc_cache_counts(session, &hits, &misses, &writes) &&
            ee_orc_write_training_profile(session, profile, error, sizeof(error));
        if (passed)
        {
            // Re-export must never replace existing profile evidence.
            passed = !ee_orc_write_training_profile(session, profile, error, sizeof(error));
        }
        if (!passed)
        {
            std::cerr << "ORC training probe: " << error << '\n';
        }
        ee_orc_destroy(session);
        return passed;
    }

    bool orc_arm(const std::filesystem::path& path, const std::filesystem::path& cache,
        std::size_t expected_hits)
    {
        std::ifstream input(path, std::ios::binary);
        const std::string ir{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
        if (!input || ir.empty())
        {
            return false;
        }
        const s_ee_orc_import imports[]{
            {"ee_pgo_hot", reinterpret_cast<std::uintptr_t>(&hot)},
            {"ee_pgo_cold", reinterpret_cast<std::uintptr_t>(&cold)}};
        const auto directory = cache.string();
        char error[1024]{};
        auto* session = ee_orc_create_cached(1, imports, 2, directory.c_str(), error, sizeof(error));
        if (!session)
        {
            std::cerr << error << '\n';
            return false;
        }
        const auto address = ee_orc_compile(session, 4, "guest_pgo_probe", ir.data(), ir.size(), error, sizeof(error));
        std::size_t hits{}, misses{}, writes{};
        const bool passed = exercise(reinterpret_cast<t_guest>(address)) &&
            ee_orc_cache_counts(session, &hits, &misses, &writes) &&
            hits == expected_hits && misses == 1u - expected_hits && writes == 1u - expected_hits;
        if (!passed)
        {
            std::cerr << "ORC profile-use probe: " << error << " hits=" << hits
                      << " misses=" << misses << " writes=" << writes << '\n';
        }
        ee_orc_destroy(session);
        return passed;
    }
}

int main(int argc, char** argv)
{
    bool passed = false;
    if (argc == 3 && (std::strcmp(argv[1], "exit") == 0 || std::strcmp(argv[1], "unload") == 0))
    {
        passed = native_arm(std::filesystem::absolute(argv[2]), std::strcmp(argv[1], "unload") == 0);
    }
    else if (argc == 4 && std::strcmp(argv[1], "orc-train") == 0)
    {
        passed = orc_training(argv[2], argv[3]);
    }
    else if (argc == 4 && std::strcmp(argv[1], "orc") == 0)
    {
        const auto cache = std::filesystem::canonical(argv[3]);
        passed = orc_arm(argv[2], cache, 0) && orc_arm(argv[2], cache, 1);
    }
    if (!passed)
    {
        std::cerr << "EE IR PGO probe failed\n";
    }
    return passed ? 0 : 1;
}
