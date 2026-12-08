#pragma once

#include "backend_text_detail.h"

#include <algorithm>
#include <filesystem>
#include <initializer_list>
#include <string>
#include <string_view>

namespace ps2_backend::session_detail
{
    inline std::filesystem::path from_utf8(std::string_view raw)
    {
        std::u8string value;
        value.reserve(raw.size());
        for (unsigned char ch : raw)
        {
            value.push_back(static_cast<char8_t>(ch));
        }
        return std::filesystem::path(value);
    }

    inline std::string_view trim(std::string_view value)
    {
        return backend_detail::trim_ascii(value);
    }

    inline bool in(std::string_view value, std::initializer_list<std::string_view> choices)
    {
        return std::find(choices.begin(), choices.end(), value) != choices.end();
    }
}
