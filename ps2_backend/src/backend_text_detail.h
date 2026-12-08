#pragma once

#include <string_view>

namespace ps2_backend::backend_detail
{
    // Only the six ASCII whitespace characters; Unicode and boot parsing
    // deliberately retain their own whitespace rules.
    inline std::string_view trim_ascii(std::string_view value)
    {
        constexpr std::string_view whitespace = " \t\r\n\v\f";
        const auto first = value.find_first_not_of(whitespace);
        return first == value.npos ? std::string_view{} :
            value.substr(first, value.find_last_not_of(whitespace) - first + 1);
    }
}
