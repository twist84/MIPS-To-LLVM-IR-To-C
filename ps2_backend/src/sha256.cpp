#include "ps2_backend/sha256.h"

#include <algorithm>
#include <bit>
#include <limits>
#include <stdexcept>

namespace ps2_backend
{
    void c_sha256::compress(const std::uint8_t* block)
    {
        constexpr std::array<std::uint32_t, 64> k_round_constants =
        {{
            0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u,
            0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
            0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u,
            0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
            0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu,
            0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
            0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u,
            0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
            0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u,
            0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
            0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u,
            0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
            0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u,
            0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
            0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u,
            0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u
        }};

        std::array<std::uint32_t, 64> words{};

        for (std::uint32_t i = 0; i < 16; ++i)
        {
            const std::size_t offset = i * 4u;
            words[i] =
                (static_cast<std::uint32_t>(block[offset]) << 24) |
                (static_cast<std::uint32_t>(block[offset + 1]) << 16) |
                (static_cast<std::uint32_t>(block[offset + 2]) << 8) |
                static_cast<std::uint32_t>(block[offset + 3]);
        }

        for (std::uint32_t i = 16; i < 64; ++i)
        {
            const std::uint32_t x = words[i - 15];
            const std::uint32_t y = words[i - 2];
            const std::uint32_t s0 =
                std::rotr(x, 7) ^
                std::rotr(x, 18) ^
                (x >> 3);
            const std::uint32_t s1 =
                std::rotr(y, 17) ^
                std::rotr(y, 19) ^
                (y >> 10);
            words[i] = words[i - 16] + s0 + words[i - 7] + s1;
        }

        std::uint32_t a = m_hash[0];
        std::uint32_t b = m_hash[1];
        std::uint32_t c = m_hash[2];
        std::uint32_t d = m_hash[3];
        std::uint32_t e = m_hash[4];
        std::uint32_t f = m_hash[5];
        std::uint32_t g = m_hash[6];
        std::uint32_t h = m_hash[7];

        for (std::uint32_t i = 0; i < 64; ++i)
        {
            const std::uint32_t sum1 =
                std::rotr(e, 6) ^
                std::rotr(e, 11) ^
                std::rotr(e, 25);
            const std::uint32_t choose = (e & f) ^ (~e & g);
            const std::uint32_t temp1 = h + sum1 + choose +
                                   k_round_constants[i] + words[i];
            const std::uint32_t sum0 =
                std::rotr(a, 2) ^
                std::rotr(a, 13) ^
                std::rotr(a, 22);
            const std::uint32_t majority = (a & b) ^ (a & c) ^ (b & c);
            const std::uint32_t temp2 = sum0 + majority;

            h = g;
            g = f;
            f = e;
            e = d + temp1;
            d = c;
            c = b;
            b = a;
            a = temp1 + temp2;
        }

        m_hash[0] += a;
        m_hash[1] += b;
        m_hash[2] += c;
        m_hash[3] += d;
        m_hash[4] += e;
        m_hash[5] += f;
        m_hash[6] += g;
        m_hash[7] += h;
    }

    void c_sha256::update(std::span<const std::uint8_t> bytes)
    {
        if (m_finished || bytes.size() > std::numeric_limits<std::uint64_t>::max() / 8 - m_size)
        {
            throw std::runtime_error("invalid SHA-256 input length or state");
        }
        m_size += bytes.size();
        for (; !bytes.empty();)
        {
            if (m_pending == 0 && bytes.size() >= m_block.size())
            {
                compress(bytes.data());
                bytes = bytes.subspan(m_block.size());
            }
            else
            {
                const auto count = std::min(bytes.size(), m_block.size() - m_pending);
                std::copy_n(bytes.data(), count, m_block.data() + m_pending);
                m_pending += count;
                bytes = bytes.subspan(count);
                if (m_pending == m_block.size())
                {
                    compress(m_block.data());
                    m_pending = 0;
                }
            }
        }
    }

    std::string c_sha256::finish()
    {
        if (m_finished)
        {
            throw std::runtime_error("SHA-256 already finalized");
        }
        m_finished = true;
        m_block[m_pending++] = 0x80;
        std::fill(m_block.begin() + static_cast<std::ptrdiff_t>(m_pending), m_block.end(), std::uint8_t{0});
        if (m_pending > 56)
        {
            compress(m_block.data());
            m_block.fill(0);
        }
        const auto bits = m_size * 8;
        for (std::size_t i = 0; i < 8; ++i)
        {
            m_block[63 - i] = static_cast<std::uint8_t>(bits >> (i * 8));
        }
        compress(m_block.data());
        constexpr char hex[] = "0123456789abcdef";
        std::string result;
        result.reserve(64);
        for (const auto word : m_hash)
        {
            for (int shift = 28; shift >= 0; shift -= 4)
            {
                result.push_back(hex[(word >> shift) & 15u]);
            }
        }
        return result;
    }
}
