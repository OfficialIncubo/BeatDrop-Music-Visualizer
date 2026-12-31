// A JPEG decoder that gives the same pixels as the Direct3D 9 path. See dx11jpeg.h.
//
// What is followed here, from libjpeg 6b as D3DX uses it:
//   - the fast integer inverse DCT (jidctfst.c), with its 8-bit constants and plain shifts
//   - "fancy" chroma upsampling for 2x1 and 2x2 (jdsample.c), plain repeating otherwise
//   - the YCbCr to RGB tables (jdcolor.c)
// Handled: 8-bit Huffman files, sequential and progressive, grey or three components,
// restart intervals. Everything else is left to the other decoder.
#include "dx11jpeg.h"
#include <cstring>

namespace
{
    const uint8_t kNatural[64 + 16] = {
        0, 1, 8, 16, 9, 2, 3, 10, 17, 24, 32, 25, 18, 11, 4, 5, 12, 19, 26, 33, 40, 48, 41, 34, 27, 20, 13, 6, 7, 14, 21, 28,
        35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23, 30, 37, 44, 51, 58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63,
        63, 63, 63, 63, 63, 63, 63, 63, 63, 63, 63, 63, 63, 63, 63, 63 }; // the tail catches a run past the end of a damaged block

    // libjpeg's scale factors for the AA&N inverse DCT, 14 bits.
    const int kAanScale[64] = {
        16384, 22725, 21407, 19266, 16384, 12873, 8867, 4520, 22725, 31521, 29692, 26722, 22725, 17855, 12299, 6270,
        21407, 29692, 27969, 25172, 21407, 16819, 11585, 5906, 19266, 26722, 25172, 22654, 19266, 15137, 10426, 5315,
        16384, 22725, 21407, 19266, 16384, 12873, 8867, 4520, 12873, 17855, 16819, 15137, 12873, 10114, 6967, 3552,
        8867, 12299, 11585, 10426, 8867, 6967, 4799, 2446, 4520, 6270, 5906, 5315, 4520, 3552, 2446, 1247 };

    struct Huffman
    {
        bool present = false;
        uint8_t fastLength[512];  // code length for the next 9 bits, 0 = longer than 9
        uint8_t fastValue[512];
        int maxCode[18];          // largest code of each length, -1 = none
        int valueOffset[17];
        uint8_t values[256];

        bool Build(const uint8_t* counts, const uint8_t* symbols, int total)
        {
            memset(fastLength, 0, sizeof(fastLength));
            memcpy(values, symbols, total);
            int code = 0, index = 0;
            for (int length = 1; length <= 16; length++)
            {
                valueOffset[length] = index - code;
                if (counts[length - 1])
                {
                    if (code + counts[length - 1] > (1 << length)) return false;
                    for (int n = 0; n < counts[length - 1]; n++, code++, index++)
                    {
                        if (length <= 9)
                        {
                            const int first = code << (9 - length);
                            for (int fill = 0; fill < (1 << (9 - length)); fill++)
                            {
                                fastLength[first + fill] = static_cast<uint8_t>(length);
                                fastValue[first + fill] = symbols[index];
                            }
                        }
                    }
                    maxCode[length] = code - 1;
                }
                else maxCode[length] = -1;
                code <<= 1;
            }
            maxCode[17] = 0x7FFFFFFF;
            present = true;
            return true;
        }
    };

    struct Component
    {
        int id = 0, h = 1, v = 1, quant = 0;
        int dcTable = 0, acTable = 0;
        int blocksWide = 0, blocksHigh = 0;   // stored, padded to whole MCUs
        int realWide = 0, realHigh = 0;       // blocks that hold picture
        int width = 0, height = 0;            // samples that hold picture
        int lastDc = 0;
        std::vector<int16_t> coefficients;
        std::vector<uint8_t> plane;           // realWide*8 by realHigh*8
        int8_t bitsKnown[64];                 // progressive: -1 = not seen, else the low bit still missing
    };

