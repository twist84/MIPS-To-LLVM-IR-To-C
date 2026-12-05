#include "ps2_backend/json.h"

#include <charconv>
#include <stdexcept>
#include <utility>

namespace ps2_backend
{
    namespace
    {
        [[noreturn]] void invalid()
        {
            throw std::runtime_error("invalid JSON or unexpected JSON type");
        }

        template <typename T>
        const T& as(const s_json& value)
        {
            const auto* item = std::get_if<T>(&value.value);
            if (item == nullptr)
            {
                invalid();
            }
            return *item;
        }

        void append_utf8(std::string& result, std::uint32_t code)
        {
            if (code > 0x10ffff || (code >= 0xd800 && code <= 0xdfff))
            {
                invalid();
            }
            if (code < 0x80)
            {
                result.push_back(static_cast<char>(code));
            }
            else
            {
                const unsigned count = code < 0x800 ? 2u : code < 0x10000 ? 3u : 4u;
                const unsigned prefix = count == 2 ? 0xc0u : count == 3 ? 0xe0u : 0xf0u;
                result.push_back(static_cast<char>(prefix | (code >> (6 * (count - 1)))));
                for (unsigned i = count - 1; i > 0; --i)
                {
                    result.push_back(static_cast<char>(0x80u | ((code >> (6 * (i - 1))) & 0x3fu)));
                }
            }
        }

        class c_parser
        {
        public:
            explicit c_parser(std::string_view text) : m_text(text)
            {
                if (text.size() > 256u * 1024u * 1024u)
                {
                    invalid();
                }
            }

            s_json parse()
            {
                auto result = parse_value(0);
                space();
                if (!m_text.empty())
                {
                    invalid();
                }
                return result;
            }

        private:
            void space()
            {
                const auto first = m_text.find_first_not_of(" \r\n\t");
                m_text.remove_prefix(first == m_text.npos ? m_text.size() : first);
            }

            bool take(char ch)
            {
                space();
                if (m_text.empty() || m_text.front() != ch)
                {
                    return false;
                }
                m_text.remove_prefix(1);
                return true;
            }

            char next()
            {
                if (m_text.empty())
                {
                    invalid();
                }
                const char ch = m_text.front();
                m_text.remove_prefix(1);
                return ch;
            }

            std::uint32_t hex4()
            {
                if (m_text.size() < 4)
                {
                    invalid();
                }
                std::uint32_t code{};
                const auto end = m_text.data() + 4;
                const auto parsed = std::from_chars(m_text.data(), end, code, 16);
                if (parsed.ec != std::errc{} || parsed.ptr != end)
                {
                    invalid();
                }
                m_text.remove_prefix(4);
                return code;
            }

            std::string string()
            {
                if (!take('"'))
                {
                    invalid();
                }
                std::string result;
                for (;;)
                {
                    const auto ch = static_cast<unsigned char>(next());
                    if (ch == '"')
                    {
                        return result;
                    }
                    if (ch < 0x20)
                    {
                        invalid();
                    }
                    if (ch == '\\')
                    {
                        switch (next())
                        {
                            case '"': result.push_back('"'); break;
                            case '\\': result.push_back('\\'); break;
                            case '/': result.push_back('/'); break;
                            case 'b': result.push_back('\b'); break;
                            case 'f': result.push_back('\f'); break;
                            case 'n': result.push_back('\n'); break;
                            case 'r': result.push_back('\r'); break;
                            case 't': result.push_back('\t'); break;
                            case 'u':
                            {
                                auto code = hex4();
                                if (code >= 0xd800 && code <= 0xdbff)
                                {
                                    if (next() != '\\' || next() != 'u')
                                    {
                                        invalid();
                                    }
                                    const auto low = hex4();
                                    if (low < 0xdc00 || low > 0xdfff)
                                    {
                                        invalid();
                                    }
                                    code = 0x10000 + ((code - 0xd800) << 10) + low - 0xdc00;
                                }
                                append_utf8(result, code);
                                break;
                            }
                            default: invalid();
                        }
                    }
                    else if (ch < 0x80)
                    {
                        result.push_back(static_cast<char>(ch));
                    }
                    else
                    {
                        const unsigned count = ch >= 0xc2 && ch <= 0xdf ? 2u :
                            ch >= 0xe0 && ch <= 0xef ? 3u : ch >= 0xf0 && ch <= 0xf4 ? 4u : 0u;
                        if (count == 0)
                        {
                            invalid();
                        }
                        std::uint32_t code = ch & (0x7fu >> count);
                        for (unsigned i = 1; i < count; ++i)
                        {
                            const auto byte = static_cast<unsigned char>(next());
                            if ((byte & 0xc0u) != 0x80u)
                            {
                                invalid();
                            }
                            code = (code << 6) | (byte & 0x3fu);
                        }
                        if ((count == 3 && code < 0x800) || (count == 4 && code < 0x10000))
                        {
                            invalid();
                        }
                        append_utf8(result, code);
                    }
                }
            }

