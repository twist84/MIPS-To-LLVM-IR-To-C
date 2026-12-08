#pragma once

#include <stdexcept>

namespace ps2_backend::backend_detail
{
    inline void require(bool condition, const char* message)
    {
        if (!condition)
        {
            throw std::runtime_error(message);
        }
    }
}
