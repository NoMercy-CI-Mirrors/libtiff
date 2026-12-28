/*
 * The raw sample inputs of the tests of raw2tiff.  Both the child-process
 * tests and the in-process tests can include this header.
 *
 * raw2tiff reads samples of more than one byte as numbers of the host, so the
 * builders which make numbers give the bytes of the host.
 */
#ifndef TIFF_TEST_RAW2TIFF_INPUTS_H
#define TIFF_TEST_RAW2TIFF_INPUTS_H

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

namespace raw2tifftool
{

using Bytes = std::vector<uint8_t>;

/* A 16 x 4 greyscale ramp, one byte per sample. */
inline Bytes greyRamp()
{
    Bytes bytes(16 * 4);
    for (size_t i = 0; i < bytes.size(); i++)
    {
        bytes[i] = static_cast<uint8_t>(i * 3 + 1);
    }
    return bytes;
}

/* A 16 x 16 RGB image with smooth gradients, pixel interleaved. */
inline Bytes rgbGradient()
{
    Bytes bytes(16 * 16 * 3);
    for (uint32_t row = 0; row < 16; row++)
    {
        for (uint32_t col = 0; col < 16; col++)
        {
            const size_t at = (size_t{row} * 16 + col) * 3;
            bytes[at] = static_cast<uint8_t>(col * 16);
            bytes[at + 1] = static_cast<uint8_t>(row * 16);
            bytes[at + 2] = static_cast<uint8_t>(128 + col * 4);
        }
    }
    return bytes;
}

/* The same image with each band stored in turn. */
inline Bytes bandInterleaved(const Bytes &pixels)
{
    Bytes bytes(pixels.size());
    const size_t perBand = pixels.size() / 3;
    for (size_t band = 0; band < 3; band++)
    {
        for (size_t i = 0; i < perBand; i++)
        {
            bytes[band * perBand + i] = pixels[i * 3 + band];
        }
    }
    return bytes;
}

/* The bytes @p first, @p first + 1, and so on, @p size of them. */
inline Bytes counting(size_t size, unsigned first = 1)
{
    Bytes bytes(size);
    for (size_t i = 0; i < size; i++)
    {
        bytes[i] = static_cast<uint8_t>(first + i);
    }
    return bytes;
}

/* @p values as the host holds them. */
template <typename T> Bytes hostBytes(const std::vector<T> &values)
{
    Bytes bytes(values.size() * sizeof(T));
    if (!bytes.empty())
    {
        std::memcpy(bytes.data(), values.data(), bytes.size());
    }
    return bytes;
}

/* @p bytes with the bytes of each sample of @p size bytes in reverse order. */
inline Bytes reversedSamples(const Bytes &bytes, size_t size)
{
    Bytes reversed(bytes.size());
    for (size_t i = 0; i < bytes.size(); i++)
    {
        reversed[i] = bytes[i - i % size + (size - 1 - i % size)];
    }
    return reversed;
}

/* @p bytes with the order of the bits of each byte reversed, as a file of
 * FillOrder 2 holds them. */
inline Bytes reversedBits(const Bytes &bytes)
{
    Bytes reversed(bytes.size());
    for (size_t i = 0; i < bytes.size(); i++)
    {
        unsigned value = 0;
        for (unsigned bit = 0; bit < 8; bit++)
        {
            value |= ((bytes[i] >> bit) & 1U) << (7 - bit);
        }
        reversed[i] = static_cast<uint8_t>(value);
    }
    return reversed;
}

/* @p size numbers from a fixed linear congruential generator started at
 * @p seed, each from @p low to @p low + @p range - 1: an image with no two
 * rows alike. */
inline std::vector<int32_t> noise(size_t size, uint32_t seed, uint32_t range,
                                  int32_t low)
{
    std::vector<int32_t> values(size);
    uint32_t state = seed;
    for (size_t i = 0; i < size; i++)
    {
        state = state * 1103515245U + 12345U;
        values[i] =
            static_cast<int32_t>(((state >> 16) & 0x7FFFU) % range) + low;
    }
    return values;
}

/* Make the @p count values of @p values from @p to those from @p from, each
 * plus @p add. */
inline void repeatAt(std::vector<int32_t> &values, size_t from, size_t to,
                     size_t count, int32_t add)
{
    for (size_t i = 0; i < count; i++)
    {
        values[to + i] = values[from + i] + add;
    }
}

/* A @p width x @p height image of noise in which the row after the middle one,
 * row (height - 1) / 2, is that row plus 1: the two rows which raw2tiff
 * compares at this width correlate exactly. */
inline std::vector<int32_t> middleRowsImage(size_t width, size_t height,
                                            uint32_t range, int32_t low)
{
    std::vector<int32_t> values = noise(width * height, 7, range, low);
    const size_t middle = (height - 1) / 2;
    repeatAt(values, middle * width, (middle + 1) * width, width, 1);
    return values;
}

/* @p values as samples of type T, as the host holds them. */
template <typename T> Bytes samplesOf(const std::vector<int32_t> &values)
{
    std::vector<T> samples(values.size());
    for (size_t i = 0; i < values.size(); i++)
    {
        samples[i] = static_cast<T>(values[i]);
    }
    return hostBytes(samples);
}

/* 1,000 doubles, as the host holds them, which hold one image when read as
 * they are and another with the bytes of each sample reversed.  Each sample is
 * a finite number of moderate size read either way: its most and least
 * significant bytes are both 0x40, so the value is in [2, 4) and 12 of its
 * bits, either those of a or those of b, step it by 1/2048:
 *
 *   read as written: 0x40, b >> 8, b & 0xFF, 0, 0, a & 0xFF, a >> 8, 0x40
 *   reversed:        0x40, a >> 8, a & 0xFF, 0, 0, b & 0xFF, b >> 8, 0x40
 *
 * (most significant byte first).  The other 12 bits move the value by less
 * than 1e-8 of it.  a is a 20 x 50 image and b a 10 x 100 one, so of the rows
 * which raw2tiff compares, those of width 10 read as written and of width 20
 * reversed correlate to 1 within 1e-9, and those of every other width to less
 * than 0.8.  Nothing underflows and the sums lose few digits, so the answer is
 * the same with double and with extended precision. */
inline Bytes twoByteOrderDoubles()
{
    const std::vector<int32_t> a = middleRowsImage(20, 50, 4000, 0);
    std::vector<int32_t> b = noise(1000, 8, 4000, 0);
    repeatAt(b, 49 * 10, 50 * 10, 10, 1);
    std::vector<uint64_t> bits(1000);
    for (size_t i = 0; i < bits.size(); i++)
    {
        const auto ua = static_cast<uint64_t>(a[i]);
        const auto ub = static_cast<uint64_t>(b[i]);
        bits[i] = 0x4000000000000040ULL | ((ub >> 8) << 48) |
                  ((ub & 0xFF) << 40) | ((ua & 0xFF) << 16) | ((ua >> 8) << 8);
    }
    return hostBytes(bits);
}

} // namespace raw2tifftool

#endif /* TIFF_TEST_RAW2TIFF_INPUTS_H */
