#pragma once

#include "inventory_detail.h"
#include "ps2_backend/sha256.h"

#include <array>
#include <limits>
#ifdef _WIN32
#include <windows.h>
#include <bcrypt.h>
#endif

namespace ps2_backend::inventory_detail
{
#ifdef _WIN32
    // Keep the same SHA-256 byte identity and full-file verification,
    // but use the OS implementation for multi-gigabyte retail caches.
    class c_sha256_provider
    {
    public:
        c_sha256_provider()
        {
            require(BCryptOpenAlgorithmProvider(&m_handle, BCRYPT_SHA256_ALGORITHM,
                nullptr, 0) >= 0, "cannot open Windows SHA-256 provider");
        }

        ~c_sha256_provider()
        {
            (void)BCryptCloseAlgorithmProvider(m_handle, 0);
        }

        c_sha256_provider(const c_sha256_provider&) = delete;
        c_sha256_provider& operator=(const c_sha256_provider&) = delete;

        BCRYPT_ALG_HANDLE handle() const
        {
            return m_handle;
        }

    private:
        BCRYPT_ALG_HANDLE m_handle{};
    };

    class c_file_sha256
    {
    public:
        c_file_sha256()
        {
            static const c_sha256_provider provider;
            require(BCryptCreateHash(provider.handle(), &m_handle, nullptr, 0,
                nullptr, 0, 0) >= 0, "cannot create Windows SHA-256 hash");
        }

        ~c_file_sha256()
        {
            (void)BCryptDestroyHash(m_handle);
        }

        c_file_sha256(const c_file_sha256&) = delete;
        c_file_sha256& operator=(const c_file_sha256&) = delete;

        void update(std::span<std::uint8_t> bytes)
        {
            require(bytes.size() <= (std::numeric_limits<ULONG>::max)(),
                "Windows SHA-256 chunk too large");
            if (!bytes.empty())
            {
                require(BCryptHashData(m_handle, bytes.data(),
                    static_cast<ULONG>(bytes.size()), 0) >= 0, "Windows SHA-256 update failed");
            }
        }

        std::string finish()
        {
            std::array<std::uint8_t, 32> digest{};
            require(BCryptFinishHash(m_handle, digest.data(), static_cast<ULONG>(digest.size()),
                0) >= 0, "Windows SHA-256 finalization failed");
            constexpr char hex[] = "0123456789abcdef";
            std::string result;
            result.reserve(64);
            for (const auto byte : digest)
            {
                result.push_back(hex[byte >> 4]);
                result.push_back(hex[byte & 15u]);
            }
            return result;
        }

    private:
        BCRYPT_HASH_HANDLE m_handle{};
    };
#else
    using c_file_sha256 = c_sha256;
#endif
}
