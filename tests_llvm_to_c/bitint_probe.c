#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

typedef unsigned _BitInt(128) t_u128;
static_assert(sizeof(t_u128) == 16, "unexpected i128 storage size");

void reference_i128(void *, const void *, const void *);

static void candidate(void *out, const void *left, const void *right)
{
    t_u128 a, b;
    memcpy(&a, left, sizeof(a));
    memcpy(&b, right, sizeof(b));
    const t_u128 sign = (t_u128)1 << 127;
    const t_u128 all = ~(t_u128)0;
    const t_u128 sar = (a >> 65) | ((a & sign) ? (all ^ (all >> 65)) : 0);
    const uint64_t low = (uint64_t)b;
    const t_u128 extended = (low & (UINT64_C(1) << 63))
        ? ((t_u128)low | (all << 64)) : (t_u128)low;
    const t_u128 chosen = ((a ^ sign) < (b ^ sign)) ? extended : (t_u128)low;
    t_u128 result = (a + b) ^ (a * b) ^ (a >> 65) ^ sar ^ chosen ^ sign;
    memcpy(out, &result, sizeof(result));
}

int main(void)
{
    const t_u128 values[] = {
        0, 1, 2, (t_u128)1 << 63, (t_u128)1 << 64,
        (t_u128)1 << 127, ~(t_u128)0,
        ((t_u128)UINT64_C(0x0123456789abcdef) << 64) |
            UINT64_C(0xfedcba9876543210)
    };
    for (size_t i = 0; i < sizeof(values)/sizeof(values[0]); ++i)
    {
        for (size_t j = 0; j < sizeof(values)/sizeof(values[0]); ++j)
        {
            unsigned char a[17], b[17], expected[17], actual[17];
            memcpy(a + 1, &values[i], 16);
            memcpy(b + 1, &values[j], 16);
            reference_i128(expected + 1, a + 1, b + 1);
            candidate(actual + 1, a + 1, b + 1);
            if (memcmp(expected + 1, actual + 1, 16) != 0)
            {
                return 1;
            }
        }
    }
    printf("C23 _BitInt(128): size=%zu align=%zu; 64 cases passed\n",
           sizeof(t_u128), alignof(t_u128));
    return 0;
}
