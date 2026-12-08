#include "../src/cli_parse_detail.h"
#include "../src/standalone_cli_detail.h"
#include "../src/backend_digest_detail.h"
#include "../src/backend_filesystem_detail.h"
#include "../src/backend_path_detail.h"
#include "../src/backend_text_detail.h"

#include <array>
#include <cstdint>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>

namespace
{
    void require(bool condition, const char* message)
    {
        if (!condition)
        {
            throw std::runtime_error(message);
        }
    }

    std::string reference_bytes(std::u8string_view value)
    {
        return std::string(value.begin(), value.end());
    }

    void test_paths()
    {
        using namespace ps2_backend::backend_detail;
        constexpr std::array<std::u8string_view, 7> inputs{
            u8"", u8"relative/file.ll", u8"folder//file.ll",
            u8"folder\\file.ll", u8"folder/\u00e9-\u65e5-\U0001f642.ll",
            u8"./folder/../file.ll", std::u8string_view(u8"a\0b", 3)};
        for (const auto input : inputs)
        {
            const auto expected = std::filesystem::path(std::u8string(input));
            const auto raw = reference_bytes(input);
            const auto padded = std::string("prefix") + raw + "suffix";
            const auto view = std::string_view(padded).substr(6, raw.size());
            const auto decoded = path_from_utf8(view);
            require(decoded.native() == expected.native(), "UTF-8 decoding changed native spelling");
            require(native_path_utf8(decoded) == reference_bytes(expected.u8string()),
                "native UTF-8 encoding differs");
            require(generic_path_utf8(decoded) == reference_bytes(expected.generic_u8string()),
                "generic UTF-8 encoding differs");
            auto preferred = expected;
            preferred.make_preferred();
            require(preferred_path_utf8(decoded) == reference_bytes(preferred.u8string()),
                "preferred UTF-8 encoding differs");
            require(decoded.native() == expected.native(), "preferred conversion mutated caller path");
        }
        require(path_from_utf8({}).empty(), "default empty view changed path decoding");
    }

    void test_filesystem()
    {
        using namespace ps2_backend::backend_detail;
        const std::filesystem::path parent = "folder/cache";
        require(lexical_path_contains(parent, parent), "lexical equality refused");
        require(lexical_path_contains(parent, parent / "nested/file.ll"), "lexical descendant refused");
        require(!lexical_path_contains(parent, "folder/cache-other/file.ll"), "sibling prefix admitted");
        require(!lexical_path_contains(parent, "folder"), "lexical ancestor admitted");
        require(!lexical_path_contains(parent, std::filesystem::current_path()),
            "absolute and relative paths conflated");
        require(path_exists_or_symlink(std::filesystem::current_path()), "existing directory refused");
    }

    void test_digest()
    {
        using ps2_backend::backend_detail::sha256_bytes;
        using ps2_backend::backend_detail::sha256_text;
        require(sha256_text({}) ==
            "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855",
            "empty text digest differs");
        require(sha256_text(std::string_view("prefixabcsuffix").substr(6, 3)) ==
            "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad",
            "bounded text digest differs");
        constexpr std::array<std::uint8_t, 5> binary{0, 127, 128, 255, 0};
        constexpr std::string_view expected =
            "afa4f7c60e60038f4086aaf46b6a89a13f363d7326dba29fb9505ef8789164f6";
        require(sha256_bytes(binary) == expected, "binary digest differs");
        require(sha256_text(std::string_view(reinterpret_cast<const char*>(binary.data()),
            binary.size())) == expected, "binary text digest differs");
    }

    void test_cli_parsing()
    {
        using ps2_backend::cli_parse_detail::parse_decimal;
        using ps2_backend::cli_parse_detail::parse_pc;
        require(parse_decimal("0", "decimal refused") == 0, "zero decimal refused");
        require(parse_decimal("00042", "decimal refused") == 42, "leading zero refused");
        require(parse_decimal("18446744073709551615", "decimal refused") == 0xffffffffffffffffull,
            "maximum decimal refused");
        require(parse_pc("4294967295", "PC refused") == 0xffffffffu, "maximum decimal PC refused");
        require(parse_pc("0xFFFFFFFF", "PC refused") == 0xffffffffu, "maximum hexadecimal PC refused");
        require(parse_pc("0X2a", "PC refused") == 42, "uppercase prefix refused");
        require(parse_pc("00042", "PC refused") == 42, "leading zeros changed PC base");

        const auto reject = [](auto parser, std::string_view text, const char* message)
        {
            bool refused = false;
            try
            {
                (void)parser(text, message);
            }
            catch (const std::runtime_error& error)
            {
                require(std::string_view(error.what()) == message, "numeric refusal message changed");
                refused = true;
            }
            require(refused, "invalid numeric argument admitted");
        };
        for (const auto value : {"", "-1", "+1", " 1", "1 ", "1x", "0x", "0x1",
            "18446744073709551616"})
        {
            reject(parse_decimal, value, "decimal refused");
        }
        for (const auto value : {"", "-1", "+1", " 1", "1 ", "1x", "0x", "0xg",
            "4294967296", "0x100000000"})
        {
            reject(parse_pc, value, "PC refused");
        }
        reject(parse_decimal, std::string_view("1\0" "2", 3), "decimal refused");
        reject(parse_pc, std::string_view("1\0" "2", 3), "PC refused");

        using namespace ps2_backend::standalone_cli_detail;
        auto ignored = std::filesystem::path("ignored").native();
        auto spaced = std::filesystem::path("a b").native();
        auto empty = std::filesystem::path("").native();
        auto unicode = std::filesystem::path(u8"\u00e9-\u65e5").native();
        t_cli_char* arguments[]{ignored.data(), spaced.data(), empty.data(), unicode.data()};
        const auto list = argument_list(4, arguments, 1);
        require(list.size() == 3 && list[0] == "a b" && list[1].empty() &&
            list[2] == reference_bytes(u8"\u00e9-\u65e5"), "argument list changed");
        require(argument_list(4, arguments, 4).empty(), "empty argument list changed");
    }

    void test_trim()
    {
        using ps2_backend::backend_detail::trim_ascii;
        require(trim_ascii({}).empty(), "empty trim differs");
        require(trim_ascii(" \t\r\n\v\f").data() == nullptr, "all-whitespace trim differs");
        constexpr std::string_view padded = " \t\r\n\v\fvalue \t\r\n\v\f";
        const auto trimmed = trim_ascii(padded);
        require(trimmed == "value" && trimmed.data() == padded.data() + 6,
            "ASCII trim changed view or content");
        require(trim_ascii(" \x1c\x1d\x1e\x1f ") == "\x1c\x1d\x1e\x1f",
            "trim widened to boot-parser control characters");
        require(trim_ascii(" \xc2\xa0 ") == "\xc2\xa0", "trim widened to Unicode whitespace");
        require(trim_ascii(std::string_view(" \0x \t", 5)) == std::string_view("\0x", 2),
            "trim removed embedded zero");
        require(trim_ascii(" a b ") == "a b", "trim removed internal whitespace");
    }
}

int main()
{
    try
    {
        test_paths();
        test_trim();
        test_filesystem();
        test_digest();
        test_cli_parsing();
        std::cout << "private backend utility checks passed\n";
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
