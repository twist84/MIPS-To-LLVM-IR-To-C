#include "ee_orc_native.h"

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <cstring>
#include <string>

namespace
{
uint32_t probe(void* cpu, void*)
{
    auto* value = static_cast<uint32_t*>(cpu);
    *value += 3;
    return *value;
}

uint32_t alternate_probe(void* cpu, void*)
{
    auto* value = static_cast<uint32_t*>(cpu);
    *value += 7;
    return *value;
}

bool check(bool condition, const char* message, const char* error)
{
    if (!condition)
    {
        std::fprintf(stderr, "%s: %s\n", message, error);
    }
    return condition;
}

bool run(unsigned opt)
{
    const char* ir = R"IR(
declare i32 @ee_test_probe(ptr, ptr)
define i32 @guest_probe(ptr %cpu, ptr %rt) {
  %result = call i32 @ee_test_probe(ptr %cpu, ptr %rt)
  ret i32 %result
}
)IR";
    char error[1024]{};
    const s_ee_orc_import imported{"ee_test_probe", reinterpret_cast<uintptr_t>(&probe)};
    auto* session = ee_orc_create(opt, &imported, 1, error, sizeof(error));
    if (!check(session != nullptr, "create", error))
    {
        return false;
    }
    auto compile = [&](uint32_t pc, const char* text, const char* name)
    {
        return ee_orc_compile(session, pc, name, text, std::strlen(text), error, sizeof(error));
    };
    const auto address = compile(0x1000, ir, "guest_probe");
    bool ok = check(address != 0, "compile", error);
    if (ok)
    {
        auto entry = reinterpret_cast<uint32_t (*)(void*, void*)>(address);
        for (uint32_t i = 0; i < 128; ++i)
        {
            uint32_t value = i;
            ok &= check(entry(&value, nullptr) == i + 3 && value == i + 3, "invoke", error);
        }
        ok &= check(compile(0x1000, ir, "guest_probe") == address, "cache hit", error);
        const std::string changed = std::string(ir) + "\n";
        ok &= check(!compile(0x1000, changed.c_str(), "guest_probe"), "changed identity", error);
        ok &= check(!compile(0x1001, ir, "guest_probe"), "unaligned PC", error);
        ok &= check(!compile(0x1004, ir, "guest_probe"), "duplicate symbol", error);
        const char* missing = R"IR(
declare i32 @ee_missing(ptr, ptr)
define i32 @guest_missing(ptr %cpu, ptr %rt) {
  %result = call i32 @ee_missing(ptr %cpu, ptr %rt)
  ret i32 %result
}
)IR";
        ok &= check(!compile(0x1004, missing, "guest_missing") &&
                    std::strstr(error, "unbound EE helper"), "missing helper", error);
        ok &= check(compile(0x1000, ir, "guest_probe") == address, "retained entry", error);
        // Force a 32 KiB stack allocation with escaped addresses at opposite
        // ends, exercising real stack probing rather than a small leaf frame.
        const char* large = R"IR(
declare i32 @ee_test_probe(ptr, ptr)
define i32 @guest_large_stack(ptr %cpu, ptr %rt) {
  %storage = alloca [8192 x i32], align 16
  %first = getelementptr [8192 x i32], ptr %storage, i32 0, i32 0
  %last = getelementptr [8192 x i32], ptr %storage, i32 0, i32 8191
  store volatile i32 17, ptr %first
  store volatile i32 29, ptr %last
  %a = call i32 @ee_test_probe(ptr %first, ptr %rt)
  %b = call i32 @ee_test_probe(ptr %last, ptr %rt)
  %x = load volatile i32, ptr %first
  %y = load volatile i32, ptr %last
  %sum = add i32 %a, %b
  %sum2 = add i32 %x, %y
  %result = add i32 %sum, %sum2
  ret i32 %result
}
)IR";
        const auto large_address = compile(0x1004, large, "guest_large_stack");
        ok &= check(large_address != 0, "large stack materialization", error);
        if (large_address)
        {
            const auto large_entry = reinterpret_cast<uint32_t (*)(void*, void*)>(large_address);
            for (unsigned i = 0; i < 128; ++i)
            {
                ok &= check(large_entry(nullptr, nullptr) == 104, "large stack invocation", error);
            }
        }
        const char* direct_stack_probe = R"IR(
