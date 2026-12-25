#include "t.h"
#include "aw_crc8.h"

int main(void)
{
    uint8_t buf[64];

    CHECK_EQ(aw_crc8(0, (const uint8_t *)"123456789", 9), 0xF4);   /* the protocol draft's check value */
    CHECK_EQ(aw_crc8(0, buf, 0), 0);
    /* a frame followed by its own CRC always sums to zero */
    for (int t = 0; t < 100; t++) {
        size_t n = 1 + t_rand() % 60;
        for (size_t i = 0; i < n; i++) buf[i] = (uint8_t)t_rand();
        buf[n] = aw_crc8(0, buf, n);
        CHECK_EQ(aw_crc8(0, buf, n + 1), 0);
        buf[t_rand() % (n + 1)] ^= (uint8_t)(1u << (t_rand() % 8));
        CHECK(aw_crc8(0, buf, n + 1) != 0);                        /* any single-bit error is seen */
    }
    T_DONE("test_crc8");
}