    struct Decoder
    {
        const uint8_t* data = nullptr;
        size_t size = 0, position = 0;
        uint32_t bitBuffer = 0;
        int bitCount = 0;
        bool hitMarker = false, failed = false;

        unsigned width = 0, height = 0;
        bool progressive = false, haveFrame = false;
        int componentCount = 0, hMax = 1, vMax = 1;
        Component components[3];
        uint16_t quant[4][64];
        bool quantPresent[4] = {};
        Huffman dc[4], ac[4];
        int restartInterval = 0;
        bool jfif = false, adobe = false;
        int adobeTransform = 0;
        unsigned eobRun = 0;

        // ---- bits -------------------------------------------------------------------
        void Fill()
        {
            while (bitCount <= 24)
            {
                uint32_t byte = 0;
                if (!hitMarker)
                {
                    if (position >= size) hitMarker = true;
                    else if (data[position] == 0xFF)
                    {
                        // A stuffed zero follows a data byte of FF; anything else is a marker.
                        if (position + 1 < size && data[position + 1] == 0) { byte = 0xFF; position += 2; }
                        else hitMarker = true;
                    }
                    else byte = data[position++];
                }
                // Past the end of the data libjpeg supplies zeros, and so does this.
                bitBuffer |= byte << (24 - bitCount);
                bitCount += 8;
            }
        }
        int Bits(int count)
        {
            if (!count) return 0;
            if (bitCount < count) Fill();
            const int value = static_cast<int>(bitBuffer >> (32 - count));
            bitBuffer <<= count;
            bitCount -= count;
            return value;
        }
        int Bit() { return Bits(1); }
        static int Extend(int value, int bits) { return value < (1 << (bits - 1)) ? value - (1 << bits) + 1 : value; }
        int Receive(int bits) { return bits ? Extend(Bits(bits), bits) : 0; }
        int Decode(const Huffman& table)
        {
            if (bitCount < 16) Fill();
            const int look = bitBuffer >> 23;
            if (table.fastLength[look])
            {
                bitBuffer <<= table.fastLength[look];
                bitCount -= table.fastLength[look];
                return table.fastValue[look];
            }
            int code = static_cast<int>(bitBuffer >> 22), length = 10;
            while (length <= 16 && code > table.maxCode[length])
            {
                length++;
                code = static_cast<int>(bitBuffer >> (32 - length));
            }
            if (length > 16) { failed = true; return 0; }
            bitBuffer <<= length;
            bitCount -= length;
            return table.values[(code + table.valueOffset[length]) & 0xFF];
        }
        void DropBits() { bitBuffer = 0; bitCount = 0; }

        // ---- headers ----------------------------------------------------------------
        static int Word(const uint8_t* at) { return (at[0] << 8) | at[1]; }

