#pragma once

#include <algorithm>
#include <cstddef>
#include <string>
#include <string_view>

namespace launcher
{
    inline std::size_t utf8_boundary(std::string_view value, std::size_t position)
    {
        position = std::min(position, value.size());
        for (; position > 0 && position < value.size() &&
             (static_cast<unsigned char>(value[position]) & 0xc0u) == 0x80u; --position)
        {
        }
        return position;
    }

    inline std::size_t utf8_previous(std::string_view value, std::size_t position)
    {
        position = std::min(position, value.size());
        return position == 0 ? 0 : utf8_boundary(value, position - 1);
    }

    inline std::size_t utf8_next(std::string_view value, std::size_t position)
    {
        position = utf8_boundary(value, position);
        if (position < value.size())
        {
            ++position;
        }
        for (; position < value.size() &&
             (static_cast<unsigned char>(value[position]) & 0xc0u) == 0x80u; ++position)
        {
        }
        return position;
    }

    class c_text_edit
    {
    public:
        void move(std::string_view value, std::size_t position, bool extend = false)
        {
            m_caret = utf8_boundary(value, position);
            if (!extend)
            {
                m_anchor = m_caret;
            }
        }

        void clamp(std::string_view value)
        {
            m_caret = utf8_boundary(value, m_caret);
            m_anchor = utf8_boundary(value, m_anchor);
        }

        void select_all(std::string_view value)
        {
            m_anchor = 0;
            m_caret = value.size();
        }

        std::size_t caret() const { return m_caret; }
        std::size_t first() const { return std::min(m_caret, m_anchor); }
        std::size_t last() const { return std::max(m_caret, m_anchor); }

        void horizontal(std::string_view value, bool right, bool extend)
        {
            if (!extend && first() != last())
            {
                move(value, right ? last() : first());
            }
            else
            {
                move(value, right ? utf8_next(value, m_caret) :
                     utf8_previous(value, m_caret), extend);
            }
        }

        bool replace(std::string& value, std::string_view input)
        {
            clamp(value);
            const auto retained = value.size() - (last() - first());
            if (retained > 8192 || input.size() > 8192 - retained ||
                input.find_first_of("\r\n\t") != std::string_view::npos)
            {
                return false;
            }
            const auto start = first();
            value.replace(start, last() - start, input);
            move(value, start + input.size());
            return true;
        }

        void erase(std::string& value, bool forward)
        {
            clamp(value);
            if (first() == last())
            {
                move(value, forward ? utf8_next(value, m_caret) :
                     utf8_previous(value, m_caret), true);
            }
            replace(value, {});
        }

    private:
        std::size_t m_caret{}, m_anchor{};
    };
}
