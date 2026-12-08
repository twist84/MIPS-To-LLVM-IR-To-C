#pragma once

#include <charconv>
#include <cstdint>
#include <stdexcept>
#include <string_view>

namespace ps2_backend::cli_parse_detail
{
    inline std::uint64_t parse_decimal(std::string_view value, const char* message)
    {
        std::uint64_t result{};
        const auto parsed = std::from_chars(value.data(), value.data() + value.size(), result);
        if (parsed.ec != std::errc{} || parsed.ptr != value.data() + value.size())
        {
            throw std::runtime_error(message);
        }
        return result;
    }

    inline std::uint32_t parse_pc(std::string_view value, const char* message)
    {
        int base = 10;
        if (value.starts_with("0x") || value.starts_with("0X"))
        {
            value.remove_prefix(2);
            base = 16;
        }
        std::uint32_t result{};
        const auto parsed = std::from_chars(value.data(), value.data() + value.size(), result, base);
        if (value.empty() || parsed.ec != std::errc{} || parsed.ptr != value.data() + value.size())
        {
            throw std::runtime_error(message);
        }
        return result;
    }
}
