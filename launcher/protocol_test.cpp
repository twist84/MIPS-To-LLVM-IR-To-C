#include "protocol.h"
#include "settings.h"

#include <iostream>

int main()
{
    using namespace launcher;
    const std::string key = std::string(64, 'a') + ":" + std::string(64, 'b');
    const std::string header = "MIPS_PATCH_CATALOGUE_V1\n" + key + "\n";
    const std::string row = "54657374\tmixed\t198\t21:9\t414243\n";
    std::istringstream valid(header + row + "END\n");
    const auto catalogue = parse_catalogue(valid);
    if (!catalogue || catalogue->key != key || catalogue->groups.size() != 1 ||
        catalogue->groups[0].name != "Test" || catalogue->groups[0].writes != 198 ||
        catalogue->groups[0].description != "ABC" ||
        quote_argument(L"") != L"\"\"" ||
        quote_argument(L"a b") != L"\"a b\"" ||
        quote_argument(L"a\\") != L"\"a\\\\\"" ||
        quote_argument(L"a\"b") != L"\"a\\\"b\"")
    {
        std::cerr << "Valid catalogue or argument quoting failed\n";
        return 1;
    }
    for (const auto& bad : {header + row, header + row + row + "END\n",
                            header + "00\tmixed\t1\t4:3\t\nEND\n",
                            header + row + "END\nextra\n"})
    {
        std::istringstream input(bad);
        if (parse_catalogue(input))
        {
            std::cerr << "Malformed catalogue accepted\n";
            return 1;
        }
    }
    const t_settings saved{{"disc", "C:\\Games\\Test"}, {"scale", "4"}, {"empty", ""}};
    std::stringstream settings;
    write_settings(settings, saved);
    const auto restored = read_settings(settings);
    if (!restored || *restored != saved ||
        bounded_setting(*restored, "scale", 1, 1, 4) != 4 ||
        bounded_setting(*restored, "scale", 1, 1, 3) != 1)
    {
        return 1;
    }
    std::istringstream duplicate("MIPS_LAUNCHER_SETTINGS_V1\nscale\t34\nscale\t31\nEND\n");
    if (read_settings(duplicate))
    {
        return 1;
    }
    return 0;
}
