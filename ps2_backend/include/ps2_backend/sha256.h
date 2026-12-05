#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>

namespace ps2_backend
{
    // Incremental SHA-256, derived from the repository's VU0 fixture hash.
    class c_sha256
    {
    public:
        void update(std::span<const std::uint8_t> bytes);
        std::string finish();

    private:
        void compress(const std::uint8_t* block);
        std::array<std::uint32_t, 8> m_hash{0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u,
            0xa54ff53au, 0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u};
        std::array<std::uint8_t, 64> m_block{};
        std::uint64_t m_size{};
        std::size_t m_pending{};
        bool m_finished{};
    };
}
