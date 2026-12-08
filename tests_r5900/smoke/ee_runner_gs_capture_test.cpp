#include "ee_runner_gs_capture.h"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace
{
std::string read_bytes(const char* path)
{
    std::ifstream input(path, std::ios::binary);
    return std::string{
        std::istreambuf_iterator<char>(input),
        std::istreambuf_iterator<char>()
    };
}
}

int main(int argc, char** argv)
{
    if (argc != 2)
    {
        return 2;
    }

    const char* path = argv[1];
    std::remove(path);
    const std::vector<uint32_t> pixels{
        0xaa332211u, 0xbb665544u, 0xcc998877u, 0xddccbbaau
    };
    using ee::runner_detail::write_gs_ppm;

    if (write_gs_ppm(nullptr, pixels, 2u, 2u) ||
        write_gs_ppm(path, pixels, 0u, 2u) ||
        write_gs_ppm(path, pixels, 2u, 0u) ||
        write_gs_ppm(path, pixels, 1u, 2u) ||
        write_gs_ppm(path, pixels, 0xffffffffu, 0xffffffffu) ||
        std::filesystem::exists(path))
    {
        std::fprintf(stderr, "Invalid PPM request accepted or created output\n");
        return 1;
    }

    const unsigned char rgb[] = {
        0x11u, 0x22u, 0x33u, 0x44u, 0x55u, 0x66u,
        0x77u, 0x88u, 0x99u, 0xaau, 0xbbu, 0xccu
    };
    std::string expected = "P6\n2 2\n255\n";
    expected.append(reinterpret_cast<const char*>(rgb), sizeof(rgb));

    if (!write_gs_ppm(path, pixels, 2u, 2u) ||
        read_bytes(path) != expected ||
        write_gs_ppm(path, pixels, 3u, 2u) ||
        read_bytes(path) != expected)
    {
        std::fprintf(stderr, "PPM bytes or invalid-request preservation differ\n");
        std::remove(path);
        return 1;
    }

    const std::string unavailable = std::string(path) + "/child.ppm";
    if (write_gs_ppm(unavailable.c_str(), pixels, 2u, 2u) ||
        read_bytes(path) != expected)
    {
        std::fprintf(stderr, "PPM open-failure handling differs\n");
        std::remove(path);
        return 1;
    }

    if (std::remove(path) != 0)
    {
        return 1;
    }
    std::puts("runner_gs_capture: PASS");
    return 0;
}
