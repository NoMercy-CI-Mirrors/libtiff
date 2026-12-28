/*
 * Operations on the bits of the data which the tests of the tools build.
 * Both the child-process tests and the in-process tests can include this
 * header.
 */
#ifndef TIFF_TEST_TOOL_BITS_H
#define TIFF_TEST_TOOL_BITS_H

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

namespace toolbits
{

/* @p bytes with the order of the bits of each byte reversed. */
inline std::vector<uint8_t> reverseEachByte(const std::vector<uint8_t> &bytes)
{
    std::vector<uint8_t> reversed(bytes.size());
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

/* @p values as the host holds them. */
template <typename T>
std::vector<uint8_t> hostBytes(const std::vector<T> &values)
{
    std::vector<uint8_t> bytes(values.size() * sizeof(T));
    if (!bytes.empty())
    {
        std::memcpy(bytes.data(), values.data(), bytes.size());
    }
    return bytes;
}

} // namespace toolbits

#endif /* TIFF_TEST_TOOL_BITS_H */