        bool ReadQuant(const uint8_t* at, int length)
        {
            while (length > 0)
            {
                const int precise = at[0] >> 4, index = at[0] & 15;
                const int bytes = 1 + (precise ? 128 : 64);
                if (index > 3 || precise > 1 || length < bytes) return false;
                for (int n = 0; n < 64; n++)
                    quant[index][kNatural[n]] = static_cast<uint16_t>(precise ? Word(at + 1 + n * 2) : at[1 + n]);
                quantPresent[index] = true;
                at += bytes;
                length -= bytes;
            }
            return true;
        }
        bool ReadHuffman(const uint8_t* at, int length)
        {
            while (length > 0)
            {
                if (length < 17) return false;
                const int kind = at[0] >> 4, index = at[0] & 15;
                int total = 0;
                for (int n = 0; n < 16; n++) total += at[1 + n];
                if (kind > 1 || index > 3 || total > 256 || length < 17 + total) return false;
                if (!(kind ? ac : dc)[index].Build(at + 1, at + 17, total)) return false;
                at += 17 + total;
                length -= 17 + total;
            }
            return true;
        }
        bool ReadFrame(const uint8_t* at, int length)
        {
            if (haveFrame || length < 6 || at[0] != 8) return false;
            height = Word(at + 1);
            width = Word(at + 3);
            componentCount = at[5];
            if (!width || !height || (componentCount != 1 && componentCount != 3) || length < 6 + componentCount * 3) return false;
            if (static_cast<uint64_t>(width) * height > 64u * 1024 * 1024) return false;
            for (int n = 0; n < componentCount; n++)
            {
                Component& c = components[n];
                c.id = at[6 + n * 3];
                c.h = at[7 + n * 3] >> 4;
                c.v = at[7 + n * 3] & 15;
                c.quant = at[8 + n * 3];
                if (c.h < 1 || c.h > 2 || c.v < 1 || c.v > 2 || c.quant > 3) return false;
                if (c.h > hMax) hMax = c.h;
                if (c.v > vMax) vMax = c.v;
                memset(c.bitsKnown, -1, sizeof(c.bitsKnown));
            }
            const int mcusWide = (width + 8 * hMax - 1) / (8 * hMax), mcusHigh = (height + 8 * vMax - 1) / (8 * vMax);
            for (int n = 0; n < componentCount; n++)
            {
                Component& c = components[n];
                c.width = (width * c.h + hMax - 1) / hMax;
                c.height = (height * c.v + vMax - 1) / vMax;
                c.realWide = (c.width + 7) / 8;
                c.realHigh = (c.height + 7) / 8;
                c.blocksWide = mcusWide * c.h;
                c.blocksHigh = mcusHigh * c.v;
                c.coefficients.assign(static_cast<size_t>(c.blocksWide) * c.blocksHigh * 64, 0);
            }
            haveFrame = true;
            return true;
        }

        // ---- one block --------------------------------------------------------------
        void SequentialBlock(Component& c, int16_t* block)
        {
            const int bits = Decode(dc[c.dcTable]);
            c.lastDc += bits ? Receive(bits & 15) : 0;
            block[0] = static_cast<int16_t>(c.lastDc);
            const Huffman& table = ac[c.acTable];
            for (int k = 1; k < 64; k++)
            {
                const int symbol = Decode(table);
                const int run = symbol >> 4, acBits = symbol & 15;
                if (acBits)
                {
                    k += run;
                    block[kNatural[k]] = static_cast<int16_t>(Receive(acBits));
                }
                else
                {
                    if (run != 15) break;
                    k += 15;
                }
            }
        }
        void DcFirst(Component& c, int16_t* block, int low)
        {
            const int bits = Decode(dc[c.dcTable]);
            c.lastDc += bits ? Receive(bits & 15) : 0;
            block[0] = static_cast<int16_t>(c.lastDc * (1 << low));
        }
        void DcRefine(int16_t* block, int low)
        {
            if (Bit()) block[0] |= static_cast<int16_t>(1 << low);
        }
        void AcFirst(Component& c, int16_t* block, int start, int end, int low)
        {
            if (eobRun) { eobRun--; return; }
            const Huffman& table = ac[c.acTable];
            for (int k = start; k <= end; k++)
            {
                const int symbol = Decode(table);
                const int run = symbol >> 4, bits = symbol & 15;
                if (bits)
                {
                    k += run;
                    block[kNatural[k]] = static_cast<int16_t>(Receive(bits) * (1 << low));
                }
                else if (run == 15) k += 15;
                else
                {
                    eobRun = 1u << run;
                    if (run) eobRun += Bits(run);
                    eobRun--;
                    break;
                }
            }
        }
        void AcRefine(Component& c, int16_t* block, int start, int end, int low)
        {
            const int plus = 1 << low, minus = -1 * (1 << low);
            const Huffman& table = ac[c.acTable];
            int k = start;
            if (!eobRun)
            {
                for (; k <= end; k++)
                {
                    const int symbol = Decode(table);
                    int run = symbol >> 4, value = symbol & 15;
                    if (value) value = Bit() ? plus : minus;
                    else if (run != 15)
                    {
                        eobRun = 1u << run;
                        if (run) eobRun += Bits(run);
                        break;
                    }
                    // Step over the coefficients already known, correcting each, until the run of zeros is used up.
                    do
                    {
                        int16_t& coefficient = block[kNatural[k]];
                        if (coefficient)
                        {
                            if (Bit() && !(coefficient & plus)) coefficient = static_cast<int16_t>(coefficient + (coefficient >= 0 ? plus : minus));
                        }
                        else if (--run < 0) break;
                        k++;
                    } while (k <= end);
                    if (value && k < 64) block[kNatural[k]] = static_cast<int16_t>(value);
                }
            }
            if (eobRun)
            {
                for (; k <= end; k++)
                {
                    int16_t& coefficient = block[kNatural[k]];
                    if (coefficient && Bit() && !(coefficient & plus)) coefficient = static_cast<int16_t>(coefficient + (coefficient >= 0 ? plus : minus));
                }
                eobRun--;
            }
        }

