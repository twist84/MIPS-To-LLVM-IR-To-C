#include <ee_reference/reference.hpp>
#include <ee_reference/version.hpp>

#include <cstdint>
#include <iostream>

namespace
{
namespace reference = ee_reference;

static_assert(reference::version_major == 0);
static_assert(reference::version_minor == 1);
static_assert(reference::version_patch == 0);
static_assert(reference::interface_version == 1);
static_assert(reference::interchange_version == 1);
static_assert(reference::schema_version == 1);

bool check_contract()
{
    // Smoke tests of the independent package, not production parity.
    const auto scalar = reference::decode_ee(0x03e00008u);
    const auto cop2 = reference::decode_ee(0x4a000000u);
    const auto pair = reference::decode_vu_pair(0xffffffffu, 0x80000000u);
    return scalar.instruction != nullptr &&
           scalar.instruction->domain == reference::e_domain::r5900 &&
           scalar.instruction->name == "jr" &&
           scalar.status == reference::e_selector_status::recognized &&
           cop2.instruction != nullptr &&
           cop2.instruction->domain == reference::e_domain::cop2_macro &&
           cop2.instruction->name == "vaddx" &&
           pair.lower.status == reference::e_selector_status::literal &&
           pair.lower.raw == 0xffffffffu &&
           pair.lower.instruction == nullptr &&
           pair.control_bits == 16u &&
           reference::sign_extend(0xffffu, 16u) == -1;
}
}

int main()
{
    const bool passed = check_contract();
    if (passed)
    {
        std::cout << "Reference contract PASS: package=" << reference::version_string
                  << " interface=" << reference::interface_version
                  << " interchange=" << reference::interchange_version
                  << " schema=" << reference::schema_version
                  << " expected_revision=" << EE_REFERENCE_EXPECTED_REVISION << '\n';
    }
    else
    {
        std::cerr << "Reference contract smoke test failed\n";
    }

    return passed ? 0 : 1;
}
