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
        std::cout << "private backend utility checks passed\n";
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