declare void @__chkstk()
define i32 @guest_direct_stack_probe(ptr %cpu, ptr %rt) {
  call void @__chkstk()
  ret i32 0
}
)IR";
        ok &= check(!compile(0x1008, direct_stack_probe, "guest_direct_stack_probe") &&
                    std::strstr(error, "unbound EE helper"), "direct stack probe refused", error);
        ok &= check(compile(0x1000, ir, "guest_probe") == address, "entry survives large stack", error);

    }
    ee_orc_destroy(session);
    return ok;
}
}

namespace
{
bool verify_object_cache()
{
    const char* ir = R"IR(
declare i32 @ee_test_probe(ptr, ptr)
define i32 @guest_cached(ptr %cpu, ptr %rt) {
  %result = call i32 @ee_test_probe(ptr %cpu, ptr %rt)
  ret i32 %result
}
)IR";
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto root = std::filesystem::canonical(std::filesystem::temp_directory_path()) /
        ("ee-orc-object-test-" + std::to_string(stamp));
    if (!std::filesystem::create_directory(root))
    {
        return false;
    }
    struct s_cleanup
    {
        std::filesystem::path m_root;
        ~s_cleanup()
        {
            std::error_code ec;
            std::filesystem::remove_all(m_root, ec);
        }
    } cleanup{root};
    const auto directory = root.string();
    auto arm = [&](unsigned opt, uintptr_t helper, uint32_t increment, const char* text,
                   size_t expected_hits, size_t expected_misses, size_t expected_writes)
    {
        char error[1024]{};
        const s_ee_orc_import imported{"ee_test_probe", helper};
        auto* session = ee_orc_create_cached(opt, &imported, 1, directory.c_str(),
                                             error, sizeof(error));
        if (!check(session != nullptr, "cached session create", error))
        {
            return false;
        }
        const auto address = ee_orc_compile(session, 0x1000, "guest_cached", text,
                                            std::strlen(text), error, sizeof(error));
        bool ok = check(address != 0, "cached compile", error);
        if (address)
        {
            const auto entry = reinterpret_cast<uint32_t (*)(void*, void*)>(address);
            uint32_t value = 4;
            ok &= check(entry(&value, nullptr) == 4 + increment && value == 4 + increment,
                        "cached relocation and helper binding", error);
        }
        size_t hits = 0, misses = 0, writes = 0;
        ok &= check(ee_orc_cache_counts(session, &hits, &misses, &writes) &&
                    hits == expected_hits && misses == expected_misses &&
                    writes == expected_writes, "object cache counts", error);
        ee_orc_destroy(session);
        return ok;
    };
    const auto first = reinterpret_cast<uintptr_t>(&probe);
    const auto second = reinterpret_cast<uintptr_t>(&alternate_probe);
    bool ok = arm(0, first, 3, ir, 0, 1, 1);
    ok &= arm(0, second, 7, ir, 1, 0, 0);
    std::filesystem::path original;
    for (const auto& file : std::filesystem::directory_iterator(root))
    {
        if (file.path().extension() == ".obj")
        {
            original = file.path();
        }
    }
    ok &= check(!original.empty(), "object file published", "");
    if (!original.empty())
    {
        // A corrupted object must not be linked or silently overwritten.
        std::ofstream output(original, std::ios::binary | std::ios::trunc);
        output << "corrupt";
        output.close();
        ok &= arm(0, second, 7, ir, 0, 1, 0);
        ok &= check(std::filesystem::file_size(original) == 7, "corrupt entry preserved", "");
    }
    ok &= arm(1, first, 3, ir, 0, 1, 1);
    const std::string changed = std::string(ir) + "\n";
    ok &= arm(0, first, 3, changed.c_str(), 0, 1, 1);
    return ok;
}
}

int main()
{
    const bool o0 = run(0);
    const bool o1 = run(1);
    const bool objects = verify_object_cache();
    if (o0 && o1 && objects)
    {
        std::puts("Native ORC: 256 callback and 256 large-stack invocations plus admission checks passed");
    }
    if (objects)
    {
        std::puts("Native ORC: persistent object reuse, helper rebinding, target/IR separation and corruption refusal passed");
    }
    return o0 && o1 && objects ? 0 : 1;
}
