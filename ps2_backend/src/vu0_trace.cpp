#include "ps2_backend/vu0_trace.h"
#include "ps2_backend/inventory.h"
#include "ps2_backend/json.h"
#include "ps2_backend/sha256.h"

#include <array>
#include <fstream>
#include <optional>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace ps2_backend
{
    namespace
    {
        constexpr std::size_t max_line = 1024u * 1024u;
        constexpr std::uint64_t max_bytes = 256u * 1024u * 1024u;
        constexpr std::uint64_t max_steps = 1000000;
        constexpr std::size_t max_messages = 100;
        constexpr std::array<const char*, 3> instruction_fields{"pc", "lower", "upper"};
        constexpr std::array<const char*, 17> state_fields{
            "vi", "vf", "cycle", "micro_pc", "tpc", "branch", "branch_pc",
            "delay_branch_pc", "take_delay_branch", "vi_backup_cycles",
            "vi_backup_register", "vi_backup_old_value", "e_bit", "m_bit",
            "vpu_status", "running", "data_sha256"};

        void require(bool condition, std::string_view message)
        {
            if (!condition)
            {
                throw std::runtime_error(std::string(message));
            }
        }

        bool digest_value(const t_json& value)
        {
            if (!value.is_string())
            {
                return false;
            }
            const auto& text = json_text(value);
            return text.size() == 64 && text.find_first_not_of("0123456789abcdefABCDEF") == text.npos;
        }

        bool word(const t_json& value)
        {
            return value.is_number_unsigned() && json_unsigned(value) <= 0xffffffffu;
        }

        void validate_registers(const t_json& state)
        {
            if (state.contains("vi"))
            {
                const auto& vi = state.at("vi");
                require(vi.is_array() && vi.size() == 32, "vi must contain 32 uint32 entries");
                for (const auto& value : vi)
                {
                    require(word(value), "vi must contain 32 uint32 entries");
                }
            }
            if (state.contains("vf"))
            {
                const auto& vf = state.at("vf");
                require(vf.is_array() && vf.size() == 32, "vf must contain 32 four-lane uint32 vectors");
                for (const auto& vector : vf)
                {
                    require(vector.is_array() && vector.size() == 4, "vf must contain 32 four-lane uint32 vectors");
                    for (const auto& lane : vector)
                    {
                        require(word(lane), "vf must contain 32 four-lane uint32 vectors");
                    }
                }
            }
        }

        void validate_state(const t_json& state, bool complete)
        {
            require(state.is_object(), "missing state object");
            require(state.contains("data_sha256") && digest_value(state.at("data_sha256")), "invalid data_sha256");
            for (const auto* field : state_fields)
            {
                require(!complete || state.contains(field), std::string("missing state fields: ") + field);
                if (!state.contains(field))
                {
                    continue;
                }
                const std::string_view name(field);
                if (name == "vi" || name == "vf" || name == "data_sha256")
                {
                    continue;
                }
                const auto& value = state.at(field);
                if (name == "m_bit")
                {
                    // The original trace fixture used 0/1; both current
                    // producers emit boolean values for this flag.
                    require(value.is_boolean() || (value.is_number_unsigned() && json_unsigned(value) <= 1),
                        "invalid state field: m_bit");
                }
                else if (name == "take_delay_branch" || name == "running")
                {
                    require(value.is_boolean(), std::string("invalid state field: ") + field);
                }
                else
                {
                    require(value.is_number_integer(), std::string("invalid state field: ") + field);
                }
            }
            validate_registers(state);
        }

        bool m_bit_value(const t_json& value)
        {
            return value.is_boolean() ? json_boolean(value) : json_unsigned(value) != 0;
        }

        std::string initial_identity(t_json state)
        {
            if (state.contains("m_bit"))
            {
                state["m_bit"] = m_bit_value(state.at("m_bit"));
            }
            return canonical_json(state);
        }

        std::string path_text(const std::filesystem::path& path)
        {
            const auto utf8 = path.u8string();
            return {reinterpret_cast<const char*>(utf8.data()), utf8.size()};
        }

        class c_trace_reader
        {
        public:
            explicit c_trace_reader(const std::filesystem::path& path) : m_path(path)
            {
                require(std::filesystem::file_size(path) <= max_bytes, "trace byte limit exceeded");
                m_digest = digest_regular_file(path);
                require(m_digest.size <= max_bytes, "trace byte limit exceeded");
                m_stream.open(path, std::ios::binary);
                require(m_stream.is_open(), "cannot read trace");
                auto header = record();
                require(header.has_value() && header->value("kind", t_json{}) == "header", "missing header record");
                require(header->value("schema", t_json{}) == "mips-to-llvm-vu0-trace-v1", "unsupported schema");
                require(header->contains("program_sha256") && digest_value(header->at("program_sha256")),
                    "header has no program_sha256");
                require(header->contains("initial_state"), "header has no initial_state object");
                validate_state(header->at("initial_state"), false);
                // The full initial object, including additional fields, is compared.
                static_cast<void>(canonical_json(header->at("initial_state")));
                m_header = std::move(*header);
            }

            const t_json& header() const
            {
                return m_header;
            }

            std::uint64_t count() const
            {
                return m_count;
            }

            std::optional<t_json> next()
            {
                auto step = record();
                if (step)
                {
                    require(m_count < max_steps, "trace step limit exceeded");
                    require(step->value("kind", t_json{}) == "step", "record is not a step");
                    require(step->contains("step") && step->at("step").is_number_unsigned() &&
                        json_unsigned(step->at("step")) == m_count, "invalid sequential step ordinal");
                    for (const auto* field : instruction_fields)
                    {
                        require(step->contains(field) && word(step->at(field)), std::string("invalid ") + field);
                    }
                    require(step->contains("state"), "step has no state object");
                    validate_state(step->at("state"), true);
                    ++m_count;
                }
                return step;
            }

            void verify()
            {
                const auto closing = digest_regular_file(m_path);
                require(m_bytes == m_digest.size && m_sha.finish() == m_digest.sha256 &&
                    closing.size == m_digest.size && closing.sha256 == m_digest.sha256,
                    "trace input changed");
            }

        private:
            std::optional<t_json> record()
            {
                for (;;)
                {
                    std::string line;
                    for (char ch{}; m_stream.get(ch);)
                    {
                        require(m_bytes < max_bytes && line.size() < max_line, "trace byte or line limit exceeded");
                        ++m_bytes;
                        line.push_back(ch);
                        if (ch == '\n')
                        {
                            break;
                        }
                    }
                    require(!m_stream.bad() && (!m_stream.fail() || m_stream.eof()), "cannot read trace");
                    if (line.empty())
                    {
                        return std::nullopt;
                    }
                    ++m_line;
                    m_sha.update({reinterpret_cast<const std::uint8_t*>(line.data()), line.size()});
                    if (line.find_first_not_of(" \t\r\n\v\f") == line.npos)
                    {
                        continue;
                    }
                    try
                    {
                        auto value = parse_json(line);
                        require(value.is_object(), "record must be an object");
                        return value;
                    }
                    catch (const std::exception& error)
                    {
                        throw std::runtime_error("line " + std::to_string(m_line) + ": " + error.what());
                    }
                }
            }

            std::filesystem::path m_path;
            std::ifstream m_stream;
            s_file_digest m_digest;
            c_sha256 m_sha;
            t_json m_header;
            std::uint64_t m_count{}, m_bytes{}, m_line{};
        };

        std::string display(const t_json& value)
        {
            if (value.is_boolean())
            {
                return json_boolean(value) ? "True" : "False";
            }
            if (value.is_string())
            {
                return "'" + json_text(value) + "'";
            }
            return value.dump();
        }

        std::string hex_word(const t_json& value)
        {
            auto number = json_unsigned(value);
            std::string result = "0x00000000";
            constexpr std::string_view digits = "0123456789abcdef";
            for (std::size_t i = result.size(); i > 2; --i)
            {
                result[i - 1] = digits[static_cast<std::size_t>(number & 15u)];
                number >>= 4;
            }
            return result;
        }

        void add_difference(s_vu0_trace_comparison& result, std::string message)
        {
            ++result.mismatch_count;
            if (result.mismatches.size() < max_messages)
            {
                result.mismatches.push_back(std::move(message));
            }
        }

        void compare_step(s_vu0_trace_comparison& result, const t_json& left, const t_json& right,
            std::uint64_t index)
        {
            const auto prefix = "step " + std::to_string(index) + " ";
            for (const auto* field : instruction_fields)
            {
                const auto& a = left.at(field);
                const auto& b = right.at(field);
                if (a != b)
                {
                    add_difference(result, prefix + "instruction " + field + ": " + display(a) + " != " + display(b));
                }
            }
            for (const auto* field : state_fields)
            {
                const auto& a = left.at("state").at(field);
                const auto& b = right.at("state").at(field);
                const std::string_view name(field);
                if (a == b || (name == "m_bit" && m_bit_value(a) == m_bit_value(b)))
                {
                    continue;
                }
                if (name == "vi" || name == "vf")
                {
                    for (std::size_t reg = 0; reg < 32; ++reg)
                    {
                        if (name == "vi")
                        {
                            if (a[reg] != b[reg])
                            {
                                add_difference(result, prefix + "VI" + std::to_string(reg) + ": " +
                                    hex_word(a[reg]) + " != " + hex_word(b[reg]));
                            }
                        }
                        else
                        {
                            for (std::size_t lane = 0; lane < 4; ++lane)
                            {
                                if (a[reg][lane] != b[reg][lane])
                                {
                                    add_difference(result, prefix + "VF" + std::to_string(reg) + "." +
                                        "xyzw"[lane] + ": " + hex_word(a[reg][lane]) + " != " + hex_word(b[reg][lane]));
                                }
                            }
                        }
                    }
                }
                else
                {
                    add_difference(result, prefix + field + ": " + display(a) + " != " + display(b));
                }
            }
        }
    }

    s_vu0_trace_comparison compare_vu0_traces(const std::filesystem::path& reference,
        const std::filesystem::path& candidate)
    {
        c_trace_reader left(reference), right(candidate);
        s_vu0_trace_comparison result;
        for (std::uint64_t index = 0;; ++index)
        {
            const auto a = left.next();
            const auto b = right.next();
            if (!a && !b)
            {
                break;
            }
            if (a && b)
            {
                compare_step(result, *a, *b, index);
            }
        }
        left.verify();
        right.verify();
        require(left.header().at("program_sha256") == right.header().at("program_sha256"),
            "header mismatch: program_sha256");
        require(initial_identity(left.header().at("initial_state")) ==
            initial_identity(right.header().at("initial_state")), "header mismatch: initial_state");
        if (left.count() != right.count())
        {
            // Preserve the independent comparator's length-mismatch precedence.
            result = {};
            add_difference(result, "step count differs: " + path_text(reference) + "=" +
                std::to_string(left.count()) + ", " + path_text(candidate) + "=" + std::to_string(right.count()));
        }
        return result;
    }
}