        // ---- one scan ---------------------------------------------------------------
        bool Restart(int& expected)
        {
            DropBits();
            if (position + 1 >= size || data[position] != 0xFF || data[position + 1] != 0xD0 + expected) return false;
            position += 2;
            hitMarker = false;
            expected = (expected + 1) & 7;
            eobRun = 0;
            for (int n = 0; n < componentCount; n++) components[n].lastDc = 0;
            return true;
        }
        bool ReadScan(const uint8_t* at, int length)
        {
            if (!haveFrame || length < 1) return false;
            const int count = at[0];
            if (count < 1 || count > componentCount || length < 4 + count * 2) return false;
            Component* in[3];
            for (int n = 0; n < count; n++)
            {
                in[n] = nullptr;
                for (int c = 0; c < componentCount; c++) if (components[c].id == at[1 + n * 2]) in[n] = &components[c];
                if (!in[n]) return false;
                for (int earlier = 0; earlier < n; earlier++) if (in[earlier] == in[n]) return false;
                in[n]->dcTable = at[2 + n * 2] >> 4;
                in[n]->acTable = at[2 + n * 2] & 15;
                if (in[n]->dcTable > 3 || in[n]->acTable > 3) return false;
            }
            const int start = at[1 + count * 2], end = at[2 + count * 2];
            const int high = at[3 + count * 2] >> 4, low = at[3 + count * 2] & 15;
            if (progressive)
            {
                if (start > end || end > 63 || low > 13 || (start == 0 && end != 0) || (start != 0 && count != 1)) return false;
                if (high && high != low + 1) return false;
                for (int n = 0; n < count; n++)
                    for (int k = start; k <= end; k++) in[n]->bitsKnown[k] = static_cast<int8_t>(low);
            }
            // A sequential scan covers the whole block whatever these fields say; libjpeg only warns.
            for (int n = 0; n < count; n++)
            {
                const bool needDc = !progressive || (start == 0 && !high), needAc = !progressive || start != 0;
                if (needDc && !dc[in[n]->dcTable].present) return false;
                if (needAc && !ac[in[n]->acTable].present) return false;
                in[n]->lastDc = 0;
            }
            DropBits();
            hitMarker = false;
            eobRun = 0;

            // One component alone is stored block by block over the blocks that hold picture;
            // several together are stored MCU by MCU.
            int unitsWide, unitsHigh;
            if (count == 1) { unitsWide = in[0]->realWide; unitsHigh = in[0]->realHigh; }
            else { unitsWide = in[0]->blocksWide / in[0]->h; unitsHigh = in[0]->blocksHigh / in[0]->v; }
            int untilRestart = restartInterval, expected = 0;
            for (int y = 0; y < unitsHigh; y++)
            {
                for (int x = 0; x < unitsWide; x++)
                {
                    if (restartInterval && untilRestart == 0)
                    {
                        if (!Restart(expected)) return false;
                        untilRestart = restartInterval;
                    }
                    for (int n = 0; n < count; n++)
                    {
                        Component& c = *in[n];
                        const int across = count == 1 ? 1 : c.h, down = count == 1 ? 1 : c.v;
                        for (int by = 0; by < down; by++)
                        {
                            for (int bx = 0; bx < across; bx++)
                            {
                                const int column = count == 1 ? x : x * c.h + bx, row = count == 1 ? y : y * c.v + by;
                                int16_t* block = c.coefficients.data() + (static_cast<size_t>(row) * c.blocksWide + column) * 64;
                                if (!progressive) SequentialBlock(c, block);
                                else if (start == 0) { if (high) DcRefine(block, low); else DcFirst(c, block, low); }
                                else if (high) AcRefine(c, block, start, end, low);
                                else AcFirst(c, block, start, end, low);
                            }
                        }
                    }
                    if (failed) return false;
                    untilRestart--;
                }
            }
            DropBits();
            return true;
        }

