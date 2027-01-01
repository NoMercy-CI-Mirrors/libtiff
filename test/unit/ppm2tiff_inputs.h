/*
 * The PBM, PGM and PPM inputs of the tests of ppm2tiff, and a reader of the
 * binary forms of them.  Both the child-process tests and the in-process tests
 * can include this header.
 */
#ifndef TIFF_TEST_PPM2TIFF_INPUTS_H
#define TIFF_TEST_PPM2TIFF_INPUTS_H

#include <cstddef>
#include <cstdint>
#include <fstream>
#include <optional>
#include <string>
#include <vector>

#include "tiff_image_compare.h"

namespace ppm2tifftool
{

using Bytes = std::vector<uint8_t>;

/* The file which holds the header @p header followed by the raster @p data. */
inline std::string pnm(const std::string &header, const Bytes &data = {})
{
    return header + std::string(data.begin(), data.end());
}

/* @p values as the raster of a PNM file of a maxval above 255 holds them: two
 * bytes to a value, the high one first. */
inline Bytes bigEndian16(const std::vector<uint16_t> &values)
{
    Bytes bytes(2 * values.size());
    for (size_t i = 0; i < values.size(); i++)
    {
        bytes[2 * i] = static_cast<uint8_t>(values[i] >> 8);
        bytes[2 * i + 1] = static_cast<uint8_t>(values[i] & 0xFF);
    }
    return bytes;
}

/* Read a binary PNM file (P4/P5/P6, maxval 255 or 65535, 16-bit samples
 * big-endian) as the RGBA rendering decodeRGBA would give for the same
 * raster: PBM 1-bits are black, greys expand to (g,g,g), and 16-bit
 * samples are squashed to their high byte. */
inline std::optional<tifftest::DecodedImage> readPnm(const std::string &path)
{
    std::ifstream in(path, std::ios::binary);
    if (!in)
    {
        return std::nullopt;
    }

    std::string magic;
    in >> magic;
    if (magic != "P4" && magic != "P5" && magic != "P6")
    {
        return std::nullopt;
    }

    /* Header tokens with '#' comments running to end of line. */
    auto nextValue = [&in]() -> long
    {
        std::string token;
        while (in >> token)
        {
            if (token[0] == '#')
            {
                std::string rest;
                std::getline(in, rest);
                continue;
            }
            return std::stol(token);
        }
        return -1;
    };

    const long width = nextValue();
    const long height = nextValue();
    const long maxval = magic == "P4" ? 1 : nextValue();
    if (width <= 0 || height <= 0 || maxval <= 0)
    {
        return std::nullopt;
    }
    in.get(); /* the single whitespace byte before the raster */

    tifftest::DecodedImage image;
    image.width = static_cast<uint32_t>(width);
    image.height = static_cast<uint32_t>(height);
    image.pixels = std::vector<uint32_t>(static_cast<size_t>(width) *
                                         static_cast<size_t>(height));

    auto packGrey = [](unsigned g)
    { return static_cast<uint32_t>(g | (g << 8) | (g << 16) | 0xFF000000u); };

    if (magic == "P4")
    {
        const size_t rowBytes = (static_cast<size_t>(width) + 7) / 8;
        std::vector<unsigned char> row(rowBytes);
        for (long y = 0; y < height; y++)
        {
            in.read(reinterpret_cast<char *>(row.data()),
                    static_cast<std::streamsize>(rowBytes));
            for (long x = 0; x < width; x++)
            {
                const bool black = (row[x / 8] >> (7 - x % 8)) & 1;
                image.pixels[static_cast<size_t>(y) * width + x] =
                    packGrey(black ? 0 : 255);
            }
        }
    }
    else
    {
        const int samples = magic == "P6" ? 3 : 1;
        const int bytesPerSample = maxval > 255 ? 2 : 1;
        std::vector<unsigned char> row(static_cast<size_t>(width) * samples *
                                       bytesPerSample);
        for (long y = 0; y < height; y++)
        {
            in.read(reinterpret_cast<char *>(row.data()),
                    static_cast<std::streamsize>(row.size()));
            for (long x = 0; x < width; x++)
            {
                unsigned channel[3] = {};
                for (int s = 0; s < samples; s++)
                {
                    const unsigned char *at =
                        &row[(static_cast<size_t>(x) * samples + s) *
                             bytesPerSample];
                    if (bytesPerSample == 2)
                    {
                        /* 16-bit PNM samples are big-endian; the RGBA
                         * engine converts them with the rounding table
                         * (v + 128) / 257 (tif_getimage.c
                         * BuildMapBitdepth16To8). */
                        const unsigned v =
                            (static_cast<unsigned>(at[0]) << 8) | at[1];
                        channel[s] = (v + 128) / 257;
                    }
                    else
                    {
                        channel[s] = at[0];
                    }
                }
                if (samples == 1)
                {
                    image.pixels[static_cast<size_t>(y) * width + x] =
                        packGrey(channel[0]);
                }
                else
                {
                    image.pixels[static_cast<size_t>(y) * width + x] =
                        channel[0] | (channel[1] << 8) | (channel[2] << 16) |
                        0xFF000000u;
                }
            }
        }
    }
    if (!in)
    {
        return std::nullopt;
    }
    return image;
}

} // namespace ppm2tifftool

#endif /* TIFF_TEST_PPM2TIFF_INPUTS_H */
