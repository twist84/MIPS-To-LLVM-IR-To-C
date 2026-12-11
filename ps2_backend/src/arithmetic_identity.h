#pragma once

#include <array>
#include <cstdint>
#include <string_view>

namespace ps2_backend::backend_detail
{
    struct s_arithmetic_identity
    {
        std::uint32_t m_vu1_abi;
        std::string_view m_policy;
    };

    // Exact identities emitted by the qualified R5900 policy header.
    // Unknown/reserved ABI values and unknown policy tokens fail closed.
    inline constexpr std::array<s_arithmetic_identity, 6> k_arithmetic_identities{{
        {20u, "strict-booth-v1"},
        {0x80000018u, "full-significand-native-root-conversion-add-mac-v5"},
        {0x80000019u, "native-direct-mul-v6"},
        {0x8000001au, "native-mixed-add-v7"},
        {0x8000001du, "native-estimate-x86-64-v8r1"},
        {0x8000001eu, "native-efu-x86-64-v9r1"}
    }};

    constexpr std::string_view arithmetic_policy(std::uint64_t abi)
    {
        std::string_view result;
        for (const auto& identity : k_arithmetic_identities)
        {
            if (identity.m_vu1_abi == abi)
            {
                result = identity.m_policy;
                break;
            }
        }
        return result;
    }

    constexpr std::uint32_t arithmetic_vu1_abi(std::string_view policy)
    {
        std::uint32_t result = 0u;
        for (const auto& identity : k_arithmetic_identities)
        {
            if (identity.m_policy == policy)
            {
                result = identity.m_vu1_abi;
                break;
            }
        }
        return result;
    }

    constexpr bool arithmetic_identity_roundtrip()
    {
        bool valid = true;
        for (const auto& identity : k_arithmetic_identities)
        {
            valid = valid && arithmetic_policy(identity.m_vu1_abi) == identity.m_policy &&
                arithmetic_vu1_abi(identity.m_policy) == identity.m_vu1_abi;
        }
        return valid;
    }

    static_assert(arithmetic_identity_roundtrip());
    static_assert(arithmetic_policy(0u).empty());
    static_assert(arithmetic_policy(0x8000001bu).empty());
    static_assert(arithmetic_policy(0x8000001cu).empty());
    static_assert(arithmetic_policy(0x180000018ull).empty());
    static_assert(arithmetic_vu1_abi("native-estimate-x86-64-v8") == 0u);
    static_assert(arithmetic_vu1_abi("native-efu-x86-64-v9") == 0u);
    static_assert(arithmetic_vu1_abi("") == 0u);
} // namespace ps2_backend::backend_detail