        // ---- inverse DCT: libjpeg's jidctfst.c --------------------------------------
        static int Multiply(int value, int constant) { return (value * constant) >> 8; }
        static uint8_t Limit(int value)
        {
            // libjpeg's range table: 10 bits of the result, centred on 128.
            const int v = value & 1023;
            return static_cast<uint8_t>(v < 128 ? v + 128 : v < 512 ? 255 : v < 896 ? 0 : v - 896);
        }
        static void Butterfly(const int in[8], int out[8])
        {
            int tmp0 = in[0], tmp1 = in[2], tmp2 = in[4], tmp3 = in[6];
            int tmp10 = tmp0 + tmp2, tmp11 = tmp0 - tmp2;
            int tmp13 = tmp1 + tmp3, tmp12 = Multiply(tmp1 - tmp3, 362) - tmp13;
            tmp0 = tmp10 + tmp13;
            tmp3 = tmp10 - tmp13;
            tmp1 = tmp11 + tmp12;
            tmp2 = tmp11 - tmp12;
            int tmp4 = in[1], tmp5 = in[3], tmp6 = in[5], tmp7 = in[7];
            const int z13 = tmp6 + tmp5, z10 = tmp6 - tmp5, z11 = tmp4 + tmp7, z12 = tmp4 - tmp7;
            tmp7 = z11 + z13;
            tmp11 = Multiply(z11 - z13, 362);
            const int z5 = Multiply(z10 + z12, 473);
            tmp10 = Multiply(z12, 277) - z5;
            tmp12 = Multiply(z10, -669) + z5;
            tmp6 = tmp12 - tmp7;
            tmp5 = tmp11 - tmp6;
            tmp4 = tmp10 + tmp5;
            out[0] = tmp0 + tmp7; out[7] = tmp0 - tmp7;
            out[1] = tmp1 + tmp6; out[6] = tmp1 - tmp6;
            out[2] = tmp2 + tmp5; out[5] = tmp2 - tmp5;
            out[4] = tmp3 + tmp4; out[3] = tmp3 - tmp4;
        }
        void InverseDct(Component& c)
        {
            int multiplier[64];
            for (int n = 0; n < 64; n++) multiplier[n] = (quant[c.quant][n] * kAanScale[n] + 2048) >> 12;
            const int stride = c.realWide * 8;
            c.plane.assign(static_cast<size_t>(stride) * c.realHigh * 8, 0);
            int work[64], in[8], out[8];
            for (int by = 0; by < c.realHigh; by++)
            {
                for (int bx = 0; bx < c.realWide; bx++)
                {
                    const int16_t* block = c.coefficients.data() + (static_cast<size_t>(by) * c.blocksWide + bx) * 64;
                    for (int column = 0; column < 8; column++)
                    {
                        for (int row = 0; row < 8; row++) in[row] = block[row * 8 + column] * multiplier[row * 8 + column];
                        Butterfly(in, out);
                        for (int row = 0; row < 8; row++) work[row * 8 + column] = out[row];
                    }
                    uint8_t* to = c.plane.data() + static_cast<size_t>(by) * 8 * stride + bx * 8;
                    for (int row = 0; row < 8; row++, to += stride)
                    {
                        Butterfly(work + row * 8, out);
                        for (int column = 0; column < 8; column++) to[column] = Limit(out[column] >> 5);
                    }
                }
            }
        }

