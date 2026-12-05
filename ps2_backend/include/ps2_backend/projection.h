#pragma once

#include "ps2_backend/pnach.h"

#include <utility>

namespace ps2_backend
{
    struct s_load_segment
    {
        std::size_t index{};
        std::uint32_t offset{}, address{}, filesz{}, memsz{}, flags{};
    };

    struct s_elf_mapping
    {
        std::vector<s_load_segment> segments;
        std::vector<std::pair<std::uint64_t, std::uint64_t>> protected_ranges;
    };

    struct s_projection_row
    {
        s_patch_write write;
        std::string status;
        std::optional<std::size_t> segment;
        bool executable{};
        std::uint64_t file_offset{};
        std::uint32_t old_word{};
    };

    struct s_executable_span
    {
        s_patch_write write;
        std::uint32_t byte_mask{};
        std::vector<std::size_t> source_lines;
    };

    std::vector<std::uint8_t> read_elf_bytes(const std::filesystem::path& elf);
    s_elf_mapping load_segments(std::span<const std::uint8_t> data);
    std::vector<s_projection_row> analyze_projection(std::span<const std::uint8_t> data,
                                                    std::span<const s_patch_write> writes);
    std::vector<s_executable_span> normalize_executable_writes(std::span<const std::uint8_t> data,
                                                               std::span<const s_patch_write> writes);
    std::string classify_write(std::span<const std::uint8_t> data, const s_elf_mapping& mapping,
                               const s_patch_write& write);
    // Offline projection returns a new byte vector; the input is never mutated.
    std::vector<std::uint8_t> project_words(std::span<const std::uint8_t> data,
                                           std::span<const s_patch_write> writes);
    std::string projection_report_json(std::span<const std::uint8_t> data,
        const s_patch_file& patch, std::span<const std::string> names, bool normalize, bool project);
    std::string projection_json(std::span<const s_projection_row> rows);
    std::string normalized_json(std::span<const s_executable_span> spans);
}
