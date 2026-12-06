#pragma once

#include "ps2_backend/projection.h"

namespace ps2_backend
{
    // Read-only candidates, indexed from a fixed ELF image. A caller must
    // still authenticate a real cache miss and validate each appended lift.
    class c_sibling_tables
    {
    public:
        explicit c_sibling_tables(std::span<const std::uint8_t> image);
        std::vector<std::uint32_t> pointers(std::uint32_t anchor, unsigned limit) const;
        std::vector<std::uint32_t> guarded(std::uint32_t anchor, unsigned limit) const;

    private:
        struct s_run
        {
            std::vector<std::uint32_t> words;
            std::size_t distinct{};
        };
        std::vector<s_run> m_pointer_runs;
        std::vector<std::vector<std::uint32_t>> m_guarded_tables;
    };
}
