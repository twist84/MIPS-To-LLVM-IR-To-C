#pragma once

#include <algorithm>
#include <string>
#include <string_view>

namespace launcher
{
    class c_session_status
    {
    public:
        void reset()
        {
            m_stage = "Starting session";
            m_detail.clear();
            m_speed.clear();
        }

        void observe(std::string_view line, double now)
        {
            if (line.starts_with("Native backend: "))
            {
                const auto stage = line.substr(16);
                if (stage == "Inspecting disc and shared IR" || stage == "Authenticating existing guest IR" ||
                    stage == "Recompiling guest IR" || stage == "Authenticating native generation" ||
                    stage == "Compiling and linking native generation" || stage == "Native library ready" ||
                    stage == "Preparing authenticated patch selection" ||
                    stage == "Executing guest" || stage == "Finishing session")
                {
                    m_stage = stage;
                    m_detail.clear();
                    m_speed.clear();
                }
            }
            else if (line.starts_with("=== Expansion pass "))
            {
                const auto end = line.find(" (");
                m_stage = std::string(line.substr(4, end == line.npos ? line.size() - 4 : end - 4));
                m_detail.clear();
                m_speed.clear();
            }
            else if (line.starts_with("=== Final traced replay:"))
            {
                m_stage = "Final replay";
                m_detail.clear();
                m_speed.clear();
            }
            else if (line.starts_with("Preparing sparse patch selection"))
            {
                m_stage = "Preparing sparse patch selection";
            }
            else if (line.starts_with("Preparing missing executable selection"))
            {
                m_stage = "Preparing executable runtime pair";
            }
            else if (line.starts_with("LLVM IR [") || line.starts_with("EE replay: ") ||
                     line.starts_with("Replay command still running ("))
            {
                m_detail = line.substr(0, 160);
            }
            else if (line.starts_with("EE ordinary discovery preparing:") ||
                     line.starts_with("live cache-miss: PC="))
            {
                m_stage = "Resolving guest cache miss";
                m_speed.clear();
            }
            else if (line.starts_with("EE ordinary discovery response:") ||
                     line.starts_with("EE ordinary discovery prepared:"))
            {
                m_stage = "Resuming guest";
            }
            else if (line.starts_with("run_game: native library ready:"))
            {
                m_stage = "Native library ready";
            }
            else if (line.starts_with("== Executing translated EE code "))
            {
                m_stage = "Executing guest";
                m_detail.clear();
                m_speed.clear();
            }
            else if (line.starts_with("EE native process wall:") ||
                     line.starts_with("EE patch JIT process exit:") ||
                     line.starts_with("Native launcher: supervisor exited "))
            {
                m_stage = "Finishing session";
                m_detail.clear();
                m_speed.clear();
            }
            else if (line.starts_with("EE speed: "))
            {
                const auto rest = line.substr(10);
                const auto end = rest.find("% actual / ");
                if (end != rest.npos && digits(rest.substr(0, end)))
                {
                    const auto target = rest.substr(end + 11);
                    if (target == "Unlimited" ||
                        (target.ends_with("% target") && digits(target.substr(0, target.size() - 8))))
                    {
                        m_stage = "Executing guest";
                        m_speed = rest;
                        m_sample_time = now;
                        m_sample_lifetime = 5.0;
                    }
                }
            }
            else if (line.starts_with("EE sampled speed: "))
            {
                const auto rest = line.substr(18);
                if (rest.ends_with("%") && digits(rest.substr(0, rest.size() - 1)))
                {
                    m_speed = std::string(rest) + " estimated";
                    m_sample_time = now;
                    m_sample_lifetime = 12.0;
                }
            }
        }

        const std::string& stage() const { return m_stage; }
        const std::string& detail() const { return m_detail; }

        std::string_view speed(double now) const
        {
            return !m_speed.empty() && now - m_sample_time <= m_sample_lifetime ?
                std::string_view(m_speed) : std::string_view{};
        }

    private:
        static bool digits(std::string_view value)
        {
            return !value.empty() && value.size() <= 10 &&
                std::all_of(value.begin(), value.end(), [](char ch) { return ch >= '0' && ch <= '9'; });
        }

        std::string m_stage, m_detail, m_speed;
        double m_sample_time{}, m_sample_lifetime{};
    };
}
