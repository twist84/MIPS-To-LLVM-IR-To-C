#pragma once

#include <algorithm>
#include <cstddef>
#include <deque>
#include <set>
#include <string>
#include <string_view>
#include <utility>

namespace launcher
{
    // Bounded display history; the original log on disk is never truncated.
    class c_log_buffer
    {
    public:
        struct s_line
        {
            std::string text;
            int width{};
        };

        explicit c_log_buffer(std::size_t capacity = 20000)
            : m_capacity(std::max<std::size_t>(1, capacity))
        {
        }

        void clear()
        {
            m_lines.clear();
            m_widths.clear();
            m_pending.clear();
            m_discarding = false;
            m_discarded = 0;
        }

        template<class Measure>
        void append(std::string_view bytes, Measure measure)
        {
            for (char ch : bytes)
            {
                if (ch == '\n')
                {
                    finish(measure, true);
                }
                else if (!m_discarding)
                {
                    if (m_pending.size() == 16384)
                    {
                        m_discarding = true;
                    }
                    else if (ch == '\0')
                    {
                        m_pending.push_back('?');
                    }
                    else
                    {
                        m_pending.push_back(ch);
                    }
                }
            }
        }

        template<class Measure>
        void finish(Measure measure, bool newline = false)
        {
            if (!newline && m_pending.empty() && !m_discarding)
            {
                return;
            }
            if (!m_pending.empty() && m_pending.back() == '\r')
            {
                m_pending.pop_back();
            }
            if (m_discarding)
            {
                m_pending += " [display line truncated]";
            }
            const int width = std::max(0, measure(m_pending));
            m_widths.insert(width);
            m_lines.push_back({std::move(m_pending), width});
            m_pending.clear();
            m_discarding = false;
            if (m_lines.size() > m_capacity)
            {
                m_widths.erase(m_widths.find(m_lines.front().width));
                m_lines.pop_front();
                ++m_discarded;
            }
        }

        const std::deque<s_line>& lines() const { return m_lines; }
        std::size_t discarded() const { return m_discarded; }
        int width() const { return m_widths.empty() ? 0 : *m_widths.rbegin(); }

    private:
        std::size_t m_capacity;
        std::deque<s_line> m_lines;
        std::multiset<int> m_widths;
        std::string m_pending;
        bool m_discarding{};
        std::size_t m_discarded{};
    };
}
