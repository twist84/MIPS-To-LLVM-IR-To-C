#include <cstddef>
#include <cstdint>

// Standalone test linkage for the production iop_recomp CLI. The runtime
// hash is FNV-1a 64; the full c_cpu implementation is not needed by the tool.
namespace iop
{
uint64_t iop_aot_hash(const uint8_t* bytes, size_t size)
{
    uint64_t hash = UINT64_C(14695981039346656037);
    for (size_t i = 0; i < size; ++i)
    {
        hash = (hash ^ bytes[i]) * UINT64_C(1099511628211);
    }
    return hash;
}
}