            static bool digit(char ch)
            {
                return ch >= '0' && ch <= '9';
            }

            void digits(std::size_t& i)
            {
                const auto start = i;
                for (; i < m_text.size() && digit(m_text[i]); ++i)
                {
                }
                if (start == i)
                {
                    invalid();
                }
            }

            s_json number()
            {
                std::size_t i = m_text.front() == '-' ? 1u : 0u;
                if (i == m_text.size())
                {
                    invalid();
                }
                if (m_text[i] == '0')
                {
                    ++i;
                }
                else
                {
                    digits(i);
                }
                if (i < m_text.size() && m_text[i] == '.')
                {
                    ++i;
                    digits(i);
                }
                if (i < m_text.size() && (m_text[i] == 'e' || m_text[i] == 'E'))
                {
                    ++i;
                    if (i < m_text.size() && (m_text[i] == '+' || m_text[i] == '-'))
                    {
                        ++i;
                    }
                    digits(i);
                }
                s_json result{s_json_number{std::string(m_text.substr(0, i))}};
                m_text.remove_prefix(i);
                return result;
            }

            s_json parse_value(unsigned depth)
            {
                space();
                if (depth > 128 || m_text.empty())
                {
                    invalid();
                }
                if (m_text.front() == '"')
                {
                    return {string()};
                }
                if (take('{'))
                {
                    s_json::t_object object;
                    if (!take('}'))
                    {
                        do
                        {
                            auto key = string();
                            if (!take(':'))
                            {
                                invalid();
                            }
                            auto value = parse_value(depth + 1);
                            if (!object.emplace(std::move(key), std::move(value)).second)
                            {
                                invalid();
                            }
                        } while (take(','));
                        if (!take('}'))
                        {
                            invalid();
                        }
                    }
                    return {std::move(object)};
                }
                if (take('['))
                {
                    s_json::t_array array;
                    if (!take(']'))
                    {
                        do
                        {
                            array.push_back(parse_value(depth + 1));
                        } while (take(','));
                        if (!take(']'))
                        {
                            invalid();
                        }
                    }
                    return {std::move(array)};
                }
                if (m_text.starts_with("null"))
                {
                    m_text.remove_prefix(4);
                    return {nullptr};
                }
                if (m_text.starts_with("true"))
                {
                    m_text.remove_prefix(4);
                    return {true};
                }
                if (m_text.starts_with("false"))
                {
                    m_text.remove_prefix(5);
                    return {false};
                }
                return number();
            }

            std::string_view m_text;
        };
    }

    const s_json::t_object& s_json::object() const { return as<t_object>(*this); }
    const s_json::t_array& s_json::array() const { return as<t_array>(*this); }
    const std::string& s_json::string() const { return as<std::string>(*this); }
    bool s_json::boolean() const { return as<bool>(*this); }

    std::uint64_t s_json::unsigned_number() const
    {
        const auto& text = as<s_json_number>(*this).text;
        std::uint64_t number{};
        const auto parsed = std::from_chars(text.data(), text.data() + text.size(), number);
        if (parsed.ec != std::errc{} || parsed.ptr != text.data() + text.size())
        {
            invalid();
        }
        return number;
    }

    const s_json& s_json::at(std::string_view key) const
    {
        const auto& items = object();
        const auto found = items.find(std::string(key));
        if (found == items.end())
        {
            invalid();
        }
        return found->second;
    }

