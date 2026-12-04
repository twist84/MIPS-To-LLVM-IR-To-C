#include "ee_orc_native.h"

#include <cstdio>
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
    }
    ee_orc_destroy(session);
    return ok;
}
}

int main()
{
    const bool o0 = run(0);
    const bool o1 = run(1);
    if (o0 && o1)
    {
        std::puts("Native ORC: 256 exact callback invocations and admission checks passed");
    }
    return o0 && o1 ? 0 : 1;
}
