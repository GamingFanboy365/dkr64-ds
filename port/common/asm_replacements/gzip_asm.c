/* C version of game/src/hasm/gzip_asm.s: raw deflate, one block per call. gzip.c has the entry points and the table
 * builder.
 *
 * The compressed data may be at the end of the output buffer. No byte is read later than in the original, and nothing
 * is written ahead of the output position, so this works with the same margin. Up to 3 bytes are read past the end of
 * the compressed data.
 *
 * As in the original there is no protection against damaged data. */
#include "gzip.h"
#include "types.h"
#include "fastmath.h"

extern huft *gHuftTable;
extern u8 *gzip_inflate_input;
extern u8 *gzip_inflate_output;
extern u32 gzip_bit_buffer;
extern u32 gzip_num_bits;
extern s32 gHuftTablePos;

/* Values of huft.e other than a number of extra bits; anything above 16 is a second table with e - 16 index bits. */
#define END_OF_BLOCK 15
#define LITERAL 16

/* The order in which the lengths of the bit length codes are stored */
static const u8 sLengthOrder[19] = { 16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15 };

/* Match lengths and their extra bits */
static u16 sLengthBase[31] = {
    3,  4,  5,  6,  7,  8,  9,  10, 11,  13,  15,  17,  19,  23, 27, 31,
    35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258, 0,  0,
};
static u8 sLengthExtra[31] = {
    0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0, 99, 99,
};

/* Match distances and their extra bits */
static u16 sDistanceBase[30] = {
    1,   2,   3,   4,   5,   7,    9,    13,   17,   25,   33,   49,   65,    97,    129,
    193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577,
};
static u8 sDistanceExtra[30] = {
    0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13,
};

/* The bit buffer in local variables. NEED makes sure that it has at least 16 bits. */
#define BITS_BEGIN                     \
    u8 *in = gzip_inflate_input;       \
    u32 bits = gzip_bit_buffer;        \
    s32 numBits = gzip_num_bits;       \
    if ((uintptr_t) in & 1) {          \
        bits |= *in++ << numBits;      \
        numBits += 8;                  \
    }
#define NEED                                 \
    if (numBits < 16) {                      \
        bits |= *(u16 *) in << numBits;      \
        in += 2;                             \
        numBits += 16;                       \
    }
#define DROP(n)     \
    {               \
        bits >>= (n); \
        numBits -= (n); \
    }
/* Whole bytes go back, so that at most 7 bits stay. */
#define BITS_END                           \
    gzip_inflate_input = in - (numBits >> 3); \
    gzip_num_bits = numBits & 7;           \
    gzip_bit_buffer = bits & ((1 << (numBits & 7)) - 1);

/** Finds the entry for the next code and removes the code. Codes have up to 15 bits. */
#define DECODE(entry, table, tableBits)                         \
    entry = &(table)[bits & ((1 << (tableBits)) - 1)];          \
    while (entry->e > LITERAL) {                                \
        s32 more = entry->e - 16;                               \
        DROP(entry->b)                                          \
        entry = &entry->v.t[bits & ((1 << more) - 1)];          \
    }                                                           \
    DROP(entry->b)

/** Decodes literals and matches until the end of the block. */
PORT_HOT static void gzip_inflate_codes(huft *lengthTable, huft *distanceTable, s32 lengthBits, s32 distanceBits) {
    u8 *out = gzip_inflate_output;
    BITS_BEGIN

    while (TRUE) {
        huft *entry;
        s32 extra, length, distance;
        u8 *from;

        NEED
        DECODE(entry, lengthTable, lengthBits)
        extra = entry->e;
        if (port_likely(extra == LITERAL)) {
            *out++ = entry->v.n;
            continue;
        }
        if (extra == END_OF_BLOCK) {
            break;
        }
        length = entry->v.n;
        if (extra != 0) {
            NEED
            length += bits & ((1 << extra) - 1);
            DROP(extra)
        }

        NEED
        DECODE(entry, distanceTable, distanceBits)
        extra = entry->e;
        distance = entry->v.n;
        if (extra != 0) {
            NEED
            distance += bits & ((1 << extra) - 1);
            DROP(extra)
        }

        from = out - distance;
        if ((distance & 3) == 0 && length >= 12) {
            u32 *from32, *out32;

            while ((uintptr_t) out & 3) {
                *out++ = *from++;
                length--;
            }
            from32 = (u32 *) from;
            out32 = (u32 *) out;
            for (; length >= 4; length -= 4) {
                *out32++ = *from32++;
            }
            from = (u8 *) from32;
            out = (u8 *) out32;
        } else {
            for (; length >= 4; length -= 4) {
                out[0] = from[0];
                out[1] = from[1];
                out[2] = from[2];
                out[3] = from[3];
                out += 4;
                from += 4;
            }
        }
        for (; length > 0; length--) {
            *out++ = *from++;
        }
    }

    BITS_END
    gzip_inflate_output = out;
}