    namespace
    {
        void append_hex4(std::string& result, std::uint32_t code)
        {
            constexpr char digits[] = "0123456789abcdef";
            result += "\\u";
            for (int shift = 12; shift >= 0; shift -= 4)
            {
                result.push_back(digits[(code >> shift) & 15u]);
            }
        }

        void quote_ascii(std::string& result, std::string_view text)
        {
            result.push_back('"');
            for (std::size_t i = 0; i < text.size();)
            {
                const auto ch = static_cast<unsigned char>(text[i++]);
                switch (ch)
                {
                    case '"': result += "\\\""; break;
                    case '\\': result += "\\\\"; break;
                    case '\b': result += "\\b"; break;
                    case '\f': result += "\\f"; break;
                    case '\n': result += "\\n"; break;
                    case '\r': result += "\\r"; break;
                    case '\t': result += "\\t"; break;
                    default:
                    {
                        if (ch >= 0x20 && ch < 0x7f)
                        {
                            result.push_back(static_cast<char>(ch));
                        }
                        else if (ch < 0x80)
                        {
                            append_hex4(result, ch);
                        }
                        else
                        {
                            const unsigned count = ch >= 0xc2 && ch <= 0xdf ? 2u :
                                ch >= 0xe0 && ch <= 0xef ? 3u : ch >= 0xf0 && ch <= 0xf4 ? 4u : 0u;
                            if (count == 0 || count - 1 > text.size() - i)
                            {
                                invalid();
                            }
                            std::uint32_t code = ch & (0x7fu >> count);
                            for (unsigned j = 1; j < count; ++j)
                            {
                                const auto byte = static_cast<unsigned char>(text[i++]);
                                if ((byte & 0xc0u) != 0x80u)
                                {
                                    invalid();
                                }
                                code = (code << 6) | (byte & 0x3fu);
                            }
                            if ((count == 3 && code < 0x800) || (count == 4 && code < 0x10000) ||
                                (code >= 0xd800 && code <= 0xdfff) || code > 0x10ffff)
                            {
                                invalid();
                            }
                            if (code <= 0xffff)
                            {
                                append_hex4(result, code);
                            }
                            else
                            {
                                code -= 0x10000;
                                append_hex4(result, 0xd800u | (code >> 10));
                                append_hex4(result, 0xdc00u | (code & 0x3ffu));
                            }
                        }
                        break;
                    }
                }
            }
            result.push_back('"');
        }

        void canonical(std::string& result, const s_json& value, unsigned depth)
        {
            if (depth > 128)
            {
                invalid();
            }
            if (std::holds_alternative<std::nullptr_t>(value.value))
            {
                result += "null";
            }
            else if (const auto* flag = std::get_if<bool>(&value.value))
            {
                result += *flag ? "true" : "false";
            }
            else if (const auto* number = std::get_if<s_json_number>(&value.value))
            {
                const auto& text = number->text;
                if (text.empty() || text.find_first_of(".eE") != text.npos)
                {
                    throw std::runtime_error("non-integer receipt identity");
                }
                result += text == "-0" ? "0" : text;
            }
            else if (const auto* text = std::get_if<std::string>(&value.value))
            {
                quote_ascii(result, *text);
            }
            else if (const auto* array = std::get_if<s_json::t_array>(&value.value))
            {
                result.push_back('[');
                bool first = true;
                for (const auto& item : *array)
                {
                    if (!first)
                    {
                        result.push_back(',');
                    }
                    first = false;
                    canonical(result, item, depth + 1);
                }
                result.push_back(']');
            }
            else
            {
                result.push_back('{');
                bool first = true;
                for (const auto& [key, item] : value.object())
                {
                    if (!first)
                    {
                        result.push_back(',');
                    }
                    first = false;
                    quote_ascii(result, key);
                    result.push_back(':');
                    canonical(result, item, depth + 1);
                }
                result.push_back('}');
            }
        }
    }

    std::string canonical_json(const s_json& value)
    {
        std::string result;
        canonical(result, value, 0);
        return result;
    }

    s_json parse_json(std::string_view text)
    {
        return c_parser(text).parse();
    }
}
