#include "r3000a/ir_lifter.h"

#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace
{
bool parse_base(const char* text, uint32_t* value)
{
    errno = 0;
    char* end = nullptr;
    const unsigned long parsed = std::strtoul(text, &end, 0);
    if (errno != 0 || end == text || *end != '\0' || parsed > 0xfffffffful)
    {
        return false;
    }

    *value = static_cast<uint32_t>(parsed);
    return true;
}

bool valid_symbol(const std::string& symbol)
{
    if (symbol.empty() ||
        !((symbol[0] >= 'A' && symbol[0] <= 'Z') ||
          (symbol[0] >= 'a' && symbol[0] <= 'z') ||
          symbol[0] == '_'))
    {
        return false;
    }

    for (const char ch : symbol)
    {
        if (!((ch >= 'A' && ch <= 'Z') ||
              (ch >= 'a' && ch <= 'z') ||
              (ch >= '0' && ch <= '9') ||
              ch == '_'))
        {
            return false;
        }
    }

    return true;
}
}

int main(int argc, char** argv)
{
    if (argc != 5)
    {
        std::fprintf(stderr,
            "usage: %s INPUT.bin BASE OUTPUT.ll SYMBOL\n"
            "BASE accepts decimal or 0x-prefixed hexadecimal.\n",
            argv[0]);
        return 2;
    }

    uint32_t base = 0u;
    const std::string symbol = argv[4];
    if (!parse_base(argv[2], &base) || (base & 3u) != 0u ||
        !valid_symbol(symbol))
    {
        std::fprintf(stderr, "invalid base address or LLVM symbol\n");
        return 2;
    }

    std::ifstream input(argv[1], std::ios::binary);
    if (!input)
    {
        std::fprintf(stderr, "cannot open input: %s\n", argv[1]);
        return 1;
    }

    std::vector<uint8_t> bytes;
    const std::vector<char> raw{
        std::istreambuf_iterator<char>(input),
        std::istreambuf_iterator<char>()};
    bytes.assign(raw.begin(), raw.end());
    if (bytes.empty() || (bytes.size() & 3u) != 0u ||
        static_cast<uint64_t>(base) + bytes.size() > 0x100000000ull)
    {
        std::fprintf(stderr, "input must be non-empty, word-aligned, and in range\n");
        return 1;
    }

    r3000a::s_r3000a_ir_module module;
    module.m_name = argv[1];
    module.m_base = base;
    module.m_text = std::move(bytes);

    const std::string ir = r3000a::r3000a_lift_module_ir(module, symbol);
    std::ofstream output(argv[3], std::ios::binary | std::ios::trunc);
    if (!output || !(output << ir))
    {
        std::fprintf(stderr, "cannot write output: %s\n", argv[3]);
        return 1;
    }

    std::fprintf(stderr, "emitted %zu bytes from 0x%08x to %s\n",
        module.m_text.size(), module.m_base, argv[3]);
    return 0;
}
