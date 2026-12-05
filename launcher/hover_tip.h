#pragma once

#include <string>
#include <string_view>

namespace launcher
{
    class c_hover_tip
    {
    public:
        void begin_frame()
        {
            m_seen = false;
        }

        void offer(std::string_view identity, std::string_view help, double now)
        {
            if (help.empty())
            {
                return;
            }
            if (identity != m_identity || help != m_help)
            {
                m_identity = identity;
                m_help = help;
                m_since = now;
            }
            m_seen = true;
        }

        void reset()
        {
            m_identity.clear();
            m_help.clear();
            m_seen = false;
        }

        std::string_view visible(double now)
        {
            if (!m_seen)
            {
                reset();
            }
            return m_seen && now - m_since >= 0.65 ? std::string_view(m_help) : std::string_view{};
        }

    private:
        std::string m_identity, m_help;
        double m_since{};
        bool m_seen{};
    };
}
