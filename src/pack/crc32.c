/* The CRC-32 of a ZIP archive. */
#include "crc32.h"

/* The checksum of a byte is the sum of the checksums of its bits, so each table is spelled as the
 * values of its eight single bits and the compiler works out the rest. */
#define ENTRY(i, b0, b1, b2, b3, b4, b5, b6, b7)                                                   \
    ((((i) & 1u) * (b0)) ^ (((i) >> 1u & 1u) * (b1)) ^ (((i) >> 2u & 1u) * (b2)) ^                 \
     (((i) >> 3u & 1u) * (b3)) ^ (((i) >> 4u & 1u) * (b4)) ^ (((i) >> 5u & 1u) * (b5)) ^           \
     (((i) >> 6u & 1u) * (b6)) ^ (((i) >> 7u) * (b7)))
#define BY4(i, ...)                                                                                \
    ENTRY(i, __VA_ARGS__), ENTRY((i) + 1u, __VA_ARGS__), ENTRY((i) + 2u, __VA_ARGS__),             \
        ENTRY((i) + 3u, __VA_ARGS__)
#define BY16(i, ...)                                                                               \
    BY4(i, __VA_ARGS__), BY4((i) + 4u, __VA_ARGS__), BY4((i) + 8u, __VA_ARGS__),                   \
        BY4((i) + 12u, __VA_ARGS__)
#define BY64(i, ...)                                                                               \
    BY16(i, __VA_ARGS__), BY16((i) + 16u, __VA_ARGS__), BY16((i) + 32u, __VA_ARGS__),              \
        BY16((i) + 48u, __VA_ARGS__)
#define TABLE(...)                                                                                 \
    {BY64(0u, __VA_ARGS__), BY64(64u, __VA_ARGS__), BY64(128u, __VA_ARGS__),                       \
     BY64(192u, __VA_ARGS__)}

/* Table k is for a byte with k more bytes behind it in the step. */
static const uint32_t TABLES[8][256] = {
    TABLE(0x77073096u, 0xee0e612cu, 0x076dc419u, 0x0edb8832u, 0x1db71064u, 0x3b6e20c8u, 0x76dc4190u,
          0xedb88320u),
    TABLE(0x191b3141u, 0x32366282u, 0x646cc504u, 0xc8d98a08u, 0x4ac21251u, 0x958424a2u, 0xf0794f05u,
          0x3b83984bu),
    TABLE(0x01c26a37u, 0x0384d46eu, 0x0709a8dcu, 0x0e1351b8u, 0x1c26a370u, 0x384d46e0u, 0x709a8dc0u,
          0xe1351b80u),
    TABLE(0xb8bc6765u, 0xaa09c88bu, 0x8f629757u, 0xc5b428efu, 0x5019579fu, 0xa032af3eu, 0x9b14583du,
          0xed59b63bu),
    TABLE(0x3d6029b0u, 0x7ac05360u, 0xf580a6c0u, 0x30704bc1u, 0x60e09782u, 0xc1c12f04u, 0x58f35849u,
          0xb1e6b092u),
    TABLE(0xcb5cd3a5u, 0x4dc8a10bu, 0x9b914216u, 0xec53826du, 0x03d6029bu, 0x07ac0536u, 0x0f580a6cu,
          0x1eb014d8u),
    TABLE(0xa6770bb4u, 0x979f1129u, 0xf44f2413u, 0x33ef4e67u, 0x67de9cceu, 0xcfbd399cu, 0x440b7579u,
          0x8816eaf2u),
    TABLE(0xccaa009eu, 0x4225077du, 0x844a0efau, 0xd3e51bb5u, 0x7cbb312bu, 0xf9766256u, 0x299dc2edu,
          0x533b85dau),
};

uint32_t motech_crc32(uint32_t sum, const uint8_t *bytes, size_t size) {
    sum = ~sum;
    for (; size >= 8; size -= 8, bytes += 8) {
        const uint32_t low = sum ^ ((uint32_t)bytes[0] | (uint32_t)bytes[1] << 8u |
                                    (uint32_t)bytes[2] << 16u | (uint32_t)bytes[3] << 24u);
        sum = TABLES[7][low & 0xffu] ^ TABLES[6][low >> 8u & 0xffu] ^
              TABLES[5][low >> 16u & 0xffu] ^ TABLES[4][low >> 24u] ^ TABLES[3][bytes[4]] ^
              TABLES[2][bytes[5]] ^ TABLES[1][bytes[6]] ^ TABLES[0][bytes[7]];
    }
    for (; size > 0; size--, bytes++) {
        sum = TABLES[0][(sum ^ *bytes) & 0xffu] ^ sum >> 8u;
    }
    return ~sum;
}