        // ---- upsampling: libjpeg's jdsample.c ---------------------------------------
        // Gives one full-size row of a component.
        void Row(const Component& c, unsigned y, std::vector<int>& sums, uint8_t* out) const
        {
            const int stride = c.realWide * 8, wide = c.width;
            const bool twiceWide = c.h * 2 == hMax, twiceHigh = c.v * 2 == vMax;
            const int sourceRow = twiceHigh ? static_cast<int>(y / 2) : static_cast<int>(y);
            const uint8_t* here = c.plane.data() + static_cast<size_t>(sourceRow) * stride;
            if (!twiceWide)
            {
                memcpy(out, here, width); // 1x1, and 1x2 which libjpeg repeats row by row
                return;
            }
            const bool fancy = wide > 2; // libjpeg's own condition
            if (!fancy)
            {
                for (unsigned x = 0; x < width; x++) out[x] = here[x / 2];
                return;
            }
            if (!twiceHigh)
            {
                // 2x1: three parts of the nearer sample, one of the further.
                for (int x = 0; x < wide; x++)
                {
                    const int value = here[x] * 3;
                    const unsigned left = static_cast<unsigned>(x) * 2, right = left + 1;
                    if (left < width) out[left] = static_cast<uint8_t>(x == 0 ? here[x] : (value + here[x - 1] + 1) >> 2);
                    if (right < width) out[right] = static_cast<uint8_t>(x == wide - 1 ? here[x] : (value + here[x + 1] + 2) >> 2);
                }
                return;
            }
            // 2x2: the same weights down as well as across. The row above the first and
            // below the last is that row again.
            int otherRow = (y & 1) ? sourceRow + 1 : sourceRow - 1;
            if (otherRow < 0) otherRow = 0;
            if (otherRow > c.height - 1) otherRow = c.height - 1;
            const uint8_t* other = c.plane.data() + static_cast<size_t>(otherRow) * stride;
            for (int x = 0; x < wide; x++) sums[x] = here[x] * 3 + other[x];
            for (int x = 0; x < wide; x++)
            {
                const unsigned left = static_cast<unsigned>(x) * 2, right = left + 1;
                const int before = sums[x == 0 ? 0 : x - 1], after = sums[x == wide - 1 ? x : x + 1];
                if (left < width) out[left] = static_cast<uint8_t>((sums[x] * 3 + before + 8) >> 4);
                if (right < width) out[right] = static_cast<uint8_t>((sums[x] * 3 + after + 7) >> 4);
            }
        }