/** Uncompressed block: 16 bits of length, their complement, and bytes. */
static void gzip_inflate_stored(void) {
    u8 *in = gzip_inflate_input; // at most 7 bits are in the buffer, and those are skipped
    u8 *out = gzip_inflate_output;
    s32 length = in[0] | (in[1] << 8);

    for (in += 4; length > 0; length--) {
        *out++ = *in++;
    }
    gzip_inflate_input = in;
    gzip_inflate_output = out;
    gzip_num_bits = 0;
    gzip_bit_buffer = 0;
}

/** Block with the code lengths of the deflate specification. */
static void gzip_inflate_fixed(void) {
    u32 lengths[288];
    huft *lengthTable, *distanceTable;
    s32 lengthBits = 7, distanceBits = 5; // uninitialised in the original, which works with any value
    s32 i;

    for (i = 0; i < 288; i++) {
        lengths[i] = i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8;
    }
    gzip_huft_build(lengths, 288, 257, sLengthBase, (u16 *) sLengthExtra, &lengthTable, &lengthBits);
    for (i = 0; i < 30; i++) {
        lengths[i] = 5;
    }
    gzip_huft_build(lengths, 30, 0, sDistanceBase, (u16 *) sDistanceExtra, &distanceTable, &distanceBits);
    gzip_inflate_codes(lengthTable, distanceTable, lengthBits, distanceBits);
}

/** Block that starts with its own code lengths, which are compressed too. */
static void gzip_inflate_dynamic(void) {
    u32 lengths[288 + 32];
    huft *lengthTable, *distanceTable;
    s32 lengthBits = 7, distanceBits = 6;
    s32 numLengths, numDistances, numCodes, i;
    u32 last = 0;
    BITS_BEGIN

    NEED
    numLengths = (bits & 0x1F) + 257;
    numDistances = ((bits >> 5) & 0x1F) + 1;
    numCodes = ((bits >> 10) & 0xF) + 4;
    DROP(14)
    for (i = 0; i < 19; i++) {
        u32 length = 0;

        if (i < numCodes) {
            NEED
            length = bits & 7;
            DROP(3)
        }
        lengths[sLengthOrder[i]] = length;
    }
    gzip_huft_build(lengths, 19, 19, NULL, NULL, &lengthTable, &lengthBits);

    i = 0;
    while (i < numLengths + numDistances) {
        huft *entry;
        s32 code, repeat;

        NEED
        entry = &lengthTable[bits & ((1 << lengthBits) - 1)];
        DROP(entry->b)
        code = entry->v.n;
        if (code < 16) {
            lengths[i++] = last = code;
            continue;
        }
        NEED
        if (code == 16) { // the last length again
            repeat = 3 + (bits & 3);
            DROP(2)
        } else if (code == 17) {
            repeat = 3 + (bits & 7);
            DROP(3)
            last = 0;
        } else {
            repeat = 11 + (bits & 0x7F);
            DROP(7)
            last = 0;
        }
        while (repeat-- > 0) {
            lengths[i++] = last;
        }
    }
    BITS_END

    lengthBits = 9;
    gzip_huft_build(lengths, numLengths, 257, sLengthBase, (u16 *) sLengthExtra, &lengthTable, &lengthBits);
    gzip_huft_build(lengths + numLengths, numDistances, 0, sDistanceBase, (u16 *) sDistanceExtra, &distanceTable,
                    &distanceBits);
    gzip_inflate_codes(lengthTable, distanceTable, lengthBits, distanceBits);
}

/** Decompresses the next block. Returns 0 if it was the last one. */
s32 gzip_inflate_block(void) {
    s32 last, type;

    gHuftTablePos = 0;
    {
        BITS_BEGIN

        NEED
        last = bits & 1;
        type = (bits >> 1) & 3;
        DROP(3)
        BITS_END
    }
    if (type == 2) {
        gzip_inflate_dynamic();
    } else if (type == 1) {
        gzip_inflate_fixed();
    } else {
        gzip_inflate_stored();
    }
    return 1 - last;
}
