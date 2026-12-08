#pragma once

#include "backend_path_detail.h"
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
        return backend_detail::path_from_utf8(raw);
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