        // ---- the whole file ---------------------------------------------------------
        bool Run(std::vector<uint32_t>& pixels)
        {
            if (size < 4 || data[0] != 0xFF || data[1] != 0xD8) return false;
            position = 2;
            bool sawScan = false;
            for (;;)
            {
                // The next marker: FF, then a byte that is neither 0 nor FF.
                while (position + 1 < size && !(data[position] == 0xFF && data[position + 1] != 0 && data[position + 1] != 0xFF)) position++;
                if (position + 1 >= size) break;
                const int marker = data[position + 1];
                position += 2;
                if (marker == 0xD9) break;                       // end of image
                if (marker >= 0xD0 && marker <= 0xD7) continue;  // a stray restart marker
                if (marker == 0x01) continue;
                if (position + 2 > size) return false;
                const int length = Word(data + position) - 2;
                if (length < 0 || position + 2 + length > size) return false;
                const uint8_t* at = data + position + 2;
                position += 2 + length;
                switch (marker)
                {
                case 0xC0: case 0xC1: if (!ReadFrame(at, length)) return false; break;
                case 0xC2: progressive = true; if (!ReadFrame(at, length)) return false; break;
                case 0xC4: if (!ReadHuffman(at, length)) return false; break;
                case 0xDB: if (!ReadQuant(at, length)) return false; break;
                case 0xDD: if (length < 2) return false; restartInterval = Word(at); break;
                case 0xE0: if (length >= 5 && !memcmp(at, "JFIF", 5)) jfif = true; break;
                case 0xEE:
                    if (length >= 12 && !memcmp(at, "Adobe", 5)) { adobe = true; adobeTransform = at[11]; }
                    break;
                case 0xDA:
                    if (!ReadScan(at, length)) return false;
                    sawScan = true;
                    break;
                default:
                    // Lossless, arithmetic-coded and other frame kinds are not handled here.
                    if (marker >= 0xC3 && marker <= 0xCF && marker != 0xC8) return false;
                    break;
                }
            }
            if (!haveFrame || !sawScan) return false;
            for (int n = 0; n < componentCount; n++)
            {
                Component& c = components[n];
                if (!quantPresent[c.quant]) return false;
                if (progressive)
                {
                    // libjpeg smooths a progressive picture whose first coefficients are not complete.
                    // That is not reproduced here, so such a file goes to the other decoder.
                    for (int k = 0; k < 64; k++) if (c.bitsKnown[k] != 0) return false;
                }
                InverseDct(c);
                std::vector<int16_t>().swap(c.coefficients);
            }

            // libjpeg's reading of the colour space.
            bool rgb = false;
            if (componentCount == 3)
            {
                if (jfif) rgb = false;
                else if (adobe) rgb = adobeTransform == 0;
                else rgb = components[0].id == 'R' && components[1].id == 'G' && components[2].id == 'B';
            }
            pixels.resize(static_cast<size_t>(width) * height);
            std::vector<uint8_t> rows(static_cast<size_t>(width) * 3);
            std::vector<int> sums(width + 2);
            for (unsigned y = 0; y < height; y++)
            {
                for (int n = 0; n < componentCount; n++) Row(components[n], y, sums, rows.data() + static_cast<size_t>(n) * width);
                uint32_t* to = pixels.data() + static_cast<size_t>(y) * width;
                const uint8_t* first = rows.data();
                if (componentCount == 1)
                {
                    for (unsigned x = 0; x < width; x++) to[x] = 0xFF000000u | (first[x] * 0x010101u);
                    continue;
                }
                const uint8_t* second = first + width;
                const uint8_t* third = second + width;
                if (rgb)
                {
                    for (unsigned x = 0; x < width; x++) to[x] = 0xFF000000u | (first[x] << 16) | (second[x] << 8) | third[x];
                    continue;
                }
                for (unsigned x = 0; x < width; x++)
                {
                    // jdcolor.c, 16-bit fixed point.
                    const int luma = first[x], cb = second[x] - 128, cr = third[x] - 128;
                    int r = luma + ((91881 * cr + 32768) >> 16);
                    int g = luma + ((-22554 * cb - 46802 * cr + 32768) >> 16);
                    int b = luma + ((116130 * cb + 32768) >> 16);
                    r = r < 0 ? 0 : r > 255 ? 255 : r;
                    g = g < 0 ? 0 : g > 255 ? 255 : g;
                    b = b < 0 ? 0 : b > 255 ? 255 : b;
                    to[x] = 0xFF000000u | (r << 16) | (g << 8) | b;
                }
            }
            return true;
        }
    };
}

bool DX11DecodeJpeg(const uint8_t* data, size_t size, std::vector<uint32_t>& pixels, unsigned& width, unsigned& height)
{
    if (!data) return false;
    Decoder* decoder = new Decoder; // too large for the stack
    decoder->data = data;
    decoder->size = size;
    const bool done = decoder->Run(pixels);
    width = decoder->width;
    height = decoder->height;
    delete decoder;
    if (!done) pixels.clear();
    return done;
}
