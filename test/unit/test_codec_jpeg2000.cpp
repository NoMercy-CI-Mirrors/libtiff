/* Decode independently generated lossless OpenJPEG 2.5.4 codestreams through
 * the public TIFF API. The 16 x 16 RGB PPM follows expectedRgb() and was
 * encoded with opj_compress -n 2. The signed 16-bit, 4 x 3 and 4 x 2 images
 * use expectedGray() and were encoded with the OpenJPEG API with one
 * resolution, a single layer and no target rate.
 *
 * The 8 x 4 lower-precision codestreams (gray12 to ycbcrMixed) were also
 * encoded with the OpenJPEG 2.5.4 API, with a single layer and no colour
 * transform; all but lossy12 are lossless, with one resolution. Their samples
 * follow precisionValue(), or for ycbcr12 and ycbcrMixed sampleY(),
 * sampleCb() and sampleCr() at 12 bits, with 2 x 1 chroma subsampling and
 * the Cr component of ycbcrMixed masked to 10 bits. lossy12 is a step edge,
 * 0 in columns 0 to 3 and 4095 in columns 4 to 7, encoded at 4:1 with the
 * 9/7 wavelet and two resolutions. */

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <fcntl.h>
#include <functional>
#include <limits>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include "tiff_test_support.h"
#include "tiffio.h"

namespace
{
using tifftest::ErrorCapture;
using tifftest::MemoryTiff;
using TiffPtr = std::unique_ptr<TIFF, decltype(&TIFFClose)>;

constexpr std::array<uint8_t, 647> rgb = {
    0xff, 0x4f, 0xff, 0x51, 0x00, 0x2f, 0x00, 0x00, 0x00, 0x00, 0x00, 0x10,
    0x00, 0x00, 0x00, 0x10, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x10, 0x00, 0x00, 0x00, 0x10, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x03, 0x07, 0x01, 0x01, 0x07, 0x01, 0x01,
    0x07, 0x01, 0x01, 0xff, 0x52, 0x00, 0x0c, 0x00, 0x00, 0x00, 0x01, 0x01,
    0x01, 0x04, 0x04, 0x00, 0x01, 0xff, 0x5c, 0x00, 0x07, 0x40, 0x40, 0x48,
    0x48, 0x50, 0xff, 0x64, 0x00, 0x25, 0x00, 0x01, 0x43, 0x72, 0x65, 0x61,
    0x74, 0x65, 0x64, 0x20, 0x62, 0x79, 0x20, 0x4f, 0x70, 0x65, 0x6e, 0x4a,
    0x50, 0x45, 0x47, 0x20, 0x76, 0x65, 0x72, 0x73, 0x69, 0x6f, 0x6e, 0x20,
    0x32, 0x2e, 0x35, 0x2e, 0x34, 0xff, 0x90, 0x00, 0x0a, 0x00, 0x00, 0x00,
    0x00, 0x02, 0x14, 0x00, 0x01, 0xff, 0x93, 0xcf, 0xb4, 0xdc, 0x12, 0x2d,
    0xc7, 0x8d, 0xd3, 0x54, 0x52, 0xaa, 0x6f, 0x71, 0x34, 0xf7, 0x21, 0x53,
    0x35, 0x59, 0x5f, 0x7c, 0x5e, 0xee, 0xbe, 0x3d, 0xde, 0x0d, 0xae, 0xe0,
    0xd1, 0x2a, 0x38, 0x7c, 0x50, 0xeb, 0x1c, 0x2b, 0x43, 0x1c, 0xea, 0xce,
    0x87, 0xe3, 0x8a, 0xfc, 0xbb, 0x61, 0xf7, 0x13, 0x07, 0xdd, 0x6d, 0xff,
    0x21, 0xe4, 0x1e, 0x26, 0x66, 0xdf, 0x81, 0xb0, 0x0c, 0x9f, 0xea, 0x32,
    0x02, 0x8e, 0x99, 0x44, 0x70, 0x2b, 0xcd, 0x7b, 0x26, 0xe3, 0x5c, 0x31,
    0x92, 0x22, 0xcd, 0x36, 0x98, 0x52, 0xba, 0x86, 0xc9, 0x2c, 0x0b, 0xe1,
    0x28, 0x4e, 0x6c, 0x63, 0xcf, 0x8b, 0x4d, 0xd3, 0x96, 0x8d, 0x72, 0x96,
    0x23, 0xc2, 0x35, 0x01, 0x91, 0xa7, 0x34, 0x84, 0xb6, 0x49, 0xd1, 0xbc,
    0x84, 0xbf, 0xdf, 0x81, 0x90, 0x3f, 0xb9, 0x06, 0x77, 0xb4, 0x32, 0x9b,
    0x81, 0x23, 0x47, 0x4d, 0xc3, 0x72, 0xf0, 0xc4, 0x3f, 0x63, 0xdd, 0xba,
    0x17, 0x0c, 0xa2, 0x6d, 0x00, 0x31, 0xa6, 0xef, 0x88, 0xa4, 0x3a, 0x82,
    0x3c, 0x52, 0x41, 0x8f, 0xa9, 0xa7, 0x3e, 0x3b, 0x90, 0xa0, 0x74, 0xd7,
    0x93, 0x65, 0x22, 0x2e, 0xa9, 0x09, 0x7f, 0xc7, 0xda, 0x6f, 0x3f, 0x03,
    0xc8, 0xfc, 0x0a, 0x00, 0x07, 0x39, 0x99, 0x9a, 0xa2, 0x4f, 0x79, 0x71,
    0x0e, 0x21, 0x45, 0x38, 0x5a, 0x73, 0xe8, 0xa4, 0x3d, 0xc4, 0x70, 0x90,
    0x76, 0x52, 0x0f, 0xf6, 0x84, 0x4f, 0x95, 0x56, 0x87, 0x3d, 0xfe, 0x1e,
    0xbf, 0x06, 0xca, 0x3d, 0x8c, 0x5d, 0x1c, 0xfc, 0x80, 0xc3, 0xe9, 0xc1,
    0x42, 0xc7, 0x4a, 0xe1, 0x6d, 0x7c, 0x4f, 0x84, 0xce, 0x3b, 0xcf, 0x00,
    0x02, 0x92, 0x5b, 0x9d, 0xeb, 0x17, 0xeb, 0xf9, 0x5d, 0xa3, 0x7c, 0x40,
    0x64, 0xb1, 0x95, 0x9e, 0xe6, 0x0f, 0xb5, 0xa3, 0x00, 0xc0, 0x23, 0x24,
    0xd6, 0x92, 0x5a, 0x04, 0x60, 0xad, 0x26, 0x88, 0x33, 0x34, 0x19, 0xb2,
    0x71, 0xbd, 0x19, 0xc7, 0x15, 0x1d, 0x82, 0xf3, 0xc6, 0x66, 0x1d, 0xf1,
    0x99, 0x48, 0x3a, 0x5c, 0x52, 0x8d, 0xd4, 0xa0, 0x08, 0xe1, 0x1b, 0x16,
    0x9a, 0x30, 0x44, 0xff, 0x0c, 0x7a, 0x71, 0x6a, 0xbd, 0xf9, 0xe1, 0x20,
    0x13, 0x49, 0x47, 0xe4, 0x76, 0x84, 0x82, 0x7f, 0x7c, 0xae, 0xd3, 0x3d,
    0x6d, 0x08, 0x76, 0xe4, 0xf1, 0xd2, 0x2e, 0x6d, 0xeb, 0x58, 0x6d, 0xff,
    0x7f, 0xff, 0x7f, 0xcf, 0xc0, 0x86, 0x7e, 0x03, 0xf3, 0xf3, 0x19, 0x00,
    0x10, 0x1c, 0x38, 0xb3, 0x09, 0x4b, 0x4b, 0xff, 0x51, 0x06, 0xda, 0x87,
    0x09, 0x14, 0xdc, 0x1d, 0x58, 0x22, 0x4d, 0xd0, 0x5d, 0xde, 0x2e, 0xb4,
    0x0e, 0x0d, 0x04, 0xaa, 0x9e, 0x13, 0xe2, 0x8f, 0x1d, 0xc8, 0xf5, 0x1a,
    0x4a, 0x32, 0x04, 0xae, 0xa9, 0x8c, 0x8d, 0x41, 0x24, 0xbd, 0xb6, 0xbb,
    0xf0, 0xa6, 0x6d, 0x82, 0xce, 0x06, 0x20, 0x44, 0x20, 0xdc, 0x0e, 0x6a,
    0x1f, 0xff, 0x7f, 0x17, 0x6d, 0x0e, 0xc7, 0xeb, 0x84, 0xb2, 0xdc, 0x6f,
    0x29, 0x52, 0xd0, 0xb7, 0xee, 0x0e, 0x67, 0xdd, 0x33, 0x99, 0xf3, 0x3b,
    0xff, 0x7f, 0xff, 0x7f, 0xcf, 0xc0, 0x82, 0x7e, 0x03, 0xb3, 0xf3, 0x14,
    0x20, 0xe6, 0x85, 0x9c, 0x68, 0x36, 0x90, 0xcd, 0x8b, 0xb9, 0xa6, 0x03,
    0xfe, 0xb9, 0x2a, 0x95, 0x6c, 0x4c, 0x78, 0xd3, 0xdf, 0x46, 0x33, 0x91,
    0x9e, 0x83, 0xc7, 0xc4, 0x00, 0x3f, 0xff, 0x7f, 0x2c, 0x7f, 0xa3, 0x9e,
    0x2f, 0x50, 0x74, 0x58, 0x76, 0x41, 0x14, 0x7b, 0xd3, 0xd6, 0x24, 0x53,
    0xdc, 0xbc, 0x5c, 0xc1, 0x90, 0x2d, 0x1a, 0x2b, 0x02, 0xb1, 0x53, 0xff,
    0x7f, 0x43, 0x8d, 0x94, 0x60, 0xaa, 0x51, 0xd3, 0x88, 0xfd, 0x12, 0x2d,
    0x11, 0xb3, 0x92, 0xab, 0xa7, 0xff, 0x7f, 0xff, 0x7f, 0xff, 0xd9,
};

constexpr std::array<uint8_t, 147> grayFull = {
    0xff, 0x4f, 0xff, 0x51, 0x00, 0x29, 0x00, 0x00, 0x00, 0x00, 0x00, 0x04,
    0x00, 0x00, 0x00, 0x03, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x04, 0x00, 0x00, 0x00, 0x03, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x8f, 0x01, 0x01, 0xff, 0x52, 0x00,
    0x0c, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x04, 0x04, 0x00, 0x01, 0xff,
    0x5c, 0x00, 0x04, 0x40, 0x80, 0xff, 0x64, 0x00, 0x25, 0x00, 0x01, 0x43,
    0x72, 0x65, 0x61, 0x74, 0x65, 0x64, 0x20, 0x62, 0x79, 0x20, 0x4f, 0x70,
    0x65, 0x6e, 0x4a, 0x50, 0x45, 0x47, 0x20, 0x76, 0x65, 0x72, 0x73, 0x69,
    0x6f, 0x6e, 0x20, 0x32, 0x2e, 0x35, 0x2e, 0x34, 0xff, 0x90, 0x00, 0x0a,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x29, 0x00, 0x01, 0xff, 0x93, 0xcf, 0xfc,
    0x30, 0x5c, 0x07, 0x72, 0xe4, 0x0c, 0x1e, 0x27, 0xbe, 0x55, 0x3c, 0x27,
    0x34, 0xe3, 0x3b, 0x23, 0x26, 0xab, 0x2b, 0x82, 0x6b, 0x28, 0x9c, 0x9c,
    0xa1, 0xff, 0xd9,
};

constexpr std::array<uint8_t, 139> grayLast = {
    0xff, 0x4f, 0xff, 0x51, 0x00, 0x29, 0x00, 0x00, 0x00, 0x00, 0x00, 0x04,
    0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x04, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x8f, 0x01, 0x01, 0xff, 0x52, 0x00,
    0x0c, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x04, 0x04, 0x00, 0x01, 0xff,
    0x5c, 0x00, 0x04, 0x40, 0x80, 0xff, 0x64, 0x00, 0x25, 0x00, 0x01, 0x43,
    0x72, 0x65, 0x61, 0x74, 0x65, 0x64, 0x20, 0x62, 0x79, 0x20, 0x4f, 0x70,
    0x65, 0x6e, 0x4a, 0x50, 0x45, 0x47, 0x20, 0x76, 0x65, 0x72, 0x73, 0x69,
    0x6f, 0x6e, 0x20, 0x32, 0x2e, 0x35, 0x2e, 0x34, 0xff, 0x90, 0x00, 0x0a,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x21, 0x00, 0x01, 0xff, 0x93, 0xcf, 0xfc,
    0x30, 0x3c, 0x06, 0x85, 0xbd, 0x89, 0x0c, 0xbd, 0x9e, 0x74, 0xc1, 0x4b,
    0xcd, 0x3b, 0xd3, 0x31, 0x7f, 0xff, 0xd9,
};

/* opj_compress -n 2 writing JP2 wraps the rgb codestream in these boxes:
 * signature, file type, JP2 header (image header and an sRGB colour
 * specification) and the codestream box header. The last byte of the
 * colour specification's EnumCS is at jp2EnumCs. */
constexpr std::array<uint8_t, 85> jp2Header = {
    0x00, 0x00, 0x00, 0x0c, 0x6a, 0x50, 0x20, 0x20, 0x0d, 0x0a, 0x87,
    0x0a, 0x00, 0x00, 0x00, 0x14, 0x66, 0x74, 0x79, 0x70, 0x6a, 0x70,
    0x32, 0x20, 0x00, 0x00, 0x00, 0x00, 0x6a, 0x70, 0x32, 0x20, 0x00,
    0x00, 0x00, 0x2d, 0x6a, 0x70, 0x32, 0x68, 0x00, 0x00, 0x00, 0x16,
    0x69, 0x68, 0x64, 0x72, 0x00, 0x00, 0x00, 0x10, 0x00, 0x00, 0x00,
    0x10, 0x00, 0x03, 0x07, 0x07, 0x00, 0x00, 0x00, 0x00, 0x00, 0x0f,
    0x63, 0x6f, 0x6c, 0x72, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x10,
    0x00, 0x00, 0x02, 0x8f, 0x6a, 0x70, 0x32, 0x63,
};
constexpr size_t jp2EnumCs = 76;
constexpr size_t jp2Method = 70;

/* opj_compress -n 2 of a 16 x 4 PGM whose samples are 0 to 63: a JP2 file
 * with a greyscale (EnumCS 17) colour specification. */
constexpr std::array<uint8_t, 238> greyJp2 = {
    0x00, 0x00, 0x00, 0x0c, 0x6a, 0x50, 0x20, 0x20, 0x0d, 0x0a, 0x87, 0x0a,
    0x00, 0x00, 0x00, 0x14, 0x66, 0x74, 0x79, 0x70, 0x6a, 0x70, 0x32, 0x20,
    0x00, 0x00, 0x00, 0x00, 0x6a, 0x70, 0x32, 0x20, 0x00, 0x00, 0x00, 0x2d,
    0x6a, 0x70, 0x32, 0x68, 0x00, 0x00, 0x00, 0x16, 0x69, 0x68, 0x64, 0x72,
    0x00, 0x00, 0x00, 0x04, 0x00, 0x00, 0x00, 0x10, 0x00, 0x01, 0x07, 0x07,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x0f, 0x63, 0x6f, 0x6c, 0x72, 0x01, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x11, 0x00, 0x00, 0x00, 0xa1, 0x6a, 0x70, 0x32,
    0x63, 0xff, 0x4f, 0xff, 0x51, 0x00, 0x29, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x10, 0x00, 0x00, 0x00, 0x04, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x10, 0x00, 0x00, 0x00, 0x04, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x07, 0x01, 0x01, 0xff, 0x52,
    0x00, 0x0c, 0x00, 0x00, 0x00, 0x01, 0x00, 0x01, 0x04, 0x04, 0x00, 0x01,
    0xff, 0x5c, 0x00, 0x07, 0x40, 0x40, 0x48, 0x48, 0x50, 0xff, 0x64, 0x00,
    0x25, 0x00, 0x01, 0x43, 0x72, 0x65, 0x61, 0x74, 0x65, 0x64, 0x20, 0x62,
    0x79, 0x20, 0x4f, 0x70, 0x65, 0x6e, 0x4a, 0x50, 0x45, 0x47, 0x20, 0x76,
    0x65, 0x72, 0x73, 0x69, 0x6f, 0x6e, 0x20, 0x32, 0x2e, 0x35, 0x2e, 0x34,
    0xff, 0x90, 0x00, 0x0a, 0x00, 0x00, 0x00, 0x00, 0x00, 0x2c, 0x00, 0x01,
    0xff, 0x93, 0xdf, 0x80, 0x78, 0x07, 0xd6, 0x45, 0x41, 0x6e, 0x48, 0x4d,
    0xb9, 0xe5, 0xfb, 0x3b, 0x6c, 0x88, 0xca, 0x9f, 0xc0, 0x11, 0x41, 0xf3,
    0x84, 0x00, 0x26, 0x7f, 0x0b, 0x44, 0x00, 0x9f, 0xff, 0xd9,
};

constexpr std::array<uint8_t, 175> gray12 = {
    0xff, 0x4f, 0xff, 0x51, 0x00, 0x29, 0x00, 0x00, 0x00, 0x00, 0x00, 0x08,
    0x00, 0x00, 0x00, 0x04, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x08, 0x00, 0x00, 0x00, 0x04, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x0b, 0x01, 0x01, 0xff, 0x52, 0x00,
    0x0c, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x04, 0x04, 0x00, 0x01, 0xff,
    0x5c, 0x00, 0x04, 0x40, 0x60, 0xff, 0x64, 0x00, 0x25, 0x00, 0x01, 0x43,
    0x72, 0x65, 0x61, 0x74, 0x65, 0x64, 0x20, 0x62, 0x79, 0x20, 0x4f, 0x70,
    0x65, 0x6e, 0x4a, 0x50, 0x45, 0x47, 0x20, 0x76, 0x65, 0x72, 0x73, 0x69,
    0x6f, 0x6e, 0x20, 0x32, 0x2e, 0x35, 0x2e, 0x34, 0xff, 0x90, 0x00, 0x0a,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x45, 0x00, 0x01, 0xff, 0x93, 0xdf, 0xe0,
    0xd0, 0x12, 0x19, 0xe8, 0x54, 0x1e, 0x37, 0x72, 0x9a, 0x42, 0x7a, 0x2e,
    0xb3, 0x4a, 0x80, 0x78, 0x8d, 0x43, 0x17, 0x92, 0x17, 0x58, 0xdd, 0x35,
    0x9e, 0x4e, 0x37, 0x52, 0x6a, 0xf1, 0x7c, 0x07, 0xd4, 0xbe, 0xea, 0x0a,
    0xc9, 0x31, 0xa3, 0x43, 0xe9, 0xd3, 0xce, 0x30, 0x9b, 0x8a, 0x62, 0xd2,
    0xd8, 0x23, 0xaf, 0x9b, 0xdf, 0xff, 0xd9,
};

constexpr std::array<uint8_t, 175> graySigned12 = {
    0xff, 0x4f, 0xff, 0x51, 0x00, 0x29, 0x00, 0x00, 0x00, 0x00, 0x00, 0x08,
    0x00, 0x00, 0x00, 0x04, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x08, 0x00, 0x00, 0x00, 0x04, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x8b, 0x01, 0x01, 0xff, 0x52, 0x00,
    0x0c, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x04, 0x04, 0x00, 0x01, 0xff,
    0x5c, 0x00, 0x04, 0x40, 0x60, 0xff, 0x64, 0x00, 0x25, 0x00, 0x01, 0x43,
    0x72, 0x65, 0x61, 0x74, 0x65, 0x64, 0x20, 0x62, 0x79, 0x20, 0x4f, 0x70,
    0x65, 0x6e, 0x4a, 0x50, 0x45, 0x47, 0x20, 0x76, 0x65, 0x72, 0x73, 0x69,
    0x6f, 0x6e, 0x20, 0x32, 0x2e, 0x35, 0x2e, 0x34, 0xff, 0x90, 0x00, 0x0a,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x45, 0x00, 0x01, 0xff, 0x93, 0xdf, 0xe0,
    0xd0, 0x12, 0x19, 0xe8, 0x54, 0x1e, 0x37, 0x72, 0x9a, 0x42, 0x7a, 0x2e,
    0xb3, 0x4a, 0x80, 0x78, 0x8d, 0x43, 0x17, 0x92, 0x17, 0x58, 0xdd, 0x35,
    0x9e, 0x4e, 0x37, 0x52, 0x6a, 0xf1, 0x7c, 0x07, 0xd4, 0xbe, 0xea, 0x0a,
    0xc9, 0x31, 0xa3, 0x43, 0xe9, 0xd3, 0xce, 0x30, 0x9b, 0x8a, 0x62, 0xd2,
    0xd8, 0x23, 0xaf, 0x9b, 0xdf, 0xff, 0xd9,
};

constexpr std::array<uint8_t, 127> gray1 = {
    0xff, 0x4f, 0xff, 0x51, 0x00, 0x29, 0x00, 0x00, 0x00, 0x00, 0x00, 0x08,
    0x00, 0x00, 0x00, 0x04, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x08, 0x00, 0x00, 0x00, 0x04, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x01, 0x01, 0xff, 0x52, 0x00,
    0x0c, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x04, 0x04, 0x00, 0x01, 0xff,
    0x5c, 0x00, 0x04, 0x40, 0x08, 0xff, 0x64, 0x00, 0x25, 0x00, 0x01, 0x43,
    0x72, 0x65, 0x61, 0x74, 0x65, 0x64, 0x20, 0x62, 0x79, 0x20, 0x4f, 0x70,
    0x65, 0x6e, 0x4a, 0x50, 0x45, 0x47, 0x20, 0x76, 0x65, 0x72, 0x73, 0x69,
    0x6f, 0x6e, 0x20, 0x32, 0x2e, 0x35, 0x2e, 0x34, 0xff, 0x90, 0x00, 0x0a,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x15, 0x00, 0x01, 0xff, 0x93, 0xd2, 0x80,
    0x12, 0x47, 0x7c, 0xaf, 0x7f, 0xff, 0xd9,
};

constexpr std::array<uint8_t, 154> gray7 = {
    0xff, 0x4f, 0xff, 0x51, 0x00, 0x29, 0x00, 0x00, 0x00, 0x00, 0x00, 0x08,
    0x00, 0x00, 0x00, 0x04, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x08, 0x00, 0x00, 0x00, 0x04, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x06, 0x01, 0x01, 0xff, 0x52, 0x00,
    0x0c, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x04, 0x04, 0x00, 0x01, 0xff,
    0x5c, 0x00, 0x04, 0x40, 0x38, 0xff, 0x64, 0x00, 0x25, 0x00, 0x01, 0x43,
    0x72, 0x65, 0x61, 0x74, 0x65, 0x64, 0x20, 0x62, 0x79, 0x20, 0x4f, 0x70,
    0x65, 0x6e, 0x4a, 0x50, 0x45, 0x47, 0x20, 0x76, 0x65, 0x72, 0x73, 0x69,
    0x6f, 0x6e, 0x20, 0x32, 0x2e, 0x35, 0x2e, 0x34, 0xff, 0x90, 0x00, 0x0a,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x30, 0x00, 0x01, 0xff, 0x93, 0xdf, 0x68,
    0xf8, 0x12, 0x03, 0xa9, 0x26, 0x09, 0x99, 0x25, 0xa9, 0xba, 0x3f, 0xf6,
    0x24, 0x4c, 0xb4, 0x7d, 0xc5, 0xc2, 0x23, 0x75, 0x84, 0xc7, 0x1c, 0xf6,
    0x01, 0x2f, 0xee, 0x52, 0x19, 0x9e, 0x8b, 0x27, 0xff, 0xd9,
};

constexpr std::array<uint8_t, 306> rgb101214 = {
    0xff, 0x4f, 0xff, 0x51, 0x00, 0x2f, 0x00, 0x00, 0x00, 0x00, 0x00, 0x08,
    0x00, 0x00, 0x00, 0x04, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x08, 0x00, 0x00, 0x00, 0x04, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x03, 0x09, 0x01, 0x01, 0x0b, 0x01, 0x01,
    0x0d, 0x01, 0x01, 0xff, 0x52, 0x00, 0x0c, 0x00, 0x00, 0x00, 0x01, 0x00,
    0x00, 0x04, 0x04, 0x00, 0x01, 0xff, 0x5c, 0x00, 0x04, 0x40, 0x50, 0xff,
    0x5d, 0x00, 0x05, 0x01, 0x40, 0x60, 0xff, 0x5d, 0x00, 0x05, 0x02, 0x40,
    0x70, 0xff, 0x64, 0x00, 0x25, 0x00, 0x01, 0x43, 0x72, 0x65, 0x61, 0x74,
    0x65, 0x64, 0x20, 0x62, 0x79, 0x20, 0x4f, 0x70, 0x65, 0x6e, 0x4a, 0x50,
    0x45, 0x47, 0x20, 0x76, 0x65, 0x72, 0x73, 0x69, 0x6f, 0x6e, 0x20, 0x32,
    0x2e, 0x35, 0x2e, 0x34, 0xff, 0x90, 0x00, 0x0a, 0x00, 0x00, 0x00, 0x00,
    0x00, 0xb4, 0x00, 0x01, 0xff, 0x93, 0xdf, 0xb1, 0x58, 0x12, 0x21, 0x4a,
    0xdf, 0xc4, 0xfd, 0xd0, 0x75, 0x20, 0xd3, 0xce, 0xaf, 0xcd, 0x12, 0x97,
    0xc3, 0x5a, 0xea, 0xc0, 0x19, 0x44, 0xf1, 0x1d, 0xb8, 0x5c, 0xff, 0x06,
    0x63, 0x32, 0x01, 0x07, 0xcb, 0x4d, 0x6b, 0x96, 0xc3, 0x72, 0x1e, 0xb4,
    0x77, 0x5d, 0x5d, 0xbf, 0xdf, 0xe0, 0xd4, 0x1a, 0x9e, 0xea, 0x0f, 0x20,
    0x3d, 0xa0, 0xa7, 0x13, 0x4f, 0x0a, 0x67, 0xc7, 0xa0, 0x57, 0x0e, 0x19,
    0xe5, 0x60, 0xc5, 0x27, 0x3b, 0x4d, 0xae, 0x1e, 0xac, 0x3f, 0x5b, 0xd8,
    0xd8, 0xda, 0xeb, 0xb8, 0x33, 0x21, 0xd4, 0xef, 0xda, 0xf1, 0x02, 0xb4,
    0x99, 0xc5, 0xd1, 0x0b, 0x78, 0x46, 0xba, 0x44, 0x24, 0x85, 0x7d, 0xd7,
    0xdf, 0xf8, 0x31, 0xe0, 0x1d, 0xce, 0x69, 0xd5, 0x66, 0x95, 0xaa, 0x72,
    0xde, 0x2b, 0x29, 0xb5, 0xf6, 0x91, 0x8e, 0xf1, 0xab, 0x3e, 0xc7, 0x76,
    0x4a, 0x14, 0x07, 0xa6, 0x22, 0x00, 0x0e, 0x0d, 0xcd, 0x98, 0x96, 0xb8,
    0xc7, 0xe6, 0x95, 0xbc, 0xc2, 0xa8, 0x6d, 0x65, 0xfc, 0x27, 0xb3, 0xb4,
    0xc7, 0x21, 0x80, 0x94, 0xf9, 0x10, 0x4c, 0xe0, 0x8a, 0xf5, 0x99, 0x1f,
    0x68, 0xad, 0x5b, 0x5f, 0xff, 0xd9,
};

constexpr std::array<uint8_t, 156> lossy12 = {
    0xff, 0x4f, 0xff, 0x51, 0x00, 0x29, 0x00, 0x00, 0x00, 0x00, 0x00, 0x08,
    0x00, 0x00, 0x00, 0x04, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x08, 0x00, 0x00, 0x00, 0x04, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x0b, 0x01, 0x01, 0xff, 0x52, 0x00,
    0x0c, 0x00, 0x00, 0x00, 0x01, 0x00, 0x01, 0x04, 0x04, 0x00, 0x00, 0xff,
    0x5c, 0x00, 0x0b, 0x42, 0x68, 0x24, 0x77, 0xd3, 0x77, 0xd3, 0x77, 0x62,
    0xff, 0x64, 0x00, 0x25, 0x00, 0x01, 0x43, 0x72, 0x65, 0x61, 0x74, 0x65,
    0x64, 0x20, 0x62, 0x79, 0x20, 0x4f, 0x70, 0x65, 0x6e, 0x4a, 0x50, 0x45,
    0x47, 0x20, 0x76, 0x65, 0x72, 0x73, 0x69, 0x6f, 0x6e, 0x20, 0x32, 0x2e,
    0x35, 0x2e, 0x34, 0xff, 0x90, 0x00, 0x0a, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x2b, 0x00, 0x01, 0xff, 0x93, 0xdf, 0xa8, 0x68, 0x0e, 0x03, 0x83, 0x37,
    0x86, 0x7a, 0x70, 0x9e, 0x6e, 0x76, 0x5e, 0xbd, 0x7a, 0xc7, 0xe4, 0x12,
    0x00, 0x0e, 0x0c, 0x65, 0xe5, 0x29, 0xb1, 0x72, 0xae, 0xb9, 0xff, 0xd9,
};

constexpr std::array<uint8_t, 241> ycbcr12 = {
    0xff, 0x4f, 0xff, 0x51, 0x00, 0x2f, 0x00, 0x00, 0x00, 0x00, 0x00, 0x08,
    0x00, 0x00, 0x00, 0x04, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x08, 0x00, 0x00, 0x00, 0x04, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x03, 0x0b, 0x01, 0x01, 0x0b, 0x02, 0x01,
    0x0b, 0x02, 0x01, 0xff, 0x52, 0x00, 0x0c, 0x00, 0x00, 0x00, 0x01, 0x00,
    0x00, 0x04, 0x04, 0x00, 0x01, 0xff, 0x5c, 0x00, 0x04, 0x40, 0x60, 0xff,
    0x64, 0x00, 0x25, 0x00, 0x01, 0x43, 0x72, 0x65, 0x61, 0x74, 0x65, 0x64,
    0x20, 0x62, 0x79, 0x20, 0x4f, 0x70, 0x65, 0x6e, 0x4a, 0x50, 0x45, 0x47,
    0x20, 0x76, 0x65, 0x72, 0x73, 0x69, 0x6f, 0x6e, 0x20, 0x32, 0x2e, 0x35,
    0x2e, 0x34, 0xff, 0x90, 0x00, 0x0a, 0x00, 0x00, 0x00, 0x00, 0x00, 0x81,
    0x00, 0x01, 0xff, 0x93, 0xdf, 0xe0, 0xcc, 0x12, 0x20, 0x5c, 0x2d, 0x32,
    0x74, 0xd5, 0x4c, 0xd9, 0x8b, 0xdd, 0x87, 0xce, 0xc4, 0xc4, 0x93, 0x69,
    0x8a, 0x0d, 0x27, 0x72, 0x97, 0xdc, 0x63, 0x08, 0x45, 0x62, 0x6e, 0xd9,
    0xa9, 0x2c, 0xd9, 0x09, 0xba, 0x0c, 0x79, 0xdb, 0x20, 0x1f, 0x2f, 0x7f,
    0x3c, 0x73, 0x66, 0x4c, 0x4a, 0xd6, 0x7e, 0xef, 0x64, 0x4f, 0xdf, 0xe0,
    0x70, 0x12, 0x11, 0x5e, 0x6e, 0x66, 0xa6, 0xa2, 0x30, 0x29, 0xa9, 0xb6,
    0x9a, 0x7a, 0x4b, 0x69, 0x42, 0xdf, 0x23, 0xc7, 0x10, 0x56, 0x55, 0xd2,
    0x19, 0xe3, 0xba, 0x9a, 0xd1, 0xdf, 0xe0, 0x6c, 0x17, 0x4e, 0x3d, 0xf6,
    0x2a, 0x13, 0xf1, 0x1d, 0x47, 0x0a, 0x29, 0x3d, 0x71, 0x08, 0x02, 0x8f,
    0x86, 0x10, 0x24, 0xfd, 0x90, 0xca, 0xae, 0x2c, 0x45, 0x39, 0x47, 0xff,
    0xd9,
};

constexpr std::array<uint8_t, 244> ycbcrMixed = {
    0xff, 0x4f, 0xff, 0x51, 0x00, 0x2f, 0x00, 0x00, 0x00, 0x00, 0x00, 0x08,
    0x00, 0x00, 0x00, 0x04, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x08, 0x00, 0x00, 0x00, 0x04, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x03, 0x0b, 0x01, 0x01, 0x0b, 0x02, 0x01,
    0x09, 0x02, 0x01, 0xff, 0x52, 0x00, 0x0c, 0x00, 0x00, 0x00, 0x01, 0x00,
    0x00, 0x04, 0x04, 0x00, 0x01, 0xff, 0x5c, 0x00, 0x04, 0x40, 0x60, 0xff,
    0x5d, 0x00, 0x05, 0x02, 0x40, 0x50, 0xff, 0x64, 0x00, 0x25, 0x00, 0x01,
    0x43, 0x72, 0x65, 0x61, 0x74, 0x65, 0x64, 0x20, 0x62, 0x79, 0x20, 0x4f,
    0x70, 0x65, 0x6e, 0x4a, 0x50, 0x45, 0x47, 0x20, 0x76, 0x65, 0x72, 0x73,
    0x69, 0x6f, 0x6e, 0x20, 0x32, 0x2e, 0x35, 0x2e, 0x34, 0xff, 0x90, 0x00,
    0x0a, 0x00, 0x00, 0x00, 0x00, 0x00, 0x7d, 0x00, 0x01, 0xff, 0x93, 0xdf,
    0xe0, 0xcc, 0x12, 0x20, 0x5c, 0x2d, 0x32, 0x74, 0xd5, 0x4c, 0xd9, 0x8b,
    0xdd, 0x87, 0xce, 0xc4, 0xc4, 0x93, 0x69, 0x8a, 0x0d, 0x27, 0x72, 0x97,
    0xdc, 0x63, 0x08, 0x45, 0x62, 0x6e, 0xd9, 0xa9, 0x2c, 0xd9, 0x09, 0xba,
    0x0c, 0x79, 0xdb, 0x20, 0x1f, 0x2f, 0x7f, 0x3c, 0x73, 0x66, 0x4c, 0x4a,
    0xd6, 0x7e, 0xef, 0x64, 0x4f, 0xdf, 0xe0, 0x70, 0x12, 0x11, 0x5e, 0x6e,
    0x66, 0xa6, 0xa2, 0x30, 0x29, 0xa9, 0xb6, 0x9a, 0x7a, 0x4b, 0x69, 0x42,
    0xdf, 0x23, 0xc7, 0x10, 0x56, 0x55, 0xd2, 0x19, 0xe3, 0xba, 0x9a, 0xd1,
    0xdf, 0xb0, 0xb8, 0x17, 0x4f, 0x47, 0x63, 0xa9, 0x51, 0x64, 0xa5, 0xf4,
    0x83, 0x98, 0x71, 0xd6, 0xac, 0xd6, 0x3f, 0x0a, 0xe0, 0xfc, 0x00, 0x1b,
    0xb1, 0xf7, 0xff, 0xd9,
};

/* A lossless 16 x 16 8-bit greyscale codestream with three resolutions and
 * one tile part for each (OpenJPEG 2.5.4 API, tp_flag 'R'); its samples
 * follow tilePartSample(). */
constexpr std::array<uint8_t, 390> tileParts = {
    0xff, 0x4f, 0xff, 0x51, 0x00, 0x29, 0x00, 0x00, 0x00, 0x00, 0x00, 0x10,
    0x00, 0x00, 0x00, 0x10, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x10, 0x00, 0x00, 0x00, 0x10, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x07, 0x01, 0x01, 0xff, 0x52, 0x00,
    0x0c, 0x00, 0x00, 0x00, 0x01, 0x00, 0x02, 0x04, 0x04, 0x00, 0x01, 0xff,
    0x5c, 0x00, 0x0a, 0x40, 0x40, 0x48, 0x48, 0x50, 0x48, 0x48, 0x50, 0xff,
    0x64, 0x00, 0x25, 0x00, 0x01, 0x43, 0x72, 0x65, 0x61, 0x74, 0x65, 0x64,
    0x20, 0x62, 0x79, 0x20, 0x4f, 0x70, 0x65, 0x6e, 0x4a, 0x50, 0x45, 0x47,
    0x20, 0x76, 0x65, 0x72, 0x73, 0x69, 0x6f, 0x6e, 0x20, 0x32, 0x2e, 0x35,
    0x2e, 0x34, 0xff, 0x90, 0x00, 0x0a, 0x00, 0x00, 0x00, 0x00, 0x00, 0x21,
    0x00, 0x03, 0xff, 0x93, 0xdf, 0x80, 0x80, 0x12, 0x26, 0xb5, 0x8e, 0xf0,
    0x91, 0x53, 0x4a, 0x81, 0xc7, 0x0b, 0x93, 0x3b, 0x6c, 0x69, 0x73, 0xff,
    0x90, 0x00, 0x0a, 0x00, 0x00, 0x00, 0x00, 0x00, 0x53, 0x01, 0x03, 0xff,
    0x93, 0xc7, 0xda, 0x25, 0x3f, 0x01, 0x49, 0xf9, 0x8b, 0x00, 0x0e, 0x10,
    0x47, 0xfd, 0x79, 0xcb, 0x19, 0xad, 0x75, 0x79, 0x56, 0xf7, 0x53, 0x0d,
    0xfd, 0xe7, 0x8f, 0x27, 0x0f, 0x49, 0xf1, 0x1e, 0x55, 0x7b, 0x8e, 0xac,
    0x22, 0xbc, 0x22, 0x4d, 0xda, 0xbb, 0x42, 0x3b, 0xc4, 0xc9, 0x82, 0xcf,
    0x02, 0x4c, 0x8f, 0x2e, 0x94, 0x94, 0x36, 0x92, 0xbd, 0x20, 0x6a, 0x97,
    0x4d, 0x6d, 0xb2, 0x22, 0x64, 0x56, 0xd3, 0xa5, 0x2b, 0x7f, 0xff, 0x90,
    0x00, 0x0a, 0x00, 0x00, 0x00, 0x00, 0x00, 0xa2, 0x02, 0x03, 0xff, 0x93,
    0xc7, 0xda, 0x69, 0x3f, 0x03, 0x29, 0xf9, 0x92, 0x80, 0x1a, 0x56, 0x45,
    0x08, 0x87, 0xbb, 0x37, 0x38, 0xc8, 0x96, 0xf6, 0xd2, 0xaf, 0x29, 0xac,
    0x5f, 0x6b, 0x52, 0x2d, 0x9b, 0x24, 0x31, 0xef, 0x3b, 0xb7, 0x43, 0x38,
    0x6c, 0x44, 0x1e, 0x92, 0x63, 0xaa, 0x3b, 0xc1, 0x57, 0xdc, 0x00, 0x94,
    0x7b, 0x38, 0xaf, 0x5e, 0x3b, 0xd8, 0x23, 0xc5, 0x9f, 0x2c, 0x94, 0x6d,
    0xc7, 0x25, 0x71, 0x64, 0xf2, 0x69, 0x64, 0xe0, 0x5c, 0x21, 0xd6, 0x0c,
    0x5e, 0xb1, 0xc8, 0xb9, 0xa8, 0x3c, 0x48, 0xda, 0xb7, 0x54, 0xf5, 0x82,
    0x28, 0x0d, 0x43, 0xc6, 0x7d, 0xff, 0x25, 0xed, 0x62, 0x9a, 0x6c, 0x24,
    0xe4, 0xcc, 0x21, 0x85, 0x32, 0x6b, 0x9c, 0xa1, 0x37, 0xff, 0x32, 0xaf,
    0xff, 0x6d, 0x3f, 0x39, 0x48, 0xb9, 0x63, 0x0e, 0x45, 0xb0, 0x7a, 0x3d,
    0x4b, 0xbe, 0xad, 0x4b, 0xb1, 0x01, 0xbd, 0xa3, 0x51, 0x7c, 0x5d, 0x70,
    0x67, 0x69, 0x01, 0xc2, 0x0c, 0xa3, 0xcb, 0x84, 0x32, 0x7d, 0x7f, 0xff,
    0x73, 0xde, 0x80, 0x57, 0xff, 0xd9,
};

uint8_t tilePartSample(uint32_t x, uint32_t y)
{
    return static_cast<uint8_t>((x * 17 + y * 29 + x * y * 3) & 0xFFU);
}

class Jpeg2000 : public testing::Test
{
  protected:
    void SetUp() override
    {
        if (!TIFFIsCODECConfigured(COMPRESSION_JP2000))
        {
            GTEST_SKIP() << "JPEG 2000 codec not configured";
        }
    }
};

uint8_t expectedRgb(size_t i)
{
    return static_cast<uint8_t>(i * 13 + (i / 48) * 7);
}

int16_t expectedGray(size_t i)
{
    return static_cast<int16_t>(static_cast<int>(i) * 5000 - 30000);
}

void setFields(TIFF *tif, uint32_t width, uint32_t height, uint16_t samples,
               uint16_t bits, uint16_t format,
               uint16_t planar = PLANARCONFIG_CONTIG)
{
    ASSERT_NE(tif, nullptr);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, width), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_IMAGELENGTH, height), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, bits), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_SAMPLEFORMAT, format), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, samples), 1);
    ASSERT_EQ(
        TIFFSetField(tif, TIFFTAG_PHOTOMETRIC,
                     samples == 1 ? PHOTOMETRIC_MINISBLACK : PHOTOMETRIC_RGB),
        1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_PLANARCONFIG, planar), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_COMPRESSION, COMPRESSION_JP2000), 1);
}

void setYCbCrFields(TIFF *tif, uint32_t width, uint32_t height, uint16_t bits,
                    uint16_t subX, uint16_t subY)
{
    ASSERT_NE(tif, nullptr);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, width), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_IMAGELENGTH, height), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, bits), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_SAMPLEFORMAT, SAMPLEFORMAT_UINT), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, 3), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_YCBCR), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_YCBCRSUBSAMPLING, subX, subY), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_COMPRESSION, COMPRESSION_JP2000), 1);
}

/* Deterministic sample generators. Each takes the largest and the smallest
 * value at least once over a small image. */
uint32_t sampleMax(uint16_t bits) { return (1U << bits) - 1U; }

uint32_t sampleY(uint32_t x, uint32_t y, uint16_t bits)
{
    if (y == 0 && x == 0)
    {
        return 0;
    }
    if (y == 0 && x == 1)
    {
        return sampleMax(bits);
    }
    return ((x * 37U + y * 101U + 5U) * 977U) % (sampleMax(bits) + 1U);
}

uint32_t sampleCb(uint32_t bx, uint32_t by, uint16_t bits)
{
    if (by == 0 && bx == 0)
    {
        return 0;
    }
    if (by == 0 && bx == 1)
    {
        return sampleMax(bits);
    }
    return ((bx * 53U + by * 29U + 5U) * 761U) % (sampleMax(bits) + 1U);
}

uint32_t sampleCr(uint32_t bx, uint32_t by, uint16_t bits)
{
    if (by == 0 && bx == 0)
    {
        return sampleMax(bits);
    }
    if (by == 0 && bx == 1)
    {
        return 0;
    }
    return ((bx * 17U + by * 71U + 5U) * 653U) % (sampleMax(bits) + 1U);
}

void putSample(uint8_t *dest, uint32_t value, uint16_t bits)
{
    if (bits == 8)
    {
        *dest = static_cast<uint8_t>(value);
    }
    else
    {
        const uint16_t v = static_cast<uint16_t>(value);
        std::memcpy(dest, &v, sizeof(v));
    }
}

/* Packed TIFF YCbCr data units for an image of the given width and number
 * of rows. Padding Y samples, which lie outside the image, are set to
 * paddingValue when it is not negative, otherwise replicated from the
 * nearest image sample. */
std::vector<uint8_t> packYCbCr(uint32_t width, uint32_t rows, uint16_t subX,
                               uint16_t subY, uint16_t bits, int paddingValue)
{
    const size_t bytes = bits / 8;
    const uint32_t unitsAcross = (width + subX - 1) / subX;
    const uint32_t unitRows = (rows + subY - 1) / subY;
    const size_t unitSamples = static_cast<size_t>(subX) * subY + 2;
    std::vector<uint8_t> out(static_cast<size_t>(unitsAcross) * unitRows *
                             unitSamples * bytes);
    uint8_t *p = out.data();
    for (uint32_t by = 0; by < unitRows; ++by)
    {
        for (uint32_t bx = 0; bx < unitsAcross; ++bx)
        {
            for (uint32_t j = 0; j < subY; ++j)
            {
                for (uint32_t i = 0; i < subX; ++i)
                {
                    const uint32_t x = bx * subX + i;
                    const uint32_t y = by * subY + j;
                    uint32_t v;
                    if (x < width && y < rows)
                    {
                        v = sampleY(x, y, bits);
                    }
                    else if (paddingValue >= 0)
                    {
                        v = static_cast<uint32_t>(paddingValue);
                    }
                    else
                    {
                        v = sampleY(std::min(x, width - 1),
                                    std::min(y, rows - 1), bits);
                    }
                    putSample(p, v, bits);
                    p += bytes;
                }
            }
            putSample(p, sampleCb(bx, by, bits), bits);
            p += bytes;
            putSample(p, sampleCr(bx, by, bits), bits);
            p += bytes;
        }
    }
    return out;
}

/* XRsiz and YRsiz of components 0 to 2 of a raw codestream's SIZ marker. */
std::array<std::pair<uint8_t, uint8_t>, 3> sizFactors(const uint8_t *codestream)
{
    std::array<std::pair<uint8_t, uint8_t>, 3> factors{};
    for (size_t c = 0; c < factors.size(); ++c)
    {
        factors[c] = {codestream[43 + 3 * c], codestream[44 + 3 * c]};
    }
    return factors;
}

TEST_F(Jpeg2000, StripsAndRandomScanlines)
{
    MemoryTiff mem;
    TiffPtr tif(mem.open("wl"), TIFFClose);
    ASSERT_NO_FATAL_FAILURE(
        setFields(tif.get(), 16, 32, 3, 8, SAMPLEFORMAT_UINT));
    ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_ROWSPERSTRIP, 16), 1);
    auto raw = rgb;
    for (uint32_t i = 0; i < 2; ++i)
    {
        ASSERT_EQ(TIFFWriteRawStrip(tif.get(), i, raw.data(), raw.size()),
                  static_cast<tmsize_t>(raw.size()));
    }

    tif.reset();
    tif.reset(mem.open("r"));
    ASSERT_NE(tif, nullptr);
    std::array<uint8_t, 768> pixels{};
    ASSERT_EQ(TIFFReadEncodedStrip(tif.get(), 0, pixels.data(), 17), 17);
    for (size_t i = 0; i < 17; ++i)
    {
        EXPECT_EQ(pixels[i], expectedRgb(i)) << i;
    }
    for (uint32_t row : {11U, 12U, 1U, 31U, 16U, 0U})
    {
        ASSERT_EQ(TIFFReadScanline(tif.get(), pixels.data(), row, 0), 1) << row;
        for (size_t i = 0; i < 48; ++i)
        {
            EXPECT_EQ(pixels[i],
                      expectedRgb((static_cast<size_t>(row) % 16) * 48 + i))
                << row << ", " << i;
        }
    }
}

TEST_F(Jpeg2000, RgbTilesAndRgbaConversion)
{
    MemoryTiff mem;
    TiffPtr tif(mem.open("wl"), TIFFClose);
    ASSERT_NO_FATAL_FAILURE(
        setFields(tif.get(), 19, 16, 3, 8, SAMPLEFORMAT_UINT));
    ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_TILEWIDTH, 16), 1);
    ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_TILELENGTH, 16), 1);
    auto raw = rgb;
    for (uint32_t tile = 0; tile < 2; ++tile)
    {
        ASSERT_EQ(TIFFWriteRawTile(tif.get(), tile, raw.data(), raw.size()),
                  static_cast<tmsize_t>(raw.size()));
    }

    tif.reset();
    tif.reset(mem.open("r"));
    ASSERT_NE(tif, nullptr);
    std::array<uint8_t, 768> pixels{};
    ASSERT_EQ(TIFFReadTile(tif.get(), pixels.data(), 16, 0, 0, 0),
              static_cast<tmsize_t>(pixels.size()));
    for (size_t i = 0; i < pixels.size(); ++i)
    {
        EXPECT_EQ(pixels[i], expectedRgb(i)) << i;
    }
    std::array<uint32_t, 19 * 16> rgba{};
    ASSERT_EQ(TIFFReadRGBAImageOriented(tif.get(), 19, 16, rgba.data(),
                                        ORIENTATION_TOPLEFT, 1),
              1);
    for (size_t y = 0; y < 16; ++y)
    {
        for (size_t x = 0; x < 19; ++x)
        {
            const auto pixel = rgba[y * 19 + x];
            const size_t i = y * 48 + (x % 16) * 3;
            EXPECT_EQ(TIFFGetR(pixel), expectedRgb(i));
            EXPECT_EQ(TIFFGetG(pixel), expectedRgb(i + 1));
            EXPECT_EQ(TIFFGetB(pixel), expectedRgb(i + 2));
            EXPECT_EQ(TIFFGetA(pixel), 255);
        }
    }
}

TEST_F(Jpeg2000, BigEndianSignedSamplesAndShortFinalStrip)
{
    MemoryTiff mem;
    TiffPtr tif(mem.open("wb"), TIFFClose);
    ASSERT_NO_FATAL_FAILURE(
        setFields(tif.get(), 4, 5, 1, 16, SAMPLEFORMAT_INT));
    ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_ROWSPERSTRIP, 3), 1);
    auto full = grayFull;
    auto last = grayLast;
    ASSERT_EQ(TIFFWriteRawStrip(tif.get(), 0, full.data(), full.size()),
              static_cast<tmsize_t>(full.size()));
    ASSERT_EQ(TIFFWriteRawStrip(tif.get(), 1, last.data(), last.size()),
              static_cast<tmsize_t>(last.size()));
    tif.reset();
    tif.reset(mem.open("r"));
    ASSERT_NE(tif, nullptr);
    std::array<int16_t, 12> pixels{};
    ASSERT_EQ(TIFFReadEncodedStrip(tif.get(), 0, pixels.data(), -1), 24);
    for (size_t i = 0; i < pixels.size(); ++i)
    {
        EXPECT_EQ(pixels[i], expectedGray(i)) << i;
    }
    ASSERT_EQ(TIFFReadEncodedStrip(tif.get(), 1, pixels.data(), -1), 16);
    for (size_t i = 0; i < 8; ++i)
    {
        EXPECT_EQ(pixels[i], expectedGray(i)) << i;
    }
}

TEST_F(Jpeg2000, SeparatePlanesAndSameCodecInConsecutiveDirectories)
{
    MemoryTiff mem;
    TiffPtr tif(mem.open("wl"), TIFFClose);
    for (int dir = 0; dir < 2; ++dir)
    {
        const uint16_t samples = dir == 0 ? 3 : 1;
        ASSERT_NO_FATAL_FAILURE(setFields(tif.get(), 4, 3, samples, 16,
                                          SAMPLEFORMAT_INT,
                                          PLANARCONFIG_SEPARATE));
        ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_ROWSPERSTRIP, 3), 1);
        auto raw = grayFull;
        for (uint32_t plane = 0; plane < samples; ++plane)
        {
            ASSERT_EQ(
                TIFFWriteRawStrip(tif.get(), plane, raw.data(), raw.size()),
                static_cast<tmsize_t>(raw.size()));
        }
        ASSERT_EQ(TIFFWriteDirectory(tif.get()), 1);
    }
    tif.reset();
    tif.reset(mem.open("r"));
    ASSERT_NE(tif, nullptr);
    std::array<int16_t, 4> row{};
    for (uint16_t plane : {uint16_t{2}, uint16_t{0}})
    {
        ASSERT_EQ(TIFFReadScanline(tif.get(), row.data(), 1, plane), 1);
        for (size_t i = 0; i < row.size(); ++i)
        {
            EXPECT_EQ(row[i], expectedGray(i + 4));
        }
    }
    ASSERT_EQ(TIFFReadDirectory(tif.get()), 1);
    ASSERT_EQ(TIFFReadScanline(tif.get(), row.data(), 2, 0), 1);
    for (size_t i = 0; i < row.size(); ++i)
    {
        EXPECT_EQ(row[i], expectedGray(i + 8));
    }
}

TEST_F(Jpeg2000, TruncatedStripFailsOnRetryAndNextStripDecodes)
{
    MemoryTiff mem;
    ErrorCapture diag;
    TiffPtr tif(mem.open("wl", diag.options()), TIFFClose);
    ASSERT_NO_FATAL_FAILURE(
        setFields(tif.get(), 16, 32, 3, 8, SAMPLEFORMAT_UINT));
    ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_ROWSPERSTRIP, 16), 1);
    auto raw = rgb;
    const auto shortSize = static_cast<tmsize_t>(raw.size() / 2);
    ASSERT_EQ(TIFFWriteRawStrip(tif.get(), 0, raw.data(), shortSize),
              shortSize);
    ASSERT_EQ(TIFFWriteRawStrip(tif.get(), 1, raw.data(), raw.size()),
              static_cast<tmsize_t>(raw.size()));
    tif.reset();
    tif.reset(mem.open("r", diag.options()));
    ASSERT_NE(tif, nullptr);
    std::array<uint8_t, 48> row{};
    for (int attempt = 0; attempt < 2; ++attempt)
    {
        EXPECT_EQ(TIFFReadScanline(tif.get(), row.data(), 0, 0), -1);
    }
    ASSERT_FALSE(diag.errors().empty());
    for (const auto *messages : {&diag.errors(), &diag.warnings()})
    {
        for (const auto &message : *messages)
        {
            EXPECT_FALSE(message.ends_with('\n') || message.ends_with('\r'))
                << message;
        }
    }
    ASSERT_EQ(TIFFReadScanline(tif.get(), row.data(), 16, 0), 1);
    for (size_t i = 0; i < row.size(); ++i)
    {
        EXPECT_EQ(row[i], expectedRgb(i));
    }
}

TEST_F(Jpeg2000, RejectsCodestreamThatDisagreesWithTiffTags)
{
    MemoryTiff mem;
    ErrorCapture diag;
    for (const auto &layout :
         {std::array<uint16_t, 4>{15, 3, 8, SAMPLEFORMAT_UINT},
          {16, 1, 8, SAMPLEFORMAT_UINT},
          {16, 3, 8, SAMPLEFORMAT_INT}})
    {
        TiffPtr tif(mem.open("wl", diag.options()), TIFFClose);
        ASSERT_NO_FATAL_FAILURE(setFields(tif.get(), layout[0], 16, layout[1],
                                          layout[2], layout[3]));
        ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_ROWSPERSTRIP, 16), 1);
        auto raw = rgb;
        ASSERT_EQ(TIFFWriteRawStrip(tif.get(), 0, raw.data(), raw.size()),
                  static_cast<tmsize_t>(raw.size()));
        tif.reset();
        tif.reset(mem.open("r", diag.options()));
        ASSERT_NE(tif, nullptr);
        std::array<uint8_t, 1536> pixels{};
        EXPECT_EQ(TIFFReadEncodedStrip(tif.get(), 0, pixels.data(), -1), -1);
    }
}

TEST_F(Jpeg2000, ReadsUserBufferWithoutChangingItsContents)
{
    MemoryTiff mem;
    TiffPtr tif(mem.open("wl"), TIFFClose);
    ASSERT_NO_FATAL_FAILURE(
        setFields(tif.get(), 16, 16, 3, 8, SAMPLEFORMAT_UINT));
    ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_ROWSPERSTRIP, 16), 1);
    auto raw = rgb;
    ASSERT_EQ(TIFFWriteRawStrip(tif.get(), 0, raw.data(), raw.size()),
              static_cast<tmsize_t>(raw.size()));
    tif.reset();
    tif.reset(mem.open("r"));
    ASSERT_NE(tif, nullptr);
    std::array<uint8_t, 768> pixels{};
    ASSERT_EQ(TIFFReadFromUserBuffer(tif.get(), 0, raw.data(), raw.size(),
                                     pixels.data(), pixels.size()),
              1);
    EXPECT_EQ(raw, rgb);
    for (size_t i = 0; i < pixels.size(); ++i)
    {
        EXPECT_EQ(pixels[i], expectedRgb(i));
    }
    ASSERT_EQ(TIFFReadScanline(tif.get(), pixels.data(), 15, 0), 1);
    for (size_t i = 0; i < 48; ++i)
    {
        EXPECT_EQ(pixels[i], expectedRgb(15 * 48 + i));
    }
}

TEST_F(Jpeg2000, LosslessSigned16BitScanlinesWithDynamicLength)
{
    MemoryTiff mem;
    TiffPtr tif(mem.open("wb"), TIFFClose);
    ASSERT_NO_FATAL_FAILURE(
        setFields(tif.get(), 4, 0, 1, 16, SAMPLEFORMAT_INT));
    ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_ROWSPERSTRIP, 3), 1);
    ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_FILLORDER, FILLORDER_LSB2MSB), 1);
    std::array<int16_t, 4> pixels{};
    for (uint32_t row = 0; row < 5; ++row)
    {
        for (size_t i = 0; i < pixels.size(); ++i)
        {
            pixels[i] = expectedGray((static_cast<size_t>(row) * 4 + i) % 12);
        }
        const auto expected = pixels;
        ASSERT_EQ(TIFFWriteScanline(tif.get(), pixels.data(), row, 0), 1)
            << row;
        EXPECT_EQ(pixels, expected);
    }
    ASSERT_EQ(TIFFWriteDirectory(tif.get()), 1);
    tif.reset();
    tif.reset(mem.open("r"));
    ASSERT_NE(tif, nullptr);
    for (uint32_t row : {4U, 0U, 2U, 1U, 3U})
    {
        ASSERT_EQ(TIFFReadScanline(tif.get(), pixels.data(), row, 0), 1) << row;
        for (size_t i = 0; i < pixels.size(); ++i)
        {
            EXPECT_EQ(pixels[i],
                      expectedGray((static_cast<size_t>(row) * 4 + i) % 12));
        }
    }
}

TEST_F(Jpeg2000, LosslessRgbTileWithBorrowedOutputBuffer)
{
    MemoryTiff mem;
    std::array<uint8_t, 23> rawBuffer{};
    TiffPtr tif(mem.open("wl"), TIFFClose);
    ASSERT_NO_FATAL_FAILURE(
        setFields(tif.get(), 19, 19, 3, 8, SAMPLEFORMAT_UINT));
    ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_TILEWIDTH, 16), 1);
    ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_TILELENGTH, 16), 1);
    ASSERT_EQ(
        TIFFWriteBufferSetup(tif.get(), rawBuffer.data(), rawBuffer.size()), 1);
    std::array<uint8_t, 768> pixels{};
    for (uint32_t tile = 0; tile < 4; ++tile)
    {
        for (size_t i = 0; i < pixels.size(); ++i)
        {
            pixels[i] = expectedRgb(i + tile);
        }
        ASSERT_EQ(TIFFWriteEncodedTile(tif.get(), tile, pixels.data(), -1),
                  static_cast<tmsize_t>(pixels.size()));
    }
    ASSERT_EQ(TIFFWriteDirectory(tif.get()), 1);
    tif.reset();
    tif.reset(mem.open("r"));
    ASSERT_NE(tif, nullptr);
    std::array<uint8_t, 2> marker{};
    ASSERT_EQ(TIFFReadRawTile(tif.get(), 0, marker.data(), marker.size()), 2);
    EXPECT_EQ(marker, (std::array<uint8_t, 2>{0xff, 0x4f}));
    for (uint32_t tile = 0; tile < 4; ++tile)
    {
        ASSERT_EQ(TIFFReadEncodedTile(tif.get(), tile, pixels.data(), -1),
                  static_cast<tmsize_t>(pixels.size()));
        for (size_t i = 0; i < pixels.size(); ++i)
        {
            EXPECT_EQ(pixels[i], expectedRgb(i + tile));
        }
    }
}

TEST_F(Jpeg2000, LosslessSeparateUnsigned16BitStrips)
{
    MemoryTiff mem;
    TiffPtr tif(mem.open("wl"), TIFFClose);
    ASSERT_NO_FATAL_FAILURE(setFields(tif.get(), 4, 1, 3, 16, SAMPLEFORMAT_UINT,
                                      PLANARCONFIG_SEPARATE));
    ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_ROWSPERSTRIP, 1), 1);
    std::array<uint16_t, 4> pixels{0, 1, 32768, 65532};
    for (uint32_t plane = 0; plane < 3; ++plane)
    {
        ASSERT_EQ(TIFFWriteEncodedStrip(tif.get(), plane, pixels.data(),
                                        sizeof(pixels)),
                  static_cast<tmsize_t>(sizeof(pixels)));
        for (auto &value : pixels)
        {
            ++value;
        }
    }
    ASSERT_EQ(TIFFWriteDirectory(tif.get()), 1);
    tif.reset();
    tif.reset(mem.open("r"));
    ASSERT_NE(tif, nullptr);
    for (uint16_t plane = 0; plane < 3; ++plane)
    {
        ASSERT_EQ(TIFFReadScanline(tif.get(), pixels.data(), 0, plane), 1);
        EXPECT_EQ(pixels, (std::array<uint16_t, 4>{
                              plane, static_cast<uint16_t>(1 + plane),
                              static_cast<uint16_t>(32768 + plane),
                              static_cast<uint16_t>(65532 + plane)}));
    }
}

TEST_F(Jpeg2000, ShortWriteAndOutputFailureCanBeRetried)
{
    MemoryTiff mem;
    ErrorCapture diag;
    TiffPtr tif(mem.open("wl", diag.options()), TIFFClose);
    ASSERT_NO_FATAL_FAILURE(
        setFields(tif.get(), 16, 16, 3, 8, SAMPLEFORMAT_UINT));
    ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_ROWSPERSTRIP, 16), 1);
    std::array<uint8_t, 768> pixels{};
    pixels.fill(123);
    EXPECT_EQ(TIFFWriteEncodedStrip(tif.get(), 0, pixels.data(), 48), -1);
    mem.failWritesAfter(0);
    EXPECT_EQ(TIFFWriteEncodedStrip(tif.get(), 0, pixels.data(), pixels.size()),
              -1);
    mem.resetFaults();
    ASSERT_EQ(TIFFWriteEncodedStrip(tif.get(), 0, pixels.data(), pixels.size()),
              static_cast<tmsize_t>(pixels.size()));
    ASSERT_EQ(TIFFWriteDirectory(tif.get()), 1);
    tif.reset();
    tif.reset(mem.open("r", diag.options()));
    ASSERT_NE(tif, nullptr);
    std::array<uint8_t, 768> readback{};
    ASSERT_EQ(TIFFReadEncodedStrip(tif.get(), 0, readback.data(), -1),
              static_cast<tmsize_t>(readback.size()));
    EXPECT_EQ(readback, pixels);
}

/* With CHUNKY_STRIP_READ_SUPPORT, TIFFReadScanline() on an unmapped file
 * loads a large strip in parts. The codestream must be read whole, or the
 * decoder sees it truncated. MemoryTiff is unmapped by default. */
TEST_F(Jpeg2000, LargeStripScanlinesWithoutMapping)
{
    constexpr uint32_t size = 512;
    MemoryTiff mem;
    TiffPtr tif(mem.open("wl"), TIFFClose);
    ASSERT_NO_FATAL_FAILURE(
        setFields(tif.get(), size, size, 1, 8, SAMPLEFORMAT_UINT));
    ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_ROWSPERSTRIP, size), 1);
    std::vector<uint8_t> pixels(static_cast<size_t>(size) * size);
    uint32_t state = 12345;
    for (auto &pixel : pixels)
    {
        state = state * 1103515245U + 12345U;
        pixel = static_cast<uint8_t>(state >> 16);
    }
    auto input = pixels;
    ASSERT_EQ(TIFFWriteEncodedStrip(tif.get(), 0, input.data(),
                                    static_cast<tmsize_t>(input.size())),
              static_cast<tmsize_t>(input.size()));
    ASSERT_EQ(TIFFWriteDirectory(tif.get()), 1);
    tif.reset();
    tif.reset(mem.open("r"));
    ASSERT_NE(tif, nullptr);
    /* Noise does not compress, so the strip is much larger than the part
     * that a chunked scanline read loads first. */
    ASSERT_GT(TIFFGetStrileByteCount(tif.get(), 0), 64U * 1024U);
    std::vector<uint8_t> row(size);
    for (uint32_t y = 0; y < size; ++y)
    {
        ASSERT_EQ(TIFFReadScanline(tif.get(), row.data(), y, 0), 1) << y;
        ASSERT_TRUE(
            std::equal(row.begin(), row.end(),
                       pixels.begin() + static_cast<std::ptrdiff_t>(y) * size))
            << y;
    }
}

TEST_F(Jpeg2000, RefusedScanlineSkipLeavesImageUnchanged)
{
    MemoryTiff mem;
    ErrorCapture diag;
    TiffPtr tif(mem.open("wl", diag.options()), TIFFClose);
    ASSERT_NO_FATAL_FAILURE(
        setFields(tif.get(), 16, 0, 1, 8, SAMPLEFORMAT_UINT));
    ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_ROWSPERSTRIP, 4), 1);
    std::array<uint8_t, 16> line{};
    for (uint32_t row = 0; row < 4; ++row)
    {
        line.fill(static_cast<uint8_t>(row));
        ASSERT_EQ(TIFFWriteScanline(tif.get(), line.data(), row, 0), 1) << row;
    }
    EXPECT_EQ(TIFFWriteScanline(tif.get(), line.data(), 6, 0), -1);
    uint32_t length = 0;
    ASSERT_EQ(TIFFGetField(tif.get(), TIFFTAG_IMAGELENGTH, &length), 1);
    EXPECT_EQ(length, 4U);
    EXPECT_EQ(TIFFNumberOfStrips(tif.get()), 1U);
    for (uint32_t row = 4; row < 6; ++row)
    {
        line.fill(static_cast<uint8_t>(row));
        ASSERT_EQ(TIFFWriteScanline(tif.get(), line.data(), row, 0), 1) << row;
    }
    ASSERT_EQ(TIFFWriteDirectory(tif.get()), 1);
    tif.reset();
    tif.reset(mem.open("r", diag.options()));
    ASSERT_NE(tif, nullptr);
    ASSERT_EQ(TIFFGetField(tif.get(), TIFFTAG_IMAGELENGTH, &length), 1);
    EXPECT_EQ(length, 6U);
    for (uint32_t row = 0; row < 6; ++row)
    {
        ASSERT_EQ(TIFFReadScanline(tif.get(), line.data(), row, 0), 1) << row;
        EXPECT_EQ(line[0], row);
        EXPECT_EQ(line[15], row);
    }
}

/* Write a 16 x 4 grayscale image in one strip, each sample offset + index. */
void writeGrayStrip(MemoryTiff &mem, uint8_t offset)
{
    TiffPtr tif(mem.open("wl"), TIFFClose);
    ASSERT_NO_FATAL_FAILURE(
        setFields(tif.get(), 16, 4, 1, 8, SAMPLEFORMAT_UINT));
    ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_ROWSPERSTRIP, 4), 1);
    std::array<uint8_t, 64> pixels{};
    for (size_t i = 0; i < pixels.size(); ++i)
    {
        pixels[i] = static_cast<uint8_t>(offset + i);
    }
    ASSERT_EQ(TIFFWriteEncodedStrip(tif.get(), 0, pixels.data(),
                                    static_cast<tmsize_t>(pixels.size())),
              static_cast<tmsize_t>(pixels.size()));
    ASSERT_EQ(TIFFWriteDirectory(tif.get()), 1);
}

/* A read on an r+ handle must not let a later skipped write through: the
 * writer refuses it before changing the image only if the codec offers no
 * seek on a writable handle. */
TEST_F(Jpeg2000, RefusedScanlineSkipAfterReadLeavesImageUnchanged)
{
    MemoryTiff mem;
    ASSERT_NO_FATAL_FAILURE(writeGrayStrip(mem, 0));
    ErrorCapture diag;
    TiffPtr tif(mem.open("r+", diag.options()), TIFFClose);
    ASSERT_NE(tif, nullptr);
    std::array<uint8_t, 16> line{};
    ASSERT_EQ(TIFFReadScanline(tif.get(), line.data(), 0, 0), 1);
    EXPECT_EQ(TIFFWriteScanline(tif.get(), line.data(), 6, 0), -1);
    uint32_t length = 0;
    ASSERT_EQ(TIFFGetField(tif.get(), TIFFTAG_IMAGELENGTH, &length), 1);
    EXPECT_EQ(length, 4U);
    EXPECT_EQ(TIFFNumberOfStrips(tif.get()), 1U);
    tif.reset();
    EXPECT_FALSE(diag.errorsContain("complete strip"));

    tif.reset(mem.open("r", diag.options()));
    ASSERT_NE(tif, nullptr);
    ASSERT_EQ(TIFFGetField(tif.get(), TIFFTAG_IMAGELENGTH, &length), 1);
    EXPECT_EQ(length, 4U);
    std::array<uint8_t, 64> pixels{};
    ASSERT_EQ(TIFFReadEncodedStrip(tif.get(), 0, pixels.data(), -1), 64);
    for (size_t i = 0; i < pixels.size(); ++i)
    {
        EXPECT_EQ(pixels[i], i) << i;
    }
}

/* On a writable handle, scanlines are read in order, including after the
 * strip has been rewritten through the same handle; a forward jump is
 * refused as for the other compressed codecs. */
TEST_F(Jpeg2000, ReadWriteHandleReadsScanlinesInOrder)
{
    MemoryTiff mem;
    ASSERT_NO_FATAL_FAILURE(writeGrayStrip(mem, 0));
    {
        ErrorCapture diag;
        TiffPtr tif(mem.open("r+", diag.options()), TIFFClose);
        ASSERT_NE(tif, nullptr);
        std::array<uint8_t, 16> line{};
        EXPECT_EQ(TIFFReadScanline(tif.get(), line.data(), 2, 0), -1);
        EXPECT_TRUE(diag.errorsContain("does not support random access"));
    }
    {
        TiffPtr tif(mem.open("r+"), TIFFClose);
        ASSERT_NE(tif, nullptr);
        std::array<uint8_t, 64> pixels{};
        for (size_t i = 0; i < pixels.size(); ++i)
        {
            pixels[i] = static_cast<uint8_t>(100 + i);
        }
        ASSERT_EQ(TIFFWriteEncodedStrip(tif.get(), 0, pixels.data(),
                                        static_cast<tmsize_t>(pixels.size())),
                  static_cast<tmsize_t>(pixels.size()));
        std::array<uint8_t, 16> line{};
        for (uint32_t row = 0; row < 4; ++row)
        {
            ASSERT_EQ(TIFFReadScanline(tif.get(), line.data(), row, 0), 1)
                << row;
            EXPECT_EQ(line[0], 100 + row * 16) << row;
            EXPECT_EQ(line[15], 115 + row * 16) << row;
        }
    }
    /* A read-only handle still reads rows in any order. */
    TiffPtr tif(mem.open("r"), TIFFClose);
    ASSERT_NE(tif, nullptr);
    std::array<uint8_t, 16> line{};
    for (uint32_t row : {2U, 0U, 3U})
    {
        ASSERT_EQ(TIFFReadScanline(tif.get(), line.data(), row, 0), 1) << row;
        EXPECT_EQ(line[0], 100 + row * 16) << row;
    }
}

/*
 * The codec's seek only decodes, and is installed on read-only handles.
 * A handle switched to writing with TIFFSetMode() keeps it, and
 * TIFFWriteScanline() used to grow the image and start a strip for a
 * skipped row before the row was refused, leaving the file taller.  It
 * now refuses the row first, as for any compressed data.
 */
TEST_F(Jpeg2000, SkippedScanlineAfterSetModeLeavesImageUnchanged)
{
    MemoryTiff mem;
    ASSERT_NO_FATAL_FAILURE(writeGrayStrip(mem, 0));
    {
        ErrorCapture diag;
        TiffPtr tif(mem.open("r", diag.options()), TIFFClose);
        ASSERT_NE(tif, nullptr);
        TIFFSetMode(tif.get(), O_RDWR);
        std::array<uint8_t, 16> line{};
        EXPECT_EQ(TIFFWriteScanline(tif.get(), line.data(), 6, 0), -1);
        EXPECT_TRUE(diag.errorsContain("does not support random access"));
        uint32_t length = 0;
        ASSERT_EQ(TIFFGetField(tif.get(), TIFFTAG_IMAGELENGTH, &length), 1);
        EXPECT_EQ(length, 4u);
        EXPECT_EQ(TIFFNumberOfStrips(tif.get()), 1u);
        EXPECT_EQ(TIFFFlush(tif.get()), 1);
    }
    TiffPtr tif(mem.open("r"), TIFFClose);
    ASSERT_NE(tif, nullptr);
    uint32_t length = 0;
    ASSERT_EQ(TIFFGetField(tif.get(), TIFFTAG_IMAGELENGTH, &length), 1);
    EXPECT_EQ(length, 4u);
}

TEST_F(Jpeg2000, FullSizeBufferForShortFinalStrip)
{
    MemoryTiff mem;
    TiffPtr tif(mem.open("wl"), TIFFClose);
    ASSERT_NO_FATAL_FAILURE(
        setFields(tif.get(), 16, 10, 1, 8, SAMPLEFORMAT_UINT));
    ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_ROWSPERSTRIP, 8), 1);
    ASSERT_EQ(TIFFStripSize(tif.get()), 128);
    std::array<uint8_t, 128> pixels{};
    for (uint32_t strip = 0; strip < 2; ++strip)
    {
        for (size_t i = 0; i < pixels.size(); ++i)
        {
            pixels[i] = static_cast<uint8_t>(i + size_t{strip} * 7);
        }
        ASSERT_EQ(TIFFWriteEncodedStrip(tif.get(), strip, pixels.data(),
                                        static_cast<tmsize_t>(pixels.size())),
                  static_cast<tmsize_t>(pixels.size()))
            << strip;
    }
    ASSERT_EQ(TIFFWriteDirectory(tif.get()), 1);
    tif.reset();
    tif.reset(mem.open("r"));
    ASSERT_NE(tif, nullptr);
    std::array<uint8_t, 128> readback{};
    ASSERT_EQ(TIFFReadEncodedStrip(tif.get(), 1, readback.data(), -1), 32);
    for (size_t i = 0; i < 32; ++i)
    {
        EXPECT_EQ(readback[i], static_cast<uint8_t>(i + 7)) << i;
    }
}

TEST_F(Jpeg2000, AperioKakaduReadsAndWritesRgb)
{
    ASSERT_TRUE(TIFFIsCODECConfigured(COMPRESSION_APERIO_JP2000_KAKADU));
    MemoryTiff mem;
    TiffPtr tif(mem.open("wl"), TIFFClose);
    for (int dir = 0; dir < 2; ++dir)
    {
        ASSERT_NO_FATAL_FAILURE(
            setFields(tif.get(), 16, 16, 3, 8, SAMPLEFORMAT_UINT));
        ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_COMPRESSION,
                               COMPRESSION_APERIO_JP2000_KAKADU),
                  1);
        ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_ROWSPERSTRIP, 16), 1);
        if (dir == 0)
        {
            /* An independently encoded RGB codestream with MCT. */
            auto raw = rgb;
            ASSERT_EQ(TIFFWriteRawStrip(tif.get(), 0, raw.data(), raw.size()),
                      static_cast<tmsize_t>(raw.size()));
        }
        else
        {
            std::array<uint8_t, 768> pixels{};
            for (size_t i = 0; i < pixels.size(); ++i)
            {
                pixels[i] = expectedRgb(i + 1);
            }
            ASSERT_EQ(
                TIFFWriteEncodedStrip(tif.get(), 0, pixels.data(),
                                      static_cast<tmsize_t>(pixels.size())),
                static_cast<tmsize_t>(pixels.size()));
        }
        ASSERT_EQ(TIFFWriteDirectory(tif.get()), 1);
    }
    tif.reset();
    tif.reset(mem.open("r"));
    ASSERT_NE(tif, nullptr);
    for (size_t dir = 0; dir < 2; ++dir)
    {
        uint16_t compression = 0;
        ASSERT_EQ(TIFFGetField(tif.get(), TIFFTAG_COMPRESSION, &compression),
                  1);
        EXPECT_EQ(compression, COMPRESSION_APERIO_JP2000_KAKADU);
        std::array<uint8_t, 768> pixels{};
        ASSERT_EQ(TIFFReadEncodedStrip(tif.get(), 0, pixels.data(), -1),
                  static_cast<tmsize_t>(pixels.size()));
        for (size_t i = 0; i < pixels.size(); ++i)
        {
            EXPECT_EQ(pixels[i], expectedRgb(i + dir)) << dir << ", " << i;
        }
        if (dir == 0)
        {
            ASSERT_EQ(TIFFReadDirectory(tif.get()), 1);
        }
    }
}

TEST_F(Jpeg2000, AperioKakaduWritesOnlyEightBitContiguousRgb)
{
    struct Layout
    {
        uint16_t samples;
        uint16_t bits;
        uint16_t format;
        uint16_t planar;
    };
    for (const Layout &layout :
         {Layout{1, 8, SAMPLEFORMAT_UINT, PLANARCONFIG_CONTIG},
          Layout{3, 16, SAMPLEFORMAT_UINT, PLANARCONFIG_CONTIG},
          Layout{3, 8, SAMPLEFORMAT_INT, PLANARCONFIG_CONTIG},
          Layout{3, 8, SAMPLEFORMAT_UINT, PLANARCONFIG_SEPARATE}})
    {
        MemoryTiff mem;
        ErrorCapture diag;
        TiffPtr tif(mem.open("wl", diag.options()), TIFFClose);
        ASSERT_NO_FATAL_FAILURE(setFields(tif.get(), 4, 4, layout.samples,
                                          layout.bits, layout.format,
                                          layout.planar));
        ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_COMPRESSION,
                               COMPRESSION_APERIO_JP2000_KAKADU),
                  1);
        ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_ROWSPERSTRIP, 4), 1);
        std::array<uint8_t, 96> pixels{};
        const tmsize_t size = TIFFStripSize(tif.get());
        ASSERT_LE(size, static_cast<tmsize_t>(pixels.size()));
        EXPECT_EQ(TIFFWriteEncodedStrip(tif.get(), 0, pixels.data(), size), -1)
            << layout.samples << ", " << layout.bits;
        EXPECT_TRUE(diag.errorsContain("Aperio Kakadu JPEG 2000"));
    }
}

/* Bio-Formats and libvips write compression 33004 with raw J2K codestreams,
 * which decode like 34712. */
TEST_F(Jpeg2000, BioFormatsReadsLikeJp2000)
{
    ASSERT_TRUE(TIFFIsCODECConfigured(COMPRESSION_JP2000_BIOFORMATS));
    MemoryTiff mem;
    TiffPtr tif(mem.open("wl"), TIFFClose);
    ASSERT_NO_FATAL_FAILURE(
        setFields(tif.get(), 16, 16, 3, 8, SAMPLEFORMAT_UINT));
    ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_COMPRESSION,
                           COMPRESSION_JP2000_BIOFORMATS),
              1);
    ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_ROWSPERSTRIP, 16), 1);
    auto raw = rgb;
    ASSERT_EQ(TIFFWriteRawStrip(tif.get(), 0, raw.data(), raw.size()),
              static_cast<tmsize_t>(raw.size()));
    ASSERT_EQ(TIFFWriteDirectory(tif.get()), 1);
    tif.reset();
    tif.reset(mem.open("r"));
    ASSERT_NE(tif, nullptr);
    uint16_t compression = 0;
    ASSERT_EQ(TIFFGetField(tif.get(), TIFFTAG_COMPRESSION, &compression), 1);
    EXPECT_EQ(compression, COMPRESSION_JP2000_BIOFORMATS);
    std::array<uint8_t, 768> pixels{};
    ASSERT_EQ(TIFFReadEncodedStrip(tif.get(), 0, pixels.data(), -1),
              static_cast<tmsize_t>(pixels.size()));
    for (size_t i = 0; i < pixels.size(); ++i)
    {
        EXPECT_EQ(pixels[i], expectedRgb(i)) << i;
    }
}

/* 33004 means JPEG 2000 to Bio-Formats and JPEG to Aperio, so libtiff
 * does not write it. */
TEST_F(Jpeg2000, BioFormatsIsNotWritten)
{
    MemoryTiff mem;
    ErrorCapture diag;
    TiffPtr tif(mem.open("wl", diag.options()), TIFFClose);
    ASSERT_NO_FATAL_FAILURE(
        setFields(tif.get(), 16, 16, 3, 8, SAMPLEFORMAT_UINT));
    ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_COMPRESSION,
                           COMPRESSION_JP2000_BIOFORMATS),
              1);
    ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_ROWSPERSTRIP, 16), 1);
    std::array<uint8_t, 768> pixels{};
    EXPECT_EQ(TIFFWriteEncodedStrip(tif.get(), 0, pixels.data(),
                                    static_cast<tmsize_t>(pixels.size())),
              -1);
    EXPECT_TRUE(diag.errorsContain("JPEG 2000 compression 33004"));
}

TEST_F(Jpeg2000, DecodesJp2BoxedCodestreams)
{
    struct Variant
    {
        const char *name;
        size_t offset;
        uint8_t value;
        bool decodes;
    };
    /* Patches to the sRGB colour specification of the boxed rgb image.
     * OpenJPEG converts none of the other colour spaces, so a JP2 colour
     * specification must match the TIFF photometric: RGB here. */
    for (const Variant &variant : {
             Variant{"sRGB", jp2EnumCs, 16, true},
             Variant{"sYCC", jp2EnumCs, 18, false},
             Variant{"CMYK", jp2EnumCs, 12, false},
             Variant{"CIELab", jp2EnumCs, 14, false},
             Variant{"greyscale", jp2EnumCs, 17, false},
             Variant{"ICC profile", jp2Method, 2, false},
         })
    {
        SCOPED_TRACE(variant.name);
        std::vector<uint8_t> jp2(jp2Header.begin(), jp2Header.end());
        jp2.insert(jp2.end(), rgb.begin(), rgb.end());
        ASSERT_EQ(jp2[jp2Method], 1);  /* enumerated colour space */
        ASSERT_EQ(jp2[jp2EnumCs], 16); /* sRGB */
        jp2[variant.offset] = variant.value;
        MemoryTiff mem;
        ErrorCapture diag;
        TiffPtr tif(mem.open("wl", diag.options()), TIFFClose);
        ASSERT_NO_FATAL_FAILURE(
            setFields(tif.get(), 16, 16, 3, 8, SAMPLEFORMAT_UINT));
        ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_ROWSPERSTRIP, 16), 1);
        ASSERT_EQ(TIFFWriteRawStrip(tif.get(), 0, jp2.data(),
                                    static_cast<tmsize_t>(jp2.size())),
                  static_cast<tmsize_t>(jp2.size()));
        tif.reset();
        tif.reset(mem.open("r", diag.options()));
        ASSERT_NE(tif, nullptr);
        std::array<uint8_t, 768> pixels{};
        if (variant.decodes)
        {
            ASSERT_EQ(TIFFReadEncodedStrip(tif.get(), 0, pixels.data(), -1),
                      static_cast<tmsize_t>(pixels.size()));
            for (size_t i = 0; i < pixels.size(); ++i)
            {
                EXPECT_EQ(pixels[i], expectedRgb(i)) << i;
            }
        }
        else
        {
            EXPECT_EQ(TIFFReadEncodedStrip(tif.get(), 0, pixels.data(), -1),
                      -1);
            EXPECT_TRUE(diag.errorsContain("JP2 colour specification"));
        }
    }
}

TEST_F(Jpeg2000, GreyJp2MatchesMinIsBlackAndSeparatePlanes)
{
    struct Layout
    {
        const char *name;
        uint16_t samples;
        uint16_t photometric;
        uint16_t planar;
        bool decodes;
    };
    for (const Layout &layout : {
             Layout{"MinIsBlack", 1, PHOTOMETRIC_MINISBLACK,
                    PLANARCONFIG_CONTIG, true},
             Layout{"RGB planes", 3, PHOTOMETRIC_RGB, PLANARCONFIG_SEPARATE,
                    true},
             /* JP2 greyscale is min-is-black. */
             Layout{"MinIsWhite", 1, PHOTOMETRIC_MINISWHITE,
                    PLANARCONFIG_CONTIG, false},
         })
    {
        SCOPED_TRACE(layout.name);
        MemoryTiff mem;
        ErrorCapture diag;
        TiffPtr tif(mem.open("wl", diag.options()), TIFFClose);
        ASSERT_NO_FATAL_FAILURE(setFields(tif.get(), 16, 4, layout.samples, 8,
                                          SAMPLEFORMAT_UINT, layout.planar));
        ASSERT_EQ(
            TIFFSetField(tif.get(), TIFFTAG_PHOTOMETRIC, layout.photometric),
            1);
        ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_ROWSPERSTRIP, 4), 1);
        auto raw = greyJp2;
        for (uint32_t strip = 0; strip < layout.samples; ++strip)
        {
            ASSERT_EQ(TIFFWriteRawStrip(tif.get(), strip, raw.data(),
                                        static_cast<tmsize_t>(raw.size())),
                      static_cast<tmsize_t>(raw.size()));
        }
        tif.reset();
        tif.reset(mem.open("r", diag.options()));
        ASSERT_NE(tif, nullptr);
        std::array<uint8_t, 64> pixels{};
        for (uint32_t strip = 0; strip < layout.samples; ++strip)
        {
            if (layout.decodes)
            {
                ASSERT_EQ(
                    TIFFReadEncodedStrip(tif.get(), strip, pixels.data(), -1),
                    64);
                for (size_t i = 0; i < pixels.size(); ++i)
                {
                    EXPECT_EQ(pixels[i], i) << strip << ", " << i;
                }
            }
            else
            {
                EXPECT_EQ(
                    TIFFReadEncodedStrip(tif.get(), strip, pixels.data(), -1),
                    -1);
                EXPECT_TRUE(diag.errorsContain("JP2 colour specification"));
            }
        }
    }
}

TEST_F(Jpeg2000, RejectsTruncatedJp2Boxes)
{
    /* The signature alone, and the boxes without a codestream. */
    for (size_t size : {size_t{12}, jp2Header.size()})
    {
        SCOPED_TRACE(size);
        std::vector<uint8_t> jp2(jp2Header.begin(),
                                 jp2Header.begin() +
                                     static_cast<std::ptrdiff_t>(size));
        MemoryTiff mem;
        ErrorCapture diag;
        TiffPtr tif(mem.open("wl", diag.options()), TIFFClose);
        ASSERT_NO_FATAL_FAILURE(
            setFields(tif.get(), 16, 16, 3, 8, SAMPLEFORMAT_UINT));
        ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_ROWSPERSTRIP, 16), 1);
        ASSERT_EQ(TIFFWriteRawStrip(tif.get(), 0, jp2.data(),
                                    static_cast<tmsize_t>(jp2.size())),
                  static_cast<tmsize_t>(jp2.size()));
        tif.reset();
        tif.reset(mem.open("r", diag.options()));
        ASSERT_NE(tif, nullptr);
        std::array<uint8_t, 768> pixels{};
        EXPECT_EQ(TIFFReadEncodedStrip(tif.get(), 0, pixels.data(), -1), -1);
        EXPECT_TRUE(diag.errorsContain("Cannot decode JPEG 2000 strile"));
    }
}

/* TIFFWriteScanline() passes TIFFScanlineSize() bytes, a 1/v share of a row
 * of data units, as the core does for the other codecs. The strips are those
 * that TIFFWriteEncodedStrip() writes, and decode to the data units. */
TEST_F(Jpeg2000, YCbCrScanlineWritesRoundTrip)
{
    constexpr uint32_t width = 16;
    constexpr uint32_t height = 8;
    constexpr uint32_t rowsPerStrip = 4;
    constexpr uint32_t strips = height / rowsPerStrip;
    for (uint16_t v : {1, 2})
    {
        SCOPED_TRACE(testing::Message() << "2x" << v);
        const std::vector<uint8_t> data =
            packYCbCr(width, rowsPerStrip, 2, v, 8, -1);
        MemoryTiff byScanline;
        MemoryTiff byStrip;
        {
            TiffPtr tif(byScanline.open("wl"), TIFFClose);
            ASSERT_NO_FATAL_FAILURE(
                setYCbCrFields(tif.get(), width, height, 8, 2, v));
            ASSERT_EQ(
                TIFFSetField(tif.get(), TIFFTAG_ROWSPERSTRIP, rowsPerStrip), 1);
            const tmsize_t scanline = TIFFScanlineSize(tif.get());
            ASSERT_EQ(static_cast<size_t>(scanline) * rowsPerStrip,
                      data.size());
            std::vector<uint8_t> row(static_cast<size_t>(scanline));
            for (uint32_t y = 0; y < height; ++y)
            {
                const size_t offset =
                    static_cast<size_t>(y % rowsPerStrip) * row.size();
                std::copy_n(data.begin() + static_cast<std::ptrdiff_t>(offset),
                            row.size(), row.begin());
                ASSERT_EQ(TIFFWriteScanline(tif.get(), row.data(), y, 0), 1)
                    << y;
            }
        }
        {
            TiffPtr tif(byStrip.open("wl"), TIFFClose);
            ASSERT_NO_FATAL_FAILURE(
                setYCbCrFields(tif.get(), width, height, 8, 2, v));
            ASSERT_EQ(
                TIFFSetField(tif.get(), TIFFTAG_ROWSPERSTRIP, rowsPerStrip), 1);
            for (uint32_t s = 0; s < strips; ++s)
            {
                std::vector<uint8_t> strip(data);
                ASSERT_EQ(
                    TIFFWriteEncodedStrip(tif.get(), s, strip.data(),
                                          static_cast<tmsize_t>(strip.size())),
                    static_cast<tmsize_t>(strip.size()))
                    << s;
            }
        }
        TiffPtr scan(byScanline.open("r"), TIFFClose);
        TiffPtr reference(byStrip.open("r"), TIFFClose);
        ASSERT_NE(scan, nullptr);
        ASSERT_NE(reference, nullptr);
        for (uint32_t s = 0; s < strips; ++s)
        {
            const tmsize_t size = TIFFRawStripSize(reference.get(), s);
            ASSERT_GT(size, 0) << s;
            ASSERT_EQ(TIFFRawStripSize(scan.get(), s), size) << s;
            std::vector<uint8_t> expected(static_cast<size_t>(size));
            std::vector<uint8_t> actual(static_cast<size_t>(size));
            ASSERT_EQ(
                TIFFReadRawStrip(reference.get(), s, expected.data(), size),
                size);
            ASSERT_EQ(TIFFReadRawStrip(scan.get(), s, actual.data(), size),
                      size);
            EXPECT_EQ(actual, expected) << s;
        }
        std::vector<uint8_t> out(
            static_cast<size_t>(TIFFStripSize(scan.get())));
        for (uint32_t s = 0; s < strips; ++s)
        {
            ASSERT_EQ(TIFFReadEncodedStrip(scan.get(), s, out.data(), -1),
                      static_cast<tmsize_t>(data.size()))
                << s;
            EXPECT_TRUE(std::equal(data.begin(), data.end(), out.begin())) << s;
        }
    }
}

TEST_F(Jpeg2000, YCbCrWritesChromaAtSubsamplingFactors)
{
    for (uint16_t h : {1, 2, 4})
    {
        for (uint16_t v : {1, 2, 4})
        {
            MemoryTiff mem;
            TiffPtr tif(mem.open("wl"), TIFFClose);
            ASSERT_NO_FATAL_FAILURE(setYCbCrFields(tif.get(), 13, 10, 8, h, v));
            ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_ROWSPERSTRIP, 10), 1);
            const std::vector<uint8_t> data = packYCbCr(13, 10, h, v, 8, 0xEE);
            ASSERT_EQ(TIFFWriteEncodedStrip(tif.get(), 0,
                                            const_cast<uint8_t *>(data.data()),
                                            static_cast<tmsize_t>(data.size())),
                      static_cast<tmsize_t>(data.size()))
                << h << "x" << v;
            tif.reset();
            tif.reset(mem.open("r"));
            ASSERT_NE(tif, nullptr);
            const tmsize_t size = TIFFRawStripSize(tif.get(), 0);
            ASSERT_GT(size, 44 + 6);
            std::vector<uint8_t> raw(static_cast<size_t>(size));
            ASSERT_EQ(TIFFReadRawStrip(tif.get(), 0, raw.data(), size), size);
            EXPECT_EQ((raw[40] << 8) | raw[41], 3) << h << "x" << v;
            const auto factors = sizFactors(raw.data());
            const std::pair<uint8_t, uint8_t> luma(1, 1);
            const std::pair<uint8_t, uint8_t> chroma(h, v);
            EXPECT_EQ(factors[0], luma);
            EXPECT_EQ(factors[1], chroma) << h << "x" << v;
            EXPECT_EQ(factors[2], chroma) << h << "x" << v;
        }
    }
}

TEST_F(Jpeg2000, SampleGeneratorsReachExtremes)
{
    for (uint16_t bits : {8, 16})
    {
        const uint32_t max = (1U << bits) - 1U;
        const uint32_t y[2] = {sampleY(0, 0, bits), sampleY(1, 0, bits)};
        const uint32_t cb[2] = {sampleCb(0, 0, bits), sampleCb(1, 0, bits)};
        const uint32_t cr[2] = {sampleCr(0, 0, bits), sampleCr(1, 0, bits)};
        for (const uint32_t *g : {y, cb, cr})
        {
            EXPECT_EQ(std::min(g[0], g[1]), 0U) << bits;
            EXPECT_EQ(std::max(g[0], g[1]), max) << bits;
        }
        EXPECT_NE(cb[0], cr[0]) << bits;
    }
}

/* A full-resolution codestream in a subsampled YCbCr strip must be refused,
 * not decoded into a buffer sized for the packed data units. */
TEST_F(Jpeg2000, YCbCrFullResolutionCodestreamIsNotOverrun)
{
    for (uint16_t bits : {8, 16})
    {
        MemoryTiff source;
        TiffPtr src(source.open("wl"), TIFFClose);
        ASSERT_NO_FATAL_FAILURE(
            setFields(src.get(), 8, 8, 3, bits, SAMPLEFORMAT_UINT));
        ASSERT_EQ(TIFFSetField(src.get(), TIFFTAG_ROWSPERSTRIP, 8), 1);
        const tmsize_t size = TIFFStripSize(src.get());
        std::vector<uint8_t> pixels(static_cast<size_t>(size));
        for (size_t i = 0; i < pixels.size(); ++i)
        {
            pixels[i] = static_cast<uint8_t>(i * 7);
        }
        ASSERT_EQ(TIFFWriteEncodedStrip(src.get(), 0, pixels.data(), size),
                  size);
        src.reset();
        src.reset(source.open("r"));
        ASSERT_NE(src, nullptr);
        const tmsize_t rawSize = TIFFRawStripSize(src.get(), 0);
        ASSERT_GT(rawSize, 0);
        std::vector<uint8_t> raw(static_cast<size_t>(rawSize));
        ASSERT_EQ(TIFFReadRawStrip(src.get(), 0, raw.data(), rawSize), rawSize);

        MemoryTiff mem;
        TiffPtr tif(mem.open("wl"), TIFFClose);
        ASSERT_NO_FATAL_FAILURE(setYCbCrFields(tif.get(), 8, 8, bits, 2, 2));
        ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_ROWSPERSTRIP, 8), 1);
        ASSERT_EQ(TIFFWriteRawStrip(tif.get(), 0, raw.data(), rawSize),
                  rawSize);
        ASSERT_EQ(TIFFWriteDirectory(tif.get()), 1);
        tif.reset();
        ErrorCapture diag;
        tif.reset(mem.open("r", diag.options()));
        ASSERT_NE(tif, nullptr);
        std::vector<uint8_t> out(static_cast<size_t>(TIFFStripSize(tif.get())));
        EXPECT_EQ(TIFFReadEncodedStrip(tif.get(), 0, out.data(), -1), -1)
            << bits;
        EXPECT_TRUE(diag.errorsContain("Codestream components do not match"))
            << bits;
    }
}

TEST_F(Jpeg2000, YCbCrWriteRefusesUnsupportedLayouts)
{
    enum Case
    {
        OneSample,
        Separate,
        SignedSamples,
        Scanline
    };
    for (Case c : {OneSample, Separate, SignedSamples, Scanline})
    {
        MemoryTiff mem;
        ErrorCapture diag;
        TiffPtr tif(mem.open("wl", diag.options()), TIFFClose);
        /* A 6-pixel row of 2 x 4 data units is 30 bytes, which the core
         * truncates to 7-byte scanlines: four of them are not a row of data
         * units. */
        ASSERT_NO_FATAL_FAILURE(setYCbCrFields(tif.get(), c == Scanline ? 6 : 8,
                                               8, 8, 2, c == Scanline ? 4 : 1));
        ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_ROWSPERSTRIP, 8), 1);
        if (c == OneSample)
        {
            ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_SAMPLESPERPIXEL, 1), 1);
        }
        else if (c == Separate)
        {
            ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_PLANARCONFIG,
                                   PLANARCONFIG_SEPARATE),
                      1);
        }
        else if (c == SignedSamples)
        {
            ASSERT_EQ(
                TIFFSetField(tif.get(), TIFFTAG_SAMPLEFORMAT, SAMPLEFORMAT_INT),
                1);
        }
        std::array<uint8_t, 512> buffer{};
        if (c == Scanline)
        {
            EXPECT_EQ(TIFFWriteScanline(tif.get(), buffer.data(), 0, 0), -1);
            EXPECT_TRUE(diag.errorsContain("cannot be written by scanline"));
        }
        else
        {
            const tmsize_t size = std::min<tmsize_t>(
                TIFFStripSize(tif.get()), static_cast<tmsize_t>(buffer.size()));
            EXPECT_EQ(TIFFWriteEncodedStrip(tif.get(), 0, buffer.data(), size),
                      -1)
                << c;
        }
        if (c != OneSample)
        {
            EXPECT_TRUE(diag.errorsContain("YCbCr")) << c;
        }
    }
}

/* Write height rows of 16-pixel, 8-bit 2 x 2 YCbCr by scanline, starting
 * with ImageLength set to initialLength (0 lets the writes grow it).
 * writes[y] receives each TIFFWriteScanline() result. */
void writeYCbCrScanlines(TIFF *tif, uint32_t initialLength, uint32_t height,
                         uint32_t rowsPerStrip, std::vector<int> &writes)
{
    ASSERT_NO_FATAL_FAILURE(setYCbCrFields(tif, 16, initialLength, 8, 2, 2));
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, rowsPerStrip), 1);
    const std::vector<uint8_t> data = packYCbCr(16, height, 2, 2, 8, -1);
    std::vector<uint8_t> row(24);
    writes = std::vector<int>(height);
    for (uint32_t y = 0; y < height; ++y)
    {
        const size_t offset = static_cast<size_t>(y) * row.size();
        std::copy_n(data.begin() + static_cast<std::ptrdiff_t>(offset),
                    row.size(), row.begin());
        writes[y] = TIFFWriteScanline(tif, row.data(), y, 0);
    }
}

/* ImageLength may grow as scanlines are written, so a short last strip is
 * not known to be final until it is flushed: its rows are accepted. */
TEST_F(Jpeg2000, YCbCrScanlinesGrowImageLength)
{
    for (const uint32_t height : {8U, 16U})
    {
        SCOPED_TRACE(height);
        MemoryTiff mem;
        {
            TiffPtr tif(mem.open("wl"), TIFFClose);
            std::vector<int> writes;
            ASSERT_NO_FATAL_FAILURE(
                writeYCbCrScanlines(tif.get(), 0, height, 8, writes));
            EXPECT_EQ(writes, std::vector<int>(height, 1));
            EXPECT_EQ(TIFFFlush(tif.get()), 1);
        }
        TiffPtr tif(mem.open("r"), TIFFClose);
        ASSERT_NE(tif, nullptr);
        const std::vector<uint8_t> expected =
            packYCbCr(16, height, 2, 2, 8, -1);
        const size_t stripBytes = expected.size() / (height / 8);
        for (uint32_t strip = 0; strip < height / 8; ++strip)
        {
            std::vector<uint8_t> decoded(stripBytes);
            ASSERT_EQ(TIFFReadEncodedStrip(tif.get(), strip, decoded.data(),
                                           static_cast<tmsize_t>(stripBytes)),
                      static_cast<tmsize_t>(stripBytes));
            EXPECT_TRUE(
                std::equal(decoded.begin(), decoded.end(),
                           expected.begin() +
                               static_cast<std::ptrdiff_t>(strip * stripBytes)))
                << strip;
        }
    }
}

/* A full strip of RowsPerStrip rows, when RowsPerStrip is not a multiple of
 * the vertical factor, can never be completed by scanlines: the write of its
 * first row is refused, leaving no pending strip, so the strip can then be
 * written whole. In a growing image, a strip becomes full only at its last
 * row. */
TEST_F(Jpeg2000, YCbCrScanlineWriteRefusesFullOddStrip)
{
    {
        MemoryTiff mem;
        ErrorCapture diag;
        TiffPtr tif(mem.open("wl", diag.options()), TIFFClose);
        std::vector<int> writes;
        ASSERT_NO_FATAL_FAILURE(
            writeYCbCrScanlines(tif.get(), 6, 1, 3, writes));
        EXPECT_EQ(writes[0], -1);
        EXPECT_TRUE(diag.errorsContain("not a multiple of 2"));
        /* The 3 rows need two rows of data units, 96 bytes. */
        std::vector<uint8_t> whole = packYCbCr(16, 3, 2, 2, 8, -1);
        ASSERT_EQ(whole.size(), 96U);
        EXPECT_EQ(TIFFWriteEncodedStrip(tif.get(), 0, whole.data(),
                                        static_cast<tmsize_t>(whole.size())),
                  static_cast<tmsize_t>(whole.size()));
        EXPECT_EQ(TIFFFlush(tif.get()), 1);
    }
    {
        MemoryTiff mem;
        ErrorCapture diag;
        TiffPtr tif(mem.open("wl", diag.options()), TIFFClose);
        std::vector<int> writes;
        ASSERT_NO_FATAL_FAILURE(
            writeYCbCrScanlines(tif.get(), 0, 3, 3, writes));
        EXPECT_EQ(writes, (std::vector<int>{1, 1, -1}));
        EXPECT_TRUE(diag.errorsContain("not a multiple of 2"));
    }
}

/* A short final strip whose row count is not a multiple of the vertical
 * factor cannot be completed by scanlines, but it is only known to be final
 * when it is flushed, which fails and says why. */
TEST_F(Jpeg2000, YCbCrScanlineShortFinalStripFailsAtFlush)
{
    MemoryTiff mem;
    ErrorCapture diag;
    TiffPtr tif(mem.open("wl", diag.options()), TIFFClose);
    std::vector<int> writes;
    ASSERT_NO_FATAL_FAILURE(writeYCbCrScanlines(tif.get(), 9, 9, 8, writes));
    EXPECT_EQ(writes, std::vector<int>(9, 1));
    EXPECT_EQ(TIFFFlush(tif.get()), 0);
    EXPECT_TRUE(diag.errorsContain("final strip's row count, 1, is not a "
                                   "multiple of 2"));
}

/* With 4 x 4 subsampling, a 12-pixel row of data units is 54 bytes, which
 * the core truncates to 13-byte scanlines: four of them are not a row of
 * data units, so sequential reads would drift from where a seek lands.
 * Scanline reads are refused, as scanline writes are; whole strips still
 * decode. */
TEST_F(Jpeg2000, YCbCrScanlineReadRefusedWhenScanlinesDoNotAddUp)
{
    const std::vector<uint8_t> data = packYCbCr(12, 8, 4, 4, 8, -1);
    MemoryTiff mem;
    {
        TiffPtr tif(mem.open("wl"), TIFFClose);
        ASSERT_NO_FATAL_FAILURE(setYCbCrFields(tif.get(), 12, 8, 8, 4, 4));
        ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_ROWSPERSTRIP, 8), 1);
        ASSERT_EQ(TIFFStripSize(tif.get()), 108);
        ASSERT_EQ(TIFFScanlineSize(tif.get()), 13);
        ASSERT_EQ(TIFFWriteEncodedStrip(tif.get(), 0,
                                        const_cast<uint8_t *>(data.data()),
                                        static_cast<tmsize_t>(data.size())),
                  static_cast<tmsize_t>(data.size()));
    }
    for (const uint32_t row : {0U, 4U})
    {
        SCOPED_TRACE(row);
        ErrorCapture diag;
        TiffPtr tif(mem.open("r", diag.options()), TIFFClose);
        ASSERT_NE(tif, nullptr);
        std::array<uint8_t, 13> line{};
        EXPECT_EQ(TIFFReadScanline(tif.get(), line.data(), row, 0), -1);
        EXPECT_TRUE(diag.errorsContain("cannot be read by scanline"));
    }
    TiffPtr tif(mem.open("r"), TIFFClose);
    ASSERT_NE(tif, nullptr);
    std::vector<uint8_t> strip(data.size());
    ASSERT_EQ(TIFFReadEncodedStrip(tif.get(), 0, strip.data(),
                                   static_cast<tmsize_t>(strip.size())),
              static_cast<tmsize_t>(strip.size()));
    EXPECT_EQ(strip, data);
}

/* Encode width x height packed YCbCr, with replicated padding, as one 34712
 * strip and return its raw codestream. */
void encodeYCbCr(uint32_t width, uint32_t height, uint16_t subX, uint16_t subY,
                 uint16_t bits, std::vector<uint8_t> &raw)
{
    MemoryTiff mem;
    TiffPtr tif(mem.open("wl"), TIFFClose);
    ASSERT_NO_FATAL_FAILURE(
        setYCbCrFields(tif.get(), width, height, bits, subX, subY));
    ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_ROWSPERSTRIP, height), 1);
    const std::vector<uint8_t> data =
        packYCbCr(width, height, subX, subY, bits, -1);
    ASSERT_EQ(TIFFWriteEncodedStrip(tif.get(), 0,
                                    const_cast<uint8_t *>(data.data()),
                                    static_cast<tmsize_t>(data.size())),
              static_cast<tmsize_t>(data.size()));
    tif.reset();
    tif.reset(mem.open("r"));
    ASSERT_NE(tif, nullptr);
    const tmsize_t size = TIFFRawStripSize(tif.get(), 0);
    ASSERT_GT(size, 0);
    std::vector<uint8_t> out(static_cast<size_t>(size));
    ASSERT_EQ(TIFFReadRawStrip(tif.get(), 0, out.data(), size), size);
    raw = std::move(out);
}

/* Store raw as the single strip, or the single width x height tile, of a
 * 3-sample directory and decode it. Photometric YCbCr uses the given
 * subsampling factors. */
void decodeRaw(const std::vector<uint8_t> &raw, uint32_t width, uint32_t height,
               uint16_t photometric, uint16_t compression, uint16_t subX,
               uint16_t subY, ErrorCapture &diag, std::vector<uint8_t> &out,
               tmsize_t &result, uint16_t bits = 8, bool tiled = false)
{
    MemoryTiff mem;
    TiffPtr tif(mem.open("wl"), TIFFClose);
    if (photometric == PHOTOMETRIC_YCBCR)
    {
        ASSERT_NO_FATAL_FAILURE(
            setYCbCrFields(tif.get(), width, height, bits, subX, subY));
    }
    else
    {
        ASSERT_NO_FATAL_FAILURE(
            setFields(tif.get(), width, height, 3, bits, SAMPLEFORMAT_UINT));
    }
    ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_COMPRESSION, compression), 1);
    std::vector<uint8_t> data(raw);
    if (tiled)
    {
        ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_TILEWIDTH, width), 1);
        ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_TILELENGTH, height), 1);
        ASSERT_EQ(TIFFWriteRawTile(tif.get(), 0, data.data(),
                                   static_cast<tmsize_t>(data.size())),
                  static_cast<tmsize_t>(data.size()));
    }
    else
    {
        ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_ROWSPERSTRIP, height), 1);
        ASSERT_EQ(TIFFWriteRawStrip(tif.get(), 0, data.data(),
                                    static_cast<tmsize_t>(data.size())),
                  static_cast<tmsize_t>(data.size()));
    }
    tif.reset();
    tif.reset(mem.open("r", diag.options()));
    ASSERT_NE(tif, nullptr);
    ASSERT_EQ(TIFFIsTiled(tif.get()), tiled ? 1 : 0);
    std::vector<uint8_t> buffer(static_cast<size_t>(
        tiled ? TIFFTileSize(tif.get()) : TIFFStripSize(tif.get())));
    result = tiled ? TIFFReadEncodedTile(tif.get(), 0, buffer.data(), -1)
                   : TIFFReadEncodedStrip(tif.get(), 0, buffer.data(), -1);
    out = std::move(buffer);
}

uint32_t getBigEndian32(const std::vector<uint8_t> &data, size_t offset)
{
    return (static_cast<uint32_t>(data[offset]) << 24) |
           (static_cast<uint32_t>(data[offset + 1]) << 16) |
           (static_cast<uint32_t>(data[offset + 2]) << 8) |
           static_cast<uint32_t>(data[offset + 3]);
}

void putBigEndian32(std::vector<uint8_t> &data, size_t offset, uint32_t value)
{
    data[offset] = static_cast<uint8_t>(value >> 24);
    data[offset + 1] = static_cast<uint8_t>((value >> 16) & 0xFFU);
    data[offset + 2] = static_cast<uint8_t>((value >> 8) & 0xFFU);
    data[offset + 3] = static_cast<uint8_t>(value & 0xFFU);
}

/* Offsets in a raw codestream's SIZ marker. */
constexpr size_t sizXsiz = 8;
constexpr size_t sizXOsiz = 16;
constexpr size_t sizXRsiz0 = 43;
/* Offset of the codestream box length in jp2Header. */
constexpr size_t jp2CodestreamLength = 77;

TEST_F(Jpeg2000, YCbCrRoundTripsStrips)
{
    constexpr uint32_t width = 13;
    constexpr uint32_t height = 10;
    constexpr uint32_t rowsPerStrip = 4;
    for (uint16_t bits : {8, 16})
    {
        for (uint16_t h : {1, 2, 4})
        {
            for (uint16_t v : {1, 2, 4})
            {
                SCOPED_TRACE(testing::Message()
                             << bits << "-bit " << h << "x" << v);
                MemoryTiff mem;
                TiffPtr tif(mem.open("wl"), TIFFClose);
                ASSERT_NO_FATAL_FAILURE(
                    setYCbCrFields(tif.get(), width, height, bits, h, v));
                ASSERT_EQ(
                    TIFFSetField(tif.get(), TIFFTAG_ROWSPERSTRIP, rowsPerStrip),
                    1);
                const uint32_t strips =
                    (height + rowsPerStrip - 1) / rowsPerStrip;
                for (uint32_t s = 0; s < strips; ++s)
                {
                    const uint32_t rows =
                        std::min(rowsPerStrip, height - s * rowsPerStrip);
                    const std::vector<uint8_t> data =
                        packYCbCr(width, rows, h, v, bits, -1);
                    ASSERT_EQ(TIFFWriteEncodedStrip(
                                  tif.get(), s,
                                  const_cast<uint8_t *>(data.data()),
                                  static_cast<tmsize_t>(data.size())),
                              static_cast<tmsize_t>(data.size()))
                        << s;
                }
                tif.reset();
                tif.reset(mem.open("r"));
                ASSERT_NE(tif, nullptr);
                std::vector<uint8_t> out(
                    static_cast<size_t>(TIFFStripSize(tif.get())));
                for (uint32_t s = 0; s < strips; ++s)
                {
                    const uint32_t rows =
                        std::min(rowsPerStrip, height - s * rowsPerStrip);
                    const std::vector<uint8_t> expected =
                        packYCbCr(width, rows, h, v, bits, -1);
                    ASSERT_EQ(
                        TIFFReadEncodedStrip(tif.get(), s, out.data(), -1),
                        static_cast<tmsize_t>(expected.size()))
                        << s;
                    EXPECT_TRUE(std::equal(expected.begin(), expected.end(),
                                           out.begin()))
                        << s;
                }
            }
        }
    }
}

TEST_F(Jpeg2000, YCbCrRoundTripsTiles)
{
    for (uint16_t v : {1, 2})
    {
        SCOPED_TRACE(testing::Message() << "2x" << v);
        MemoryTiff mem;
        TiffPtr tif(mem.open("wl"), TIFFClose);
        ASSERT_NO_FATAL_FAILURE(setYCbCrFields(tif.get(), 20, 18, 8, 2, v));
        ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_TILEWIDTH, 16), 1);
        ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_TILELENGTH, 16), 1);
        const std::vector<uint8_t> data = packYCbCr(16, 16, 2, v, 8, -1);
        ASSERT_EQ(TIFFTileSize(tif.get()), static_cast<tmsize_t>(data.size()));
        const uint32_t tiles = TIFFNumberOfTiles(tif.get());
        ASSERT_EQ(tiles, 4U);
        for (uint32_t t = 0; t < tiles; ++t)
        {
            ASSERT_EQ(TIFFWriteEncodedTile(tif.get(), t,
                                           const_cast<uint8_t *>(data.data()),
                                           static_cast<tmsize_t>(data.size())),
                      static_cast<tmsize_t>(data.size()))
                << t;
        }
        tif.reset();
        tif.reset(mem.open("r"));
        ASSERT_NE(tif, nullptr);
        for (uint32_t t = 0; t < tiles; ++t)
        {
            std::vector<uint8_t> out(data.size());
            ASSERT_EQ(TIFFReadEncodedTile(tif.get(), t, out.data(), -1),
                      static_cast<tmsize_t>(data.size()))
                << t;
            EXPECT_EQ(out, data) << t;
        }
    }
}

/* Padding luma written as 0xEE is dropped by the encoder; the decoder
 * fills it from the nearest sample inside the strip. */
TEST_F(Jpeg2000, YCbCrDecodeReplicatesEdgePadding)
{
    MemoryTiff mem;
    TiffPtr tif(mem.open("wl"), TIFFClose);
    ASSERT_NO_FATAL_FAILURE(setYCbCrFields(tif.get(), 13, 10, 8, 2, 2));
    ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_ROWSPERSTRIP, 10), 1);
    const std::vector<uint8_t> data = packYCbCr(13, 10, 2, 2, 8, 0xEE);
    const std::vector<uint8_t> expected = packYCbCr(13, 10, 2, 2, 8, -1);
    ASSERT_NE(data, expected);
    ASSERT_EQ(TIFFWriteEncodedStrip(tif.get(), 0,
                                    const_cast<uint8_t *>(data.data()),
                                    static_cast<tmsize_t>(data.size())),
              static_cast<tmsize_t>(data.size()));
    tif.reset();
    tif.reset(mem.open("r"));
    ASSERT_NE(tif, nullptr);
    std::vector<uint8_t> out(expected.size());
    ASSERT_EQ(TIFFReadEncodedStrip(tif.get(), 0, out.data(), -1),
              static_cast<tmsize_t>(expected.size()));
    EXPECT_EQ(out, expected);
}

TEST_F(Jpeg2000, YCbCrReadRGBAImageMatchesUncompressed)
{
    const std::vector<uint8_t> data = packYCbCr(16, 16, 2, 1, 8, -1);
    std::array<std::vector<uint32_t>, 2> rasters;
    const std::array<uint16_t, 2> compressions = {COMPRESSION_JP2000,
                                                  COMPRESSION_NONE};
    for (size_t i = 0; i < compressions.size(); ++i)
    {
        SCOPED_TRACE(compressions[i]);
        MemoryTiff mem;
        TiffPtr tif(mem.open("wl"), TIFFClose);
        ASSERT_NO_FATAL_FAILURE(setYCbCrFields(tif.get(), 16, 16, 8, 2, 1));
        ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_COMPRESSION, compressions[i]),
                  1);
        ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_ROWSPERSTRIP, 16), 1);
        ASSERT_EQ(TIFFWriteEncodedStrip(tif.get(), 0,
                                        const_cast<uint8_t *>(data.data()),
                                        static_cast<tmsize_t>(data.size())),
                  static_cast<tmsize_t>(data.size()));
        tif.reset();
        tif.reset(mem.open("r"));
        ASSERT_NE(tif, nullptr);
        std::vector<uint32_t> raster(256);
        ASSERT_EQ(TIFFReadRGBAImage(tif.get(), 16, 16, raster.data(), 0), 1);
        rasters[i] = std::move(raster);
    }
    EXPECT_EQ(rasters[0], rasters[1]);
}

TEST_F(Jpeg2000, YCbCrSubsamplingMismatchIsRefused)
{
    std::vector<uint8_t> raw;
    ASSERT_NO_FATAL_FAILURE(encodeYCbCr(16, 16, 2, 1, 8, raw));
    {
        /* The matching directory decodes. */
        ErrorCapture diag;
        std::vector<uint8_t> out;
        tmsize_t result = 0;
        ASSERT_NO_FATAL_FAILURE(decodeRaw(raw, 16, 16, PHOTOMETRIC_YCBCR,
                                          COMPRESSION_JP2000, 2, 1, diag, out,
                                          result));
        const std::vector<uint8_t> expected = packYCbCr(16, 16, 2, 1, 8, -1);
        ASSERT_EQ(result, static_cast<tmsize_t>(expected.size()));
        EXPECT_EQ(out, expected);
    }
    ErrorCapture diag;
    std::vector<uint8_t> out;
    tmsize_t result = 0;
    ASSERT_NO_FATAL_FAILURE(decodeRaw(raw, 16, 16, PHOTOMETRIC_YCBCR,
                                      COMPRESSION_JP2000, 2, 2, diag, out,
                                      result));
    EXPECT_EQ(result, -1);
    EXPECT_TRUE(diag.errorsContain("Codestream components do not match"));
}

TEST_F(Jpeg2000, SubsampledComponentsUnderRgbAreRefused)
{
    std::vector<uint8_t> raw;
    ASSERT_NO_FATAL_FAILURE(encodeYCbCr(16, 16, 2, 1, 8, raw));
    ErrorCapture diag;
    std::vector<uint8_t> out;
    tmsize_t result = 0;
    ASSERT_NO_FATAL_FAILURE(decodeRaw(raw, 16, 16, PHOTOMETRIC_RGB,
                                      COMPRESSION_JP2000, 1, 1, diag, out,
                                      result));
    EXPECT_EQ(result, -1);
    EXPECT_TRUE(diag.errorsContain("Codestream components do not match"));
}

/* With XOsiz 1 and Xsiz 17 the image is still 16 wide, and the chroma
 * components are still 8 wide, but their samples no longer line up with
 * the TIFF data units. */
TEST_F(Jpeg2000, SubsampledCodestreamWithOffsetOriginIsRefused)
{
    std::vector<uint8_t> raw;
    ASSERT_NO_FATAL_FAILURE(encodeYCbCr(16, 16, 2, 1, 8, raw));
    ASSERT_EQ(getBigEndian32(raw, sizXsiz), 16U);
    ASSERT_EQ(getBigEndian32(raw, sizXOsiz), 0U);
    putBigEndian32(raw, sizXsiz, 17);
    putBigEndian32(raw, sizXOsiz, 1);
    ErrorCapture diag;
    std::vector<uint8_t> out;
    tmsize_t result = 0;
    ASSERT_NO_FATAL_FAILURE(decodeRaw(raw, 16, 16, PHOTOMETRIC_YCBCR,
                                      COMPRESSION_JP2000, 2, 1, diag, out,
                                      result));
    EXPECT_EQ(result, -1);
    EXPECT_TRUE(diag.errorsContain("Codestream components do not match"));
}

TEST_F(Jpeg2000, LumaSubsampledCodestreamIsRefused)
{
    std::vector<uint8_t> raw;
    ASSERT_NO_FATAL_FAILURE(encodeYCbCr(16, 16, 2, 1, 8, raw));
    ASSERT_EQ(raw[sizXRsiz0], 1);
    raw[sizXRsiz0] = 2;
    ErrorCapture diag;
    std::vector<uint8_t> out;
    tmsize_t result = 0;
    ASSERT_NO_FATAL_FAILURE(decodeRaw(raw, 16, 16, PHOTOMETRIC_YCBCR,
                                      COMPRESSION_JP2000, 2, 1, diag, out,
                                      result));
    EXPECT_EQ(result, -1);
    EXPECT_TRUE(diag.errorsContain("Codestream components do not match"));
}

/* TIFFScanlineSize() of subsampled YCbCr is a row of data units divided by
 * the vertical factor, and a skip can only land on the first row of a data
 * unit. */
TEST_F(Jpeg2000, YCbCrScanlineSeekInWholeBlockRows)
{
    MemoryTiff mem;
    TiffPtr tif(mem.open("wl"), TIFFClose);
    ASSERT_NO_FATAL_FAILURE(setYCbCrFields(tif.get(), 16, 16, 8, 2, 2));
    ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_ROWSPERSTRIP, 16), 1);
    const std::vector<uint8_t> data = packYCbCr(16, 16, 2, 2, 8, -1);
    ASSERT_EQ(TIFFWriteEncodedStrip(tif.get(), 0,
                                    const_cast<uint8_t *>(data.data()),
                                    static_cast<tmsize_t>(data.size())),
              static_cast<tmsize_t>(data.size()));
    tif.reset();
    tif.reset(mem.open("r"));
    ASSERT_NE(tif, nullptr);
    /* Eight data units of 2 x 2 luma, Cb and Cr per row of data units. */
    constexpr size_t blockRowSize = 8 * 6;
    const tmsize_t scanlineSize = TIFFScanlineSize(tif.get());
    ASSERT_EQ(scanlineSize, static_cast<tmsize_t>(blockRowSize / 2));
    std::vector<uint8_t> line(static_cast<size_t>(scanlineSize));
    ASSERT_EQ(TIFFReadScanline(tif.get(), line.data(), 4, 0), 1);
    EXPECT_TRUE(
        std::equal(line.begin(), line.end(), data.begin() + 2 * blockRowSize));

    tif.reset();
    ErrorCapture diag;
    tif.reset(mem.open("r", diag.options()));
    ASSERT_NE(tif, nullptr);
    EXPECT_EQ(TIFFReadScanline(tif.get(), line.data(), 3, 0), -1);
    EXPECT_TRUE(diag.errorsContain("YCbCr"));
}

/* Write a 16 x 16 8-bit 4:2:0 image whose strips each hold
 * packYCbCr(16, rowsPerStrip, 2, 2, 8, -1), and return that strip. */
void writeYCbCr420(MemoryTiff &mem, uint32_t rowsPerStrip,
                   std::vector<uint8_t> &strip)
{
    TiffPtr tif(mem.open("wl"), TIFFClose);
    ASSERT_NO_FATAL_FAILURE(setYCbCrFields(tif.get(), 16, 16, 8, 2, 2));
    ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_ROWSPERSTRIP, rowsPerStrip), 1);
    const std::vector<uint8_t> data = packYCbCr(16, rowsPerStrip, 2, 2, 8, -1);
    for (uint32_t s = 0; s < 16 / rowsPerStrip; ++s)
    {
        ASSERT_EQ(TIFFWriteEncodedStrip(tif.get(), s,
                                        const_cast<uint8_t *>(data.data()),
                                        static_cast<tmsize_t>(data.size())),
                  static_cast<tmsize_t>(data.size()));
    }
    strip = data;
}

/* Whether a skip lands on a row of data units depends on the row it lands
 * on, counted from the start of the strip, not on how far it skips. */
TEST_F(Jpeg2000, YCbCrScanlineSeekAfterSequentialRead)
{
    /* Eight data units of 2 x 2 luma, Cb and Cr per row of data units. */
    constexpr size_t blockRowSize = 8 * 6;
    constexpr size_t scanlineSize = blockRowSize / 2;
    std::vector<uint8_t> line(scanlineSize);
    const auto matches =
        [&line](const std::vector<uint8_t> &data, size_t offset)
    {
        return std::equal(line.begin(), line.end(),
                          data.begin() + static_cast<std::ptrdiff_t>(offset));
    };
    {
        SCOPED_TRACE("one strip");
        MemoryTiff mem;
        std::vector<uint8_t> data;
        ASSERT_NO_FATAL_FAILURE(writeYCbCr420(mem, 16, data));
        ErrorCapture diag;
        TiffPtr tif(mem.open("r", diag.options()), TIFFClose);
        ASSERT_NE(tif, nullptr);
        ASSERT_EQ(TIFFScanlineSize(tif.get()),
                  static_cast<tmsize_t>(scanlineSize));
        ASSERT_EQ(TIFFReadScanline(tif.get(), line.data(), 0, 0), 1);
        EXPECT_TRUE(matches(data, 0));
        ASSERT_EQ(TIFFReadScanline(tif.get(), line.data(), 2, 0), 1);
        EXPECT_TRUE(matches(data, blockRowSize));
        /* The last row of data units, then its second scanline in order. */
        ASSERT_EQ(TIFFReadScanline(tif.get(), line.data(), 14, 0), 1);
        EXPECT_TRUE(matches(data, 7 * blockRowSize));
        ASSERT_EQ(TIFFReadScanline(tif.get(), line.data(), 15, 0), 1);
        EXPECT_TRUE(matches(data, 7 * blockRowSize + scanlineSize));
        EXPECT_FALSE(diag.errorsContain("JPEG2000"));

        /* Row 15 is inside a row of data units, so skipping to it fails. */
        ASSERT_EQ(TIFFReadScanline(tif.get(), line.data(), 2, 0), 1);
        EXPECT_EQ(TIFFReadScanline(tif.get(), line.data(), 15, 0), -1);
        EXPECT_TRUE(diag.errorsContain("YCbCr"));
    }
    {
        SCOPED_TRACE("row 0, then row 3");
        MemoryTiff mem;
        std::vector<uint8_t> data;
        ASSERT_NO_FATAL_FAILURE(writeYCbCr420(mem, 16, data));
        ErrorCapture diag;
        TiffPtr tif(mem.open("r", diag.options()), TIFFClose);
        ASSERT_NE(tif, nullptr);
        ASSERT_EQ(TIFFReadScanline(tif.get(), line.data(), 0, 0), 1);
        EXPECT_EQ(TIFFReadScanline(tif.get(), line.data(), 3, 0), -1);
        EXPECT_TRUE(diag.errorsContain("YCbCr"));
    }
    {
        /* Rows are counted from the first row of the second strip. */
        SCOPED_TRACE("second strip");
        MemoryTiff mem;
        std::vector<uint8_t> data;
        ASSERT_NO_FATAL_FAILURE(writeYCbCr420(mem, 8, data));
        ErrorCapture diag;
        TiffPtr tif(mem.open("r", diag.options()), TIFFClose);
        ASSERT_NE(tif, nullptr);
        ASSERT_EQ(TIFFReadScanline(tif.get(), line.data(), 8, 0), 1);
        EXPECT_TRUE(matches(data, 0));
        ASSERT_EQ(TIFFReadScanline(tif.get(), line.data(), 10, 0), 1);
        EXPECT_TRUE(matches(data, blockRowSize));
        ASSERT_EQ(TIFFReadScanline(tif.get(), line.data(), 14, 0), 1);
        EXPECT_TRUE(matches(data, 3 * blockRowSize));
        EXPECT_FALSE(diag.errorsContain("JPEG2000"));
        ASSERT_EQ(TIFFReadScanline(tif.get(), line.data(), 8, 0), 1);
        EXPECT_EQ(TIFFReadScanline(tif.get(), line.data(), 11, 0), -1);
        EXPECT_TRUE(diag.errorsContain("YCbCr"));
    }
}

TEST_F(Jpeg2000, YCbCrUnder33004Decodes)
{
    std::vector<uint8_t> raw;
    ASSERT_NO_FATAL_FAILURE(encodeYCbCr(16, 16, 2, 1, 8, raw));
    ErrorCapture diag;
    std::vector<uint8_t> out;
    tmsize_t result = 0;
    ASSERT_NO_FATAL_FAILURE(decodeRaw(raw, 16, 16, PHOTOMETRIC_YCBCR,
                                      COMPRESSION_JP2000_BIOFORMATS, 2, 1, diag,
                                      out, result));
    const std::vector<uint8_t> expected = packYCbCr(16, 16, 2, 1, 8, -1);
    ASSERT_EQ(result, static_cast<tmsize_t>(expected.size()));
    EXPECT_EQ(out, expected);
}

/* Aperio assigns 33004 to JPEG with YCbCr. Such JPEG data is refused, not
 * decoded as something else. */
TEST_F(Jpeg2000, BioFormatsRefusesJpegData)
{
    const std::vector<uint8_t> jpeg = {0xFF, 0xD8, 0xFF, 0xDB, 0x00, 0x43,
                                       0x00, 0x08, 0x06, 0x06, 0x07, 0x06,
                                       0x05, 0x08, 0x07, 0x07, 0x07, 0x09};
    ErrorCapture diag;
    std::vector<uint8_t> out;
    tmsize_t result = 0;
    ASSERT_NO_FATAL_FAILURE(decodeRaw(jpeg, 16, 16, PHOTOMETRIC_RGB,
                                      COMPRESSION_JP2000_BIOFORMATS, 1, 1, diag,
                                      out, result));
    EXPECT_EQ(result, -1);
    EXPECT_FALSE(diag.errors().empty());
}

/* Wrap a 16 x 16, 8-bit, 3-component raw codestream in jp2Header, with the
 * given EnumCS colour specification (16 sRGB, 18 sYCC). */
void wrapJp2(const std::vector<uint8_t> &raw, uint8_t enumCs,
             std::vector<uint8_t> &jp2)
{
    std::vector<uint8_t> out(jp2Header.size() + raw.size());
    std::copy(jp2Header.begin(), jp2Header.end(), out.begin());
    std::copy(raw.begin(), raw.end(),
              out.begin() + static_cast<std::ptrdiff_t>(jp2Header.size()));
    ASSERT_EQ(out[jp2EnumCs], 16); /* sRGB */
    ASSERT_EQ(getBigEndian32(out, jp2CodestreamLength + 4),
              0x6a703263U); /* jp2c */
    out[jp2EnumCs] = enumCs;
    putBigEndian32(out, jp2CodestreamLength,
                   static_cast<uint32_t>(8 + raw.size()));
    jp2 = std::move(out);
}

/* A JP2 file with an sYCC colour specification describes the components of
 * Photometric YCbCr. */
TEST_F(Jpeg2000, Jp2SyccMatchesYCbCr)
{
    std::vector<uint8_t> raw;
    ASSERT_NO_FATAL_FAILURE(encodeYCbCr(16, 16, 2, 1, 8, raw));
    std::vector<uint8_t> jp2;
    ASSERT_NO_FATAL_FAILURE(wrapJp2(raw, 18, jp2)); /* sYCC */
    ErrorCapture diag;
    std::vector<uint8_t> out;
    tmsize_t result = 0;
    ASSERT_NO_FATAL_FAILURE(decodeRaw(jp2, 16, 16, PHOTOMETRIC_YCBCR,
                                      COMPRESSION_JP2000, 2, 1, diag, out,
                                      result));
    const std::vector<uint8_t> expected = packYCbCr(16, 16, 2, 1, 8, -1);
    ASSERT_EQ(result, static_cast<tmsize_t>(expected.size()));
    EXPECT_EQ(out, expected);
}

/* Floor of value / 65536, also for negative values. */
int64_t floorDivide65536(int64_t value)
{
    int64_t quotient = value / 65536;
    if (value < 0 && value % 65536 != 0)
    {
        --quotient;
    }
    return quotient;
}

/* One channel (0 R, 1 G, 2 B) of the full-range YCbCr to RGB conversion of
 * Aperio 33003: libjpeg's coefficients in 16-bit fixed point, rounded to
 * nearest, clamped to the sample range. */
uint32_t expectedAperio(uint32_t y, uint32_t cb, uint32_t cr, uint16_t bits,
                        int channel)
{
    const int64_t offset = int64_t{1} << (bits - 1U);
    const int64_t c1 = static_cast<int64_t>(cb) - offset;
    const int64_t c2 = static_cast<int64_t>(cr) - offset;
    int64_t scaled = 0;
    if (channel == 0)
    {
        scaled = 91881 * c2 + 32768;
    }
    else if (channel == 1)
    {
        scaled = -22554 * c1 - 46802 * c2 + 32768;
    }
    else
    {
        scaled = 116130 * c1 + 32768;
    }
    const int64_t value = static_cast<int64_t>(y) + floorDivide65536(scaled);
    return static_cast<uint32_t>(
        std::clamp<int64_t>(value, 0, static_cast<int64_t>(sampleMax(bits))));
}

/* Interleaved RGB from the sample generators, with chroma sample
 * (x / subX, y / subY) for pixel (x, y). */
std::vector<uint8_t> expectedAperioRgb(uint32_t width, uint32_t height,
                                       uint16_t subX, uint16_t subY,
                                       uint16_t bits)
{
    const size_t bytes = bits / 8U;
    std::vector<uint8_t> out(static_cast<size_t>(width) * height * 3 * bytes);
    uint8_t *p = out.data();
    for (uint32_t y = 0; y < height; ++y)
    {
        for (uint32_t x = 0; x < width; ++x)
        {
            const uint32_t luma = sampleY(x, y, bits);
            const uint32_t cb = sampleCb(x / subX, y / subY, bits);
            const uint32_t cr = sampleCr(x / subX, y / subY, bits);
            for (int c = 0; c < 3; ++c)
            {
                putSample(p, expectedAperio(luma, cb, cr, bits, c), bits);
                p += bytes;
            }
        }
    }
    return out;
}

/* Aperio slides store YCbCr with 4:2:2 chroma under compression 33003 and
 * Photometric RGB, so the codec converts to RGB. */
TEST_F(Jpeg2000, AperioYCbCrDecodesToRgb)
{
    ASSERT_TRUE(TIFFIsCODECConfigured(COMPRESSION_APERIO_JP2000_MIL));
    std::vector<uint8_t> raw;
    ASSERT_NO_FATAL_FAILURE(encodeYCbCr(16, 16, 2, 1, 8, raw));
    ErrorCapture diag;
    std::vector<uint8_t> out;
    tmsize_t result = 0;
    ASSERT_NO_FATAL_FAILURE(decodeRaw(raw, 16, 16, PHOTOMETRIC_RGB,
                                      COMPRESSION_APERIO_JP2000_MIL, 1, 1, diag,
                                      out, result));
    const std::vector<uint8_t> expected = expectedAperioRgb(16, 16, 2, 1, 8);
    ASSERT_EQ(result, static_cast<tmsize_t>(expected.size()));
    EXPECT_EQ(out, expected);
    /* Pixels (0, 0) and (1, 0) share Cb 0 and Cr 255, with Y 0 and 255:
     * libjpeg gives these values, with every channel clamped at least once
     * and the negative G and B terms rounded down. */
    const std::array<uint8_t, 6> first = {178, 0, 0, 255, 208, 28};
    EXPECT_TRUE(std::equal(first.begin(), first.end(), out.begin()));
}

TEST_F(Jpeg2000, AperioYCbCrDecodesSixteenBitAndFourTwoZero)
{
    struct Case
    {
        uint32_t width;
        uint32_t height;
        uint16_t subX;
        uint16_t subY;
        uint16_t bits;
        bool tiled;
    };
    for (const Case &c :
         {Case{16, 16, 2, 1, 16, true}, Case{16, 16, 2, 2, 8, true},
          Case{15, 13, 2, 2, 8, false}})
    {
        SCOPED_TRACE(testing::Message()
                     << c.width << " x " << c.height << ", " << c.subX << ":"
                     << c.subY << ", " << c.bits << "-bit"
                     << (c.tiled ? ", tiled" : ", strip"));
        std::vector<uint8_t> raw;
        ASSERT_NO_FATAL_FAILURE(
            encodeYCbCr(c.width, c.height, c.subX, c.subY, c.bits, raw));
        ErrorCapture diag;
        std::vector<uint8_t> out;
        tmsize_t result = 0;
        ASSERT_NO_FATAL_FAILURE(decodeRaw(raw, c.width, c.height,
                                          PHOTOMETRIC_RGB,
                                          COMPRESSION_APERIO_JP2000_MIL, 1, 1,
                                          diag, out, result, c.bits, c.tiled));
        const std::vector<uint8_t> expected =
            expectedAperioRgb(c.width, c.height, c.subX, c.subY, c.bits);
        ASSERT_EQ(result, static_cast<tmsize_t>(expected.size()));
        EXPECT_EQ(out, expected);
    }
}

/* Converted Aperio strips are read by scanline like interleaved RGB: in
 * order, and at any row on a read-only handle. */
TEST_F(Jpeg2000, AperioYCbCrScanlinesDecodeToRgb)
{
    constexpr uint32_t width = 16;
    constexpr uint32_t height = 16;
    std::vector<uint8_t> raw;
    ASSERT_NO_FATAL_FAILURE(encodeYCbCr(width, height, 2, 1, 8, raw));
    MemoryTiff mem;
    TiffPtr tif(mem.open("wl"), TIFFClose);
    ASSERT_NO_FATAL_FAILURE(
        setFields(tif.get(), width, height, 3, 8, SAMPLEFORMAT_UINT));
    ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_COMPRESSION,
                           COMPRESSION_APERIO_JP2000_MIL),
              1);
    ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_ROWSPERSTRIP, height), 1);
    ASSERT_EQ(TIFFWriteRawStrip(tif.get(), 0, raw.data(),
                                static_cast<tmsize_t>(raw.size())),
              static_cast<tmsize_t>(raw.size()));
    tif.reset();

    const std::vector<uint8_t> expected =
        expectedAperioRgb(width, height, 2, 1, 8);
    const size_t rowSize = static_cast<size_t>(width) * 3;
    std::vector<uint8_t> row(rowSize);
    tif.reset(mem.open("r"));
    ASSERT_NE(tif, nullptr);
    ASSERT_EQ(TIFFScanlineSize(tif.get()), static_cast<tmsize_t>(rowSize));
    for (uint32_t y = 0; y < height; ++y)
    {
        ASSERT_EQ(TIFFReadScanline(tif.get(), row.data(), y, 0), 1) << y;
        EXPECT_TRUE(std::equal(row.begin(), row.end(),
                               expected.begin() +
                                   static_cast<std::ptrdiff_t>(y * rowSize)))
            << y;
    }

    constexpr uint32_t randomRow = 11;
    tif.reset(mem.open("r"));
    ASSERT_NE(tif, nullptr);
    ASSERT_EQ(TIFFReadScanline(tif.get(), row.data(), randomRow, 0), 1);
    EXPECT_TRUE(std::equal(
        row.begin(), row.end(),
        expected.begin() + static_cast<std::ptrdiff_t>(randomRow * rowSize)));
}

/* Bio-Formats writes 33003 for full-resolution components, which are
 * decoded as they are, like 34712. */
TEST_F(Jpeg2000, AperioFullResolutionDecodesAsRgb)
{
    const std::vector<uint8_t> raw(rgb.begin(), rgb.end());
    ErrorCapture diag;
    std::vector<uint8_t> out;
    tmsize_t result = 0;
    ASSERT_NO_FATAL_FAILURE(decodeRaw(raw, 16, 16, PHOTOMETRIC_RGB,
                                      COMPRESSION_APERIO_JP2000_MIL, 1, 1, diag,
                                      out, result));
    ASSERT_EQ(result, 768);
    for (size_t i = 0; i < 768; ++i)
    {
        EXPECT_EQ(out[i], expectedRgb(i)) << i;
    }
}

/* With Photometric YCbCr, 33003 is decoded to packed YCbCr like 34712. */
TEST_F(Jpeg2000, AperioYCbCrPhotometricDecodesPacked)
{
    std::vector<uint8_t> raw;
    ASSERT_NO_FATAL_FAILURE(encodeYCbCr(16, 16, 2, 1, 8, raw));
    ErrorCapture diag;
    std::vector<uint8_t> out;
    tmsize_t result = 0;
    ASSERT_NO_FATAL_FAILURE(decodeRaw(raw, 16, 16, PHOTOMETRIC_YCBCR,
                                      COMPRESSION_APERIO_JP2000_MIL, 2, 1, diag,
                                      out, result));
    const std::vector<uint8_t> expected = packYCbCr(16, 16, 2, 1, 8, -1);
    ASSERT_EQ(result, static_cast<tmsize_t>(expected.size()));
    EXPECT_EQ(out, expected);
}

/* 33005 names Aperio's Kakadu encoder, not a colour model: like 33003, a
 * codestream with subsampled chroma under Photometric RGB is decoded to RGB. */
TEST_F(Jpeg2000, AperioKakaduSubsampledDecodesToRgb)
{
    std::vector<uint8_t> raw;
    ASSERT_NO_FATAL_FAILURE(encodeYCbCr(16, 16, 2, 1, 8, raw));
    ErrorCapture diag;
    std::vector<uint8_t> out;
    tmsize_t result = 0;
    ASSERT_NO_FATAL_FAILURE(decodeRaw(raw, 16, 16, PHOTOMETRIC_RGB,
                                      COMPRESSION_APERIO_JP2000_KAKADU, 1, 1,
                                      diag, out, result));
    const std::vector<uint8_t> expected = expectedAperioRgb(16, 16, 2, 1, 8);
    ASSERT_EQ(result, static_cast<tmsize_t>(expected.size()));
    EXPECT_EQ(out, expected);
}

/* With Photometric YCbCr, 33005 is decoded to packed YCbCr like 33003. */
TEST_F(Jpeg2000, AperioKakaduYCbCrPhotometricDecodesPacked)
{
    std::vector<uint8_t> raw;
    ASSERT_NO_FATAL_FAILURE(encodeYCbCr(16, 16, 2, 1, 8, raw));
    ErrorCapture diag;
    std::vector<uint8_t> out;
    tmsize_t result = 0;
    ASSERT_NO_FATAL_FAILURE(decodeRaw(raw, 16, 16, PHOTOMETRIC_YCBCR,
                                      COMPRESSION_APERIO_JP2000_KAKADU, 2, 1,
                                      diag, out, result));
    const std::vector<uint8_t> expected = packYCbCr(16, 16, 2, 1, 8, -1);
    ASSERT_EQ(result, static_cast<tmsize_t>(expected.size()));
    EXPECT_EQ(out, expected);
}

/* Writing 33005 stays limited to 8-bit contiguous RGB. */
TEST_F(Jpeg2000, AperioKakaduYCbCrIsNotWritten)
{
    MemoryTiff mem;
    ErrorCapture diag;
    TiffPtr tif(mem.open("wl", diag.options()), TIFFClose);
    ASSERT_NO_FATAL_FAILURE(setYCbCrFields(tif.get(), 16, 16, 8, 2, 1));
    ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_COMPRESSION,
                           COMPRESSION_APERIO_JP2000_KAKADU),
              1);
    ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_ROWSPERSTRIP, 16), 1);
    std::vector<uint8_t> data = packYCbCr(16, 16, 2, 1, 8, -1);
    EXPECT_EQ(TIFFWriteEncodedStrip(tif.get(), 0, data.data(),
                                    static_cast<tmsize_t>(data.size())),
              -1);
    EXPECT_TRUE(diag.errorsContain("Aperio Kakadu JPEG 2000"));
}

TEST_F(Jpeg2000, AperioMilIsNotWritten)
{
    for (const uint16_t photometric : {PHOTOMETRIC_RGB, PHOTOMETRIC_YCBCR})
    {
        SCOPED_TRACE(photometric);
        MemoryTiff mem;
        ErrorCapture diag;
        TiffPtr tif(mem.open("wl", diag.options()), TIFFClose);
        if (photometric == PHOTOMETRIC_YCBCR)
        {
            ASSERT_NO_FATAL_FAILURE(setYCbCrFields(tif.get(), 16, 16, 8, 1, 1));
        }
        else
        {
            ASSERT_NO_FATAL_FAILURE(
                setFields(tif.get(), 16, 16, 3, 8, SAMPLEFORMAT_UINT));
        }
        ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_COMPRESSION,
                               COMPRESSION_APERIO_JP2000_MIL),
                  1);
        ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_ROWSPERSTRIP, 16), 1);
        std::array<uint8_t, 768> pixels{};
        EXPECT_EQ(TIFFWriteEncodedStrip(tif.get(), 0, pixels.data(),
                                        static_cast<tmsize_t>(pixels.size())),
                  -1);
        EXPECT_TRUE(diag.errorsContain(
            "Writing JPEG 2000 compression 33003 is not supported"));
    }
}

TEST_F(Jpeg2000, AperioYCbCrTruncatedStripFails)
{
    std::vector<uint8_t> raw;
    ASSERT_NO_FATAL_FAILURE(encodeYCbCr(16, 16, 2, 1, 8, raw));
    MemoryTiff mem;
    {
        TiffPtr tif(mem.open("wl"), TIFFClose);
        ASSERT_NO_FATAL_FAILURE(
            setFields(tif.get(), 16, 32, 3, 8, SAMPLEFORMAT_UINT));
        ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_COMPRESSION,
                               COMPRESSION_APERIO_JP2000_MIL),
                  1);
        ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_ROWSPERSTRIP, 16), 1);
        const auto shortSize = static_cast<tmsize_t>(raw.size() / 2);
        ASSERT_EQ(TIFFWriteRawStrip(tif.get(), 0, raw.data(), shortSize),
                  shortSize);
        ASSERT_EQ(TIFFWriteRawStrip(tif.get(), 1, raw.data(),
                                    static_cast<tmsize_t>(raw.size())),
                  static_cast<tmsize_t>(raw.size()));
    }
    ErrorCapture diag;
    TiffPtr tif(mem.open("r", diag.options()), TIFFClose);
    ASSERT_NE(tif, nullptr);
    const std::vector<uint8_t> expected = expectedAperioRgb(16, 16, 2, 1, 8);
    std::vector<uint8_t> out(expected.size());
    EXPECT_EQ(TIFFReadEncodedStrip(tif.get(), 0, out.data(), -1), -1);
    EXPECT_TRUE(diag.errorsContain("Cannot decode JPEG 2000 strile"));
    ASSERT_EQ(TIFFReadEncodedStrip(tif.get(), 1, out.data(), -1),
              static_cast<tmsize_t>(expected.size()));
    EXPECT_EQ(out, expected);
}

/* In a JP2 file, sYCC describes Aperio's subsampled components. sRGB would
 * say that they are already RGB, which the codec cannot upsample, so it is
 * refused rather than converted. */
TEST_F(Jpeg2000, AperioJp2ColourSpecification)
{
    std::vector<uint8_t> raw;
    ASSERT_NO_FATAL_FAILURE(encodeYCbCr(16, 16, 2, 1, 8, raw));
    {
        std::vector<uint8_t> jp2;
        ASSERT_NO_FATAL_FAILURE(wrapJp2(raw, 18, jp2)); /* sYCC */
        ErrorCapture diag;
        std::vector<uint8_t> out;
        tmsize_t result = 0;
        ASSERT_NO_FATAL_FAILURE(decodeRaw(jp2, 16, 16, PHOTOMETRIC_RGB,
                                          COMPRESSION_APERIO_JP2000_MIL, 1, 1,
                                          diag, out, result));
        const std::vector<uint8_t> expected =
            expectedAperioRgb(16, 16, 2, 1, 8);
        ASSERT_EQ(result, static_cast<tmsize_t>(expected.size()));
        EXPECT_EQ(out, expected);
    }
    std::vector<uint8_t> jp2;
    ASSERT_NO_FATAL_FAILURE(wrapJp2(raw, 16, jp2)); /* sRGB */
    ErrorCapture diag;
    std::vector<uint8_t> out;
    tmsize_t result = 0;
    ASSERT_NO_FATAL_FAILURE(decodeRaw(jp2, 16, 16, PHOTOMETRIC_RGB,
                                      COMPRESSION_APERIO_JP2000_MIL, 1, 1, diag,
                                      out, result));
    EXPECT_EQ(result, -1);
    EXPECT_TRUE(diag.errorsContain("JP2 colour specification"));
}

/* Chroma factors other than 1, 2 and 4 are refused. */
TEST_F(Jpeg2000, AperioYCbCrUnsupportedSubsamplingIsRefused)
{
    std::vector<uint8_t> raw;
    ASSERT_NO_FATAL_FAILURE(encodeYCbCr(16, 16, 2, 1, 8, raw));
    ASSERT_EQ(raw[sizXRsiz0 + 3], 2);
    ASSERT_EQ(raw[sizXRsiz0 + 6], 2);
    raw[sizXRsiz0 + 3] = 3;
    raw[sizXRsiz0 + 6] = 3;
    ErrorCapture diag;
    std::vector<uint8_t> out;
    tmsize_t result = 0;
    ASSERT_NO_FATAL_FAILURE(decodeRaw(raw, 16, 16, PHOTOMETRIC_RGB,
                                      COMPRESSION_APERIO_JP2000_MIL, 1, 1, diag,
                                      out, result));
    EXPECT_EQ(result, -1);
    EXPECT_TRUE(diag.errorsContain("subsampling"));
}

/* Lossy encoding (#1192). Lossy output differs slightly between OpenJPEG
 * versions and CPUs, so these tests check the wavelet recorded in the
 * codestream, error bounds and sizes, not exact samples. */

/* Offset of the COD marker in a raw codestream's main header. */
size_t codOffset(const std::vector<uint8_t> &cs)
{
    size_t i = 2; /* after SOC */
    while (i + 4 <= cs.size() && cs[i] == 0xFF && cs[i + 1] != 0x90)
    {
        if (cs[i + 1] == 0x52)
        {
            return i;
        }
        i += 2 + ((static_cast<size_t>(cs[i + 2]) << 8) | cs[i + 3]);
    }
    ADD_FAILURE() << "No COD marker in the main header";
    return 0;
}

/* SPcod wavelet transform: 0 for irreversible 9/7, 1 for reversible 5/3. */
uint8_t codTransform(const std::vector<uint8_t> &cs)
{
    return cs.at(codOffset(cs) + 13);
}

/* SGcod multiple component transform. */
uint8_t codMct(const std::vector<uint8_t> &cs)
{
    return cs.at(codOffset(cs) + 8);
}

/* PSNR in dB of decoded against original samples of the given precision;
 * infinity when they are identical. */
double psnr(const std::vector<uint16_t> &a, const std::vector<uint16_t> &b,
            uint16_t bits)
{
    EXPECT_EQ(a.size(), b.size());
    if (a.empty() || a.size() != b.size())
    {
        return 0.0;
    }
    double sum = 0.0;
    for (size_t i = 0; i < a.size(); ++i)
    {
        const double d = static_cast<double>(a[i]) - static_cast<double>(b[i]);
        sum += d * d;
    }
    if (sum == 0.0)
    {
        return std::numeric_limits<double>::infinity();
    }
    const double peak = static_cast<double>((1U << bits) - 1U);
    return 10.0 * std::log10(peak * peak * static_cast<double>(a.size()) / sum);
}

std::vector<uint16_t> widen8(const std::vector<uint8_t> &bytes)
{
    std::vector<uint16_t> out(bytes.size());
    std::copy(bytes.begin(), bytes.end(), out.begin());
    return out;
}

std::vector<uint16_t> native16(const std::vector<uint8_t> &bytes)
{
    std::vector<uint16_t> out(bytes.size() / 2);
    std::memcpy(out.data(), bytes.data(), out.size() * sizeof(uint16_t));
    return out;
}

/* Smooth gradient plus deterministic noise of +-16. */
uint8_t texture8(uint32_t x, uint32_t y, uint16_t c)
{
    const int base = static_cast<int>((x * 3 + y * 2 + c * 50U) % 200U) + 28;
    const int noise =
        static_cast<int>((x * 37 + y * 101 + c * 7U + x * y * 13) % 33U) - 16;
    return static_cast<uint8_t>(std::clamp(base + noise, 0, 255));
}

std::vector<uint8_t> textureImage(uint32_t width, uint32_t height,
                                  uint16_t samples)
{
    std::vector<uint8_t> out(static_cast<size_t>(width) * height * samples);
    size_t i = 0;
    for (uint32_t y = 0; y < height; ++y)
    {
        for (uint32_t x = 0; x < width; ++x)
        {
            for (uint16_t c = 0; c < samples; ++c)
            {
                out[i++] = texture8(x, y, c);
            }
        }
    }
    return out;
}

void setTargets(TIFF *tif, double psnrTarget, double ratioTarget)
{
    if (psnrTarget != 0.0)
    {
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_JPEG2000_PSNR, psnrTarget), 1);
    }
    if (ratioTarget != 0.0)
    {
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_JPEG2000_RATIO, ratioTarget), 1);
    }
}

/* Write data as one strip of the given number of rows after configure()
 * has set the fields, then read back the raw and the decoded strip. */
void roundTripStrip(const std::function<void(TIFF *)> &configure, uint32_t rows,
                    const std::vector<uint8_t> &data, std::vector<uint8_t> &raw,
                    std::vector<uint8_t> &decoded)
{
    MemoryTiff mem;
    TiffPtr tif(mem.open("wl"), TIFFClose);
    ASSERT_NE(tif, nullptr);
    ASSERT_NO_FATAL_FAILURE(configure(tif.get()));
    ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_ROWSPERSTRIP, rows), 1);
    const auto size = static_cast<tmsize_t>(data.size());
    ASSERT_EQ(TIFFWriteEncodedStrip(tif.get(), 0,
                                    const_cast<uint8_t *>(data.data()), size),
              size);
    tif.reset();
    tif.reset(mem.open("r"));
    ASSERT_NE(tif, nullptr);
    const tmsize_t rawSize = TIFFRawStripSize(tif.get(), 0);
    ASSERT_GT(rawSize, 0);
    raw = std::vector<uint8_t>(static_cast<size_t>(rawSize));
    ASSERT_EQ(TIFFReadRawStrip(tif.get(), 0, raw.data(), rawSize), rawSize);
    decoded = std::vector<uint8_t>(data.size());
    ASSERT_EQ(TIFFReadEncodedStrip(tif.get(), 0, decoded.data(), size), size);
}

std::function<void(TIFF *)> rgb8(uint32_t width, uint32_t height,
                                 double psnrTarget, double ratioTarget)
{
    return [=](TIFF *tif)
    {
        ASSERT_NO_FATAL_FAILURE(
            setFields(tif, width, height, 3, 8, SAMPLEFORMAT_UINT));
        ASSERT_NO_FATAL_FAILURE(setTargets(tif, psnrTarget, ratioTarget));
    };
}

TEST_F(Jpeg2000, LossyTargetsDefaultToZero)
{
    MemoryTiff mem;
    TiffPtr tif(mem.open("wl"), TIFFClose);
    ASSERT_NO_FATAL_FAILURE(
        setFields(tif.get(), 8, 8, 3, 8, SAMPLEFORMAT_UINT));
    double value = -1.0;
    ASSERT_EQ(TIFFGetField(tif.get(), TIFFTAG_JPEG2000_PSNR, &value), 1);
    EXPECT_DOUBLE_EQ(value, 0.0);
    value = -1.0;
    ASSERT_EQ(TIFFGetField(tif.get(), TIFFTAG_JPEG2000_RATIO, &value), 1);
    EXPECT_DOUBLE_EQ(value, 0.0);
    ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_JPEG2000_PSNR, 40.0), 1);
    ASSERT_EQ(TIFFGetField(tif.get(), TIFFTAG_JPEG2000_PSNR, &value), 1);
    EXPECT_DOUBLE_EQ(value, 40.0);
    ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_JPEG2000_RATIO, 12.5), 1);
    ASSERT_EQ(TIFFGetField(tif.get(), TIFFTAG_JPEG2000_RATIO, &value), 1);
    EXPECT_DOUBLE_EQ(value, 12.5);
    ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_JPEG2000_RATIO, 0.0), 1);
    ASSERT_EQ(TIFFGetField(tif.get(), TIFFTAG_JPEG2000_RATIO, &value), 1);
    EXPECT_DOUBLE_EQ(value, 0.0);
}

TEST_F(Jpeg2000, InvalidLossyTargetsAreRefused)
{
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double inf = std::numeric_limits<double>::infinity();
    MemoryTiff mem;
    ErrorCapture diag;
    TiffPtr tif(mem.open("wl", diag.options()), TIFFClose);
    ASSERT_NO_FATAL_FAILURE(
        setFields(tif.get(), 8, 8, 3, 8, SAMPLEFORMAT_UINT));
    ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_JPEG2000_PSNR, 30.0), 1);
    ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_JPEG2000_RATIO, 10.0), 1);
    for (const double bad : {-1.0, nan, inf, -inf, 1e-45, 0.001, 1000.5, 1e39})
    {
        SCOPED_TRACE(bad);
        EXPECT_EQ(TIFFSetField(tif.get(), TIFFTAG_JPEG2000_PSNR, bad), 0);
        double value = 0.0;
        ASSERT_EQ(TIFFGetField(tif.get(), TIFFTAG_JPEG2000_PSNR, &value), 1);
        EXPECT_DOUBLE_EQ(value, 30.0);
    }
    EXPECT_TRUE(
        diag.errorsContain("JPEG2000_PSNR must be 0 or from 0.01 to 1000"));
    for (const double bad : {-1.0, 0.5, 1.0, nan, inf, 1.5e9, 1e39})
    {
        SCOPED_TRACE(bad);
        EXPECT_EQ(TIFFSetField(tif.get(), TIFFTAG_JPEG2000_RATIO, bad), 0);
        double value = 0.0;
        ASSERT_EQ(TIFFGetField(tif.get(), TIFFTAG_JPEG2000_RATIO, &value), 1);
        EXPECT_DOUBLE_EQ(value, 10.0);
    }
    EXPECT_TRUE(diag.errorsContain(
        "JPEG2000_RATIO must be 0, or greater than 1 and at most 1e9"));
}

TEST_F(Jpeg2000, LossyTargetLimitsAreAccepted)
{
    MemoryTiff mem;
    TiffPtr tif(mem.open("wl"), TIFFClose);
    ASSERT_NO_FATAL_FAILURE(
        setFields(tif.get(), 8, 8, 3, 8, SAMPLEFORMAT_UINT));
    for (const double psnrTarget : {0.01, 1000.0})
    {
        EXPECT_EQ(TIFFSetField(tif.get(), TIFFTAG_JPEG2000_PSNR, psnrTarget), 1)
            << psnrTarget;
    }
    for (const double ratioTarget : {1.000001, 1e9})
    {
        EXPECT_EQ(TIFFSetField(tif.get(), TIFFTAG_JPEG2000_RATIO, ratioTarget),
                  1)
            << ratioTarget;
    }
}

/* The most compression either target allows must compress hard, not wrap
 * round to near-lossless output in OpenJPEG's float arithmetic. */
TEST_F(Jpeg2000, ExtremeLossyTargetsCompressHard)
{
    const std::vector<uint8_t> pixels = textureImage(64, 64, 3);
    for (const auto &targets : {std::pair<double, double>(0.0, 1e9),
                                std::pair<double, double>(0.01, 0.0)})
    {
        SCOPED_TRACE(std::to_string(targets.first) + " dB, " +
                     std::to_string(targets.second) + ":1");
        std::vector<uint8_t> raw, decoded;
        ASSERT_NO_FATAL_FAILURE(
            roundTripStrip(rgb8(64, 64, targets.first, targets.second), 64,
                           pixels, raw, decoded));
        EXPECT_EQ(codTransform(raw), 0);
        EXPECT_LE(raw.size(), 512U);
    }
}

TEST_F(Jpeg2000, DefaultEncodingStaysLossless)
{
    const std::vector<uint8_t> pixels = textureImage(64, 64, 3);
    std::vector<uint8_t> raw, decoded;
    ASSERT_NO_FATAL_FAILURE(
        roundTripStrip(rgb8(64, 64, 0.0, 0.0), 64, pixels, raw, decoded));
    EXPECT_EQ(codTransform(raw), 1);
    EXPECT_EQ(codMct(raw), 1);
    EXPECT_EQ(decoded, pixels);
}

TEST_F(Jpeg2000, PsnrTargetEncodesLossy)
{
    const std::vector<uint8_t> pixels = textureImage(64, 64, 3);
    std::vector<uint8_t> lossless, raw, decoded;
    ASSERT_NO_FATAL_FAILURE(
        roundTripStrip(rgb8(64, 64, 0.0, 0.0), 64, pixels, lossless, decoded));
    ASSERT_NO_FATAL_FAILURE(
        roundTripStrip(rgb8(64, 64, 40.0, 0.0), 64, pixels, raw, decoded));
    EXPECT_EQ(codTransform(raw), 0);
    EXPECT_EQ(codMct(raw), 1);
    const double measured = psnr(widen8(decoded), widen8(pixels), 8);
    EXPECT_TRUE(std::isfinite(measured));
    EXPECT_GE(measured, 34.0);
    EXPECT_LT(raw.size(), lossless.size());
}

TEST_F(Jpeg2000, RatioTargetLimitsSize)
{
    const std::vector<uint8_t> pixels = textureImage(64, 64, 3);
    std::vector<uint8_t> raw, decoded;
    ASSERT_NO_FATAL_FAILURE(
        roundTripStrip(rgb8(64, 64, 0.0, 20.0), 64, pixels, raw, decoded));
    EXPECT_EQ(codTransform(raw), 0);
    EXPECT_LE(raw.size(), pixels.size() / 20 + 512);
    EXPECT_GE(psnr(widen8(decoded), widen8(pixels), 8), 20.0);
}

TEST_F(Jpeg2000, BothLossyTargetsFailEncoding)
{
    MemoryTiff mem;
    ErrorCapture diag;
    TiffPtr tif(mem.open("wl", diag.options()), TIFFClose);
    ASSERT_NO_FATAL_FAILURE(rgb8(16, 16, 40.0, 20.0)(tif.get()));
    ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_ROWSPERSTRIP, 16), 1);
    std::vector<uint8_t> pixels = textureImage(16, 16, 3);
    EXPECT_EQ(TIFFWriteEncodedStrip(tif.get(), 0, pixels.data(),
                                    static_cast<tmsize_t>(pixels.size())),
              -1);
    EXPECT_TRUE(diag.errorsContain(
        "JPEG2000_PSNR and JPEG2000_RATIO cannot both be set"));
}

/* Greyscale, 64 columns by 128 rows in two strips of 64, for writing by
 * scanline. The samples are noise, so that a PSNR target and a ratio target
 * give codestreams of very different sizes. */
constexpr uint32_t kScanWidth = 64;
constexpr uint32_t kScanRows = 128;
constexpr uint32_t kScanStripRows = 64;
constexpr size_t kScanStripBytes =
    static_cast<size_t>(kScanWidth) * kScanStripRows;

std::vector<uint8_t> scanNoise()
{
    std::vector<uint8_t> pixels(static_cast<size_t>(kScanWidth) * kScanRows);
    uint32_t seed = 12345;
    for (uint8_t &v : pixels)
    {
        seed = seed * 1103515245U + 12345U;
        v = static_cast<uint8_t>(seed >> 24);
    }
    return pixels;
}

/* Row y of the scanline test image. */
std::vector<uint8_t> scanRow(const std::vector<uint8_t> &pixels, uint32_t y)
{
    const auto width = static_cast<std::ptrdiff_t>(kScanWidth);
    const auto start = pixels.begin() + static_cast<std::ptrdiff_t>(y) * width;
    return {start, start + width};
}

void setScanFields(TIFF *tif)
{
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, kScanWidth), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_IMAGELENGTH, kScanRows), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, kScanStripRows), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, 1), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, 8), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_MINISBLACK),
              1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG), 1);
    ASSERT_EQ(TIFFSetField(tif, TIFFTAG_COMPRESSION, COMPRESSION_JP2000), 1);
}

std::vector<uint8_t> readRawStrip(TIFF *tif, uint32_t strip)
{
    const tmsize_t size = TIFFRawStripSize(tif, strip);
    if (size <= 0)
    {
        return {};
    }
    std::vector<uint8_t> raw(static_cast<size_t>(size));
    if (TIFFReadRawStrip(tif, strip, raw.data(), size) != size)
    {
        return {};
    }
    return raw;
}

/* A target set while writing by scanline applies from the next strip: the
 * rows of the strip already started are encoded as it began. */
TEST_F(Jpeg2000, TargetChangeAppliesFromNextStrip)
{
    const std::vector<uint8_t> pixels = scanNoise();
    MemoryTiff mem;
    TiffPtr tif(mem.open("wl"), TIFFClose);
    ASSERT_NE(tif, nullptr);
    ASSERT_NO_FATAL_FAILURE(setScanFields(tif.get()));
    for (uint32_t y = 0; y < kScanRows; ++y)
    {
        if (y == kScanStripRows)
        {
            ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_JPEG2000_RATIO, 20.0), 1);
        }
        std::vector<uint8_t> row = scanRow(pixels, y);
        ASSERT_EQ(TIFFWriteScanline(tif.get(), row.data(), y, 0), 1) << y;
    }
    ASSERT_EQ(TIFFWriteDirectory(tif.get()), 1);
    tif.reset(mem.open("r"));
    ASSERT_NE(tif, nullptr);
    std::vector<uint8_t> strip(kScanStripBytes);
    ASSERT_EQ(TIFFReadEncodedStrip(tif.get(), 0, strip.data(),
                                   static_cast<tmsize_t>(strip.size())),
              static_cast<tmsize_t>(strip.size()));
    EXPECT_TRUE(std::equal(strip.begin(), strip.end(), pixels.begin()))
        << "strip 0 is not lossless";
    const std::vector<uint8_t> raw1 = readRawStrip(tif.get(), 1);
    ASSERT_FALSE(raw1.empty());
    EXPECT_EQ(codTransform(raw1), 0);
    EXPECT_LE(raw1.size(), kScanStripBytes / 20 + 512);
}

/* A second target set during a strip does not change that strip, which
 * keeps the one it began with; the next strip fails to start until one of
 * them is cleared. */
TEST_F(Jpeg2000, SecondTargetDuringStripAppliesFromNextStrip)
{
    const std::vector<uint8_t> pixels = scanNoise();
    {
        MemoryTiff mem;
        TiffPtr tif(mem.open("wl"), TIFFClose);
        ASSERT_NE(tif, nullptr);
        ASSERT_NO_FATAL_FAILURE(setScanFields(tif.get()));
        ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_JPEG2000_RATIO, 20.0), 1);
        for (uint32_t y = 0; y < kScanRows; ++y)
        {
            if (y == 1)
            {
                ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_JPEG2000_PSNR, 40.0),
                          1);
            }
            std::vector<uint8_t> row = scanRow(pixels, y);
            ASSERT_EQ(TIFFWriteScanline(tif.get(), row.data(), y, 0), 1) << y;
            if (y == kScanStripRows - 1)
            {
                ASSERT_EQ(TIFFFlushData(tif.get()), 1);
                ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_JPEG2000_PSNR, 0.0),
                          1);
            }
        }
        ASSERT_EQ(TIFFWriteDirectory(tif.get()), 1);
        tif.reset(mem.open("r"));
        ASSERT_NE(tif, nullptr);
        const std::vector<uint8_t> raw0 = readRawStrip(tif.get(), 0);
        ASSERT_FALSE(raw0.empty());
        EXPECT_EQ(codTransform(raw0), 0);
        EXPECT_LE(raw0.size(), kScanStripBytes / 20 + 512)
            << "strip 0 was not encoded with the ratio it began with";
    }
    {
        MemoryTiff mem;
        ErrorCapture diag;
        TiffPtr tif(mem.open("wl", diag.options()), TIFFClose);
        ASSERT_NE(tif, nullptr);
        ASSERT_NO_FATAL_FAILURE(setScanFields(tif.get()));
        ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_JPEG2000_RATIO, 20.0), 1);
        for (uint32_t y = 0; y <= kScanStripRows; ++y)
        {
            if (y == 1)
            {
                ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_JPEG2000_PSNR, 40.0),
                          1);
            }
            std::vector<uint8_t> row = scanRow(pixels, y);
            EXPECT_EQ(TIFFWriteScanline(tif.get(), row.data(), y, 0),
                      y < kScanStripRows ? 1 : -1)
                << y;
        }
        EXPECT_TRUE(diag.errorsContain(
            "JPEG2000_PSNR and JPEG2000_RATIO cannot both be set"));
    }
}

TEST_F(Jpeg2000, ClearingOneTargetAllowsTheOther)
{
    const std::vector<uint8_t> pixels = textureImage(64, 64, 3);
    std::vector<uint8_t> raw, decoded;
    const auto configure = [](TIFF *tif)
    {
        ASSERT_NO_FATAL_FAILURE(rgb8(64, 64, 40.0, 20.0)(tif));
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_JPEG2000_PSNR, 0.0), 1);
    };
    ASSERT_NO_FATAL_FAILURE(
        roundTripStrip(configure, 64, pixels, raw, decoded));
    EXPECT_EQ(codTransform(raw), 0);
    EXPECT_LE(raw.size(), pixels.size() / 20 + 512);
}

TEST_F(Jpeg2000, ClearingRatioAllowsPsnr)
{
    const std::vector<uint8_t> pixels = textureImage(64, 64, 3);
    std::vector<uint8_t> raw, decoded;
    const auto configure = [](TIFF *tif)
    {
        ASSERT_NO_FATAL_FAILURE(rgb8(64, 64, 40.0, 20.0)(tif));
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_JPEG2000_RATIO, 0.0), 1);
    };
    ASSERT_NO_FATAL_FAILURE(
        roundTripStrip(configure, 64, pixels, raw, decoded));
    EXPECT_EQ(codTransform(raw), 0);
    EXPECT_GE(psnr(widen8(decoded), widen8(pixels), 8), 34.0);
}

TEST_F(Jpeg2000, LossySixteenBitGrey)
{
    std::vector<uint16_t> samples(32 * 32);
    for (uint32_t y = 0; y < 32; ++y)
    {
        for (uint32_t x = 0; x < 32; ++x)
        {
            samples[y * 32 + x] = static_cast<uint16_t>(
                (x * 2048 + y * 64 + (x * 37 + y * 101) % 257) & 0xFFFFU);
        }
    }
    std::vector<uint8_t> pixels(samples.size() * sizeof(uint16_t));
    std::memcpy(pixels.data(), samples.data(), pixels.size());
    std::vector<uint8_t> raw, decoded;
    const auto configure = [](TIFF *tif)
    {
        ASSERT_NO_FATAL_FAILURE(
            setFields(tif, 32, 32, 1, 16, SAMPLEFORMAT_UINT));
        ASSERT_NO_FATAL_FAILURE(setTargets(tif, 50.0, 0.0));
    };
    ASSERT_NO_FATAL_FAILURE(
        roundTripStrip(configure, 32, pixels, raw, decoded));
    EXPECT_EQ(codTransform(raw), 0);
    EXPECT_EQ(codMct(raw), 0);
    EXPECT_GE(psnr(native16(decoded), samples, 16), 44.0);
}

/* Textured YCbCr data units, not packYCbCr()'s noise, which no lossy
 * coder can keep at useful ratios. Width and rows are multiples of the factors.
 */
std::vector<uint8_t> packTexture(uint32_t width, uint32_t rows, uint16_t subX,
                                 uint16_t subY)
{
    const size_t unit = static_cast<size_t>(subX) * subY + 2;
    std::vector<uint8_t> out(static_cast<size_t>(width / subX) * (rows / subY) *
                             unit);
    size_t n = 0;
    for (uint32_t by = 0; by < rows / subY; ++by)
    {
        for (uint32_t bx = 0; bx < width / subX; ++bx)
        {
            for (uint32_t j = 0; j < subY; ++j)
            {
                for (uint32_t i = 0; i < subX; ++i)
                {
                    out[n++] = texture8(bx * subX + i, by * subY + j, 0);
                }
            }
            out[n++] = texture8(bx, by, 1);
            out[n++] = texture8(bx, by, 2);
        }
    }
    return out;
}

TEST_F(Jpeg2000, LossyYCbCrFourTwoTwo)
{
    const std::vector<uint8_t> packed = packTexture(32, 16, 2, 1);
    std::vector<uint8_t> raw, decoded;
    const auto configure = [](TIFF *tif)
    {
        ASSERT_NO_FATAL_FAILURE(setYCbCrFields(tif, 32, 16, 8, 2, 1));
        ASSERT_NO_FATAL_FAILURE(setTargets(tif, 0.0, 4.0));
    };
    ASSERT_NO_FATAL_FAILURE(
        roundTripStrip(configure, 16, packed, raw, decoded));
    EXPECT_EQ(codTransform(raw), 0);
    EXPECT_EQ(codMct(raw), 0);
    const auto factors = sizFactors(raw.data());
    EXPECT_EQ(factors[0], (std::pair<uint8_t, uint8_t>(1, 1)));
    EXPECT_EQ(factors[1], (std::pair<uint8_t, uint8_t>(2, 1)));
    EXPECT_EQ(factors[2], (std::pair<uint8_t, uint8_t>(2, 1)));
    EXPECT_GE(psnr(widen8(decoded), widen8(packed), 8), 25.0);
}

/* The ratio is relative to the packed strile, which subsampling makes
 * smaller than three full-resolution components. */
TEST_F(Jpeg2000, RatioTargetIsRelativeToYCbCrStrile)
{
    for (const auto &factors : {std::pair<uint16_t, uint16_t>(2, 1),
                                std::pair<uint16_t, uint16_t>(2, 2)})
    {
        const uint16_t h = factors.first;
        const uint16_t v = factors.second;
        SCOPED_TRACE(std::to_string(h) + "x" + std::to_string(v));
        const std::vector<uint8_t> packed = packTexture(64, 64, h, v);
        std::vector<uint8_t> raw, decoded;
        const auto configure = [h, v](TIFF *tif)
        {
            ASSERT_NO_FATAL_FAILURE(setYCbCrFields(tif, 64, 64, 8, h, v));
            ASSERT_NO_FATAL_FAILURE(setTargets(tif, 0.0, 10.0));
        };
        ASSERT_NO_FATAL_FAILURE(
            roundTripStrip(configure, 64, packed, raw, decoded));
        EXPECT_EQ(codTransform(raw), 0);
        EXPECT_LE(raw.size(), packed.size() / 10 + 128);
        EXPECT_GE(raw.size(), packed.size() / 20);
    }
}

TEST_F(Jpeg2000, LossyAperioKakadu)
{
    const std::vector<uint8_t> pixels = textureImage(64, 64, 3);
    std::vector<uint8_t> raw, decoded;
    const auto configure = [](TIFF *tif)
    {
        ASSERT_NO_FATAL_FAILURE(
            setFields(tif, 64, 64, 3, 8, SAMPLEFORMAT_UINT));
        ASSERT_EQ(TIFFSetField(tif, TIFFTAG_COMPRESSION,
                               COMPRESSION_APERIO_JP2000_KAKADU),
                  1);
        ASSERT_NO_FATAL_FAILURE(setTargets(tif, 40.0, 0.0));
    };
    ASSERT_NO_FATAL_FAILURE(
        roundTripStrip(configure, 64, pixels, raw, decoded));
    EXPECT_EQ(codTransform(raw), 0);
    EXPECT_EQ(codMct(raw), 1);
    EXPECT_GE(psnr(widen8(decoded), widen8(pixels), 8), 34.0);
}

TEST_F(Jpeg2000, LossyTargetAppliesToEveryTile)
{
    constexpr uint32_t kSize = 64;
    constexpr uint32_t kTile = 32;
    const std::vector<uint8_t> pixels = textureImage(kSize, kSize, 3);
    const size_t tileBytes = static_cast<size_t>(kTile) * kTile * 3;
    MemoryTiff mem;
    TiffPtr tif(mem.open("wl"), TIFFClose);
    ASSERT_NO_FATAL_FAILURE(rgb8(kSize, kSize, 40.0, 0.0)(tif.get()));
    ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_TILEWIDTH, kTile), 1);
    ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_TILELENGTH, kTile), 1);
    for (uint32_t ty = 0; ty < kSize; ty += kTile)
    {
        for (uint32_t tx = 0; tx < kSize; tx += kTile)
        {
            std::vector<uint8_t> tile(tileBytes);
            for (uint32_t y = 0; y < kTile; ++y)
            {
                std::memcpy(tile.data() + static_cast<size_t>(y) * kTile * 3,
                            pixels.data() +
                                (static_cast<size_t>(ty + y) * kSize + tx) * 3,
                            static_cast<size_t>(kTile) * 3);
            }
            ASSERT_EQ(TIFFWriteTile(tif.get(), tile.data(), tx, ty, 0, 0),
                      static_cast<tmsize_t>(tileBytes));
        }
    }
    tif.reset();
    tif.reset(mem.open("r"));
    ASSERT_NE(tif, nullptr);
    ASSERT_EQ(TIFFNumberOfTiles(tif.get()), 4U);
    std::vector<uint8_t> decoded(pixels.size());
    for (uint32_t t = 0; t < 4; ++t)
    {
        uint64_t *counts = nullptr;
        ASSERT_EQ(TIFFGetField(tif.get(), TIFFTAG_TILEBYTECOUNTS, &counts), 1);
        const auto rawSize = static_cast<tmsize_t>(counts[t]);
        ASSERT_GT(rawSize, 0);
        std::vector<uint8_t> raw(static_cast<size_t>(rawSize));
        ASSERT_EQ(TIFFReadRawTile(tif.get(), t, raw.data(), rawSize), rawSize);
        EXPECT_EQ(codTransform(raw), 0) << "tile " << t;
        std::vector<uint8_t> tile(tileBytes);
        ASSERT_EQ(TIFFReadEncodedTile(tif.get(), t, tile.data(),
                                      static_cast<tmsize_t>(tileBytes)),
                  static_cast<tmsize_t>(tileBytes));
        const uint32_t tx = (t % 2) * kTile;
        const uint32_t ty = (t / 2) * kTile;
        for (uint32_t y = 0; y < kTile; ++y)
        {
            std::memcpy(decoded.data() +
                            (static_cast<size_t>(ty + y) * kSize + tx) * 3,
                        tile.data() + static_cast<size_t>(y) * kTile * 3,
                        static_cast<size_t>(kTile) * 3);
        }
    }
    EXPECT_GE(psnr(widen8(decoded), widen8(pixels), 8), 34.0);
}

TEST_F(Jpeg2000, LossySeparatePlanes)
{
    constexpr uint32_t kSize = 64;
    const size_t plane = static_cast<size_t>(kSize) * kSize;
    const std::vector<uint8_t> pixels = textureImage(kSize, kSize, 3);
    MemoryTiff mem;
    TiffPtr tif(mem.open("wl"), TIFFClose);
    ASSERT_NO_FATAL_FAILURE(setFields(tif.get(), kSize, kSize, 3, 8,
                                      SAMPLEFORMAT_UINT,
                                      PLANARCONFIG_SEPARATE));
    ASSERT_NO_FATAL_FAILURE(setTargets(tif.get(), 40.0, 0.0));
    ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_ROWSPERSTRIP, kSize), 1);
    std::vector<uint8_t> original(pixels.size());
    for (uint16_t c = 0; c < 3; ++c)
    {
        std::vector<uint8_t> strip(plane);
        for (size_t i = 0; i < plane; ++i)
        {
            strip[i] = pixels[i * 3 + c];
        }
        std::copy(strip.begin(), strip.end(),
                  original.begin() + static_cast<std::ptrdiff_t>(c * plane));
        ASSERT_EQ(TIFFWriteEncodedStrip(tif.get(), c, strip.data(),
                                        static_cast<tmsize_t>(plane)),
                  static_cast<tmsize_t>(plane));
    }
    tif.reset();
    tif.reset(mem.open("r"));
    ASSERT_NE(tif, nullptr);
    std::vector<uint8_t> decoded(pixels.size());
    for (uint32_t c = 0; c < 3; ++c)
    {
        const tmsize_t rawSize = TIFFRawStripSize(tif.get(), c);
        ASSERT_GT(rawSize, 0);
        std::vector<uint8_t> raw(static_cast<size_t>(rawSize));
        ASSERT_EQ(TIFFReadRawStrip(tif.get(), c, raw.data(), rawSize), rawSize);
        EXPECT_EQ(codTransform(raw), 0) << "plane " << c;
        EXPECT_EQ(codMct(raw), 0) << "plane " << c;
        ASSERT_EQ(TIFFReadEncodedStrip(tif.get(), c, decoded.data() + c * plane,
                                       static_cast<tmsize_t>(plane)),
                  static_cast<tmsize_t>(plane));
    }
    EXPECT_GE(psnr(widen8(decoded), widen8(original), 8), 34.0);
}

TEST_F(Jpeg2000, RatioTargetOnOneRowStrips)
{
    constexpr uint32_t kWidth = 37;
    constexpr uint32_t kRows = 5;
    const size_t row = static_cast<size_t>(kWidth) * 3;
    const std::vector<uint8_t> pixels = textureImage(kWidth, kRows, 3);
    MemoryTiff mem;
    TiffPtr tif(mem.open("wl"), TIFFClose);
    ASSERT_NO_FATAL_FAILURE(rgb8(kWidth, kRows, 0.0, 20.0)(tif.get()));
    ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_ROWSPERSTRIP, 1), 1);
    for (uint32_t s = 0; s < kRows; ++s)
    {
        std::vector<uint8_t> strip(
            pixels.begin() + static_cast<std::ptrdiff_t>(s * row),
            pixels.begin() + static_cast<std::ptrdiff_t>((s + 1) * row));
        ASSERT_EQ(TIFFWriteEncodedStrip(tif.get(), s, strip.data(),
                                        static_cast<tmsize_t>(row)),
                  static_cast<tmsize_t>(row))
            << "strip " << s;
    }
    tif.reset();
    tif.reset(mem.open("r"));
    ASSERT_NE(tif, nullptr);
    for (uint32_t s = 0; s < kRows; ++s)
    {
        const tmsize_t rawSize = TIFFRawStripSize(tif.get(), s);
        ASSERT_GT(rawSize, 0);
        std::vector<uint8_t> raw(static_cast<size_t>(rawSize));
        ASSERT_EQ(TIFFReadRawStrip(tif.get(), s, raw.data(), rawSize), rawSize);
        EXPECT_EQ(codTransform(raw), 0) << "strip " << s;
        std::vector<uint8_t> strip(row);
        EXPECT_EQ(TIFFReadEncodedStrip(tif.get(), s, strip.data(),
                                       static_cast<tmsize_t>(row)),
                  static_cast<tmsize_t>(row))
            << "strip " << s;
    }
}

TEST_F(Jpeg2000, LossyDecodeDoesNotWrapAtExtremes)
{
    std::vector<uint8_t> pixels(32 * 32);
    for (size_t i = 0; i < pixels.size(); ++i)
    {
        pixels[i] = (i % 32) < 16 ? 0 : 255;
    }
    std::vector<uint8_t> raw, decoded;
    const auto configure = [](TIFF *tif)
    {
        ASSERT_NO_FATAL_FAILURE(
            setFields(tif, 32, 32, 1, 8, SAMPLEFORMAT_UINT));
        ASSERT_NO_FATAL_FAILURE(setTargets(tif, 0.0, 50.0));
    };
    ASSERT_NO_FATAL_FAILURE(
        roundTripStrip(configure, 32, pixels, raw, decoded));
    EXPECT_EQ(codTransform(raw), 0);
    for (size_t i = 0; i < decoded.size(); ++i)
    {
        if ((i % 32) < 16)
        {
            EXPECT_LE(decoded[i], 127) << "sample " << i;
        }
        else
        {
            EXPECT_GE(decoded[i], 128) << "sample " << i;
        }
    }
}

TEST_F(Jpeg2000, LossyTargetsOnReadHandleAreHarmless)
{
    const std::vector<uint8_t> pixels = textureImage(64, 64, 3);
    MemoryTiff mem;
    {
        TiffPtr tif(mem.open("wl"), TIFFClose);
        ASSERT_NO_FATAL_FAILURE(rgb8(64, 64, 0.0, 0.0)(tif.get()));
        ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_ROWSPERSTRIP, 64), 1);
        ASSERT_EQ(TIFFWriteEncodedStrip(tif.get(), 0,
                                        const_cast<uint8_t *>(pixels.data()),
                                        static_cast<tmsize_t>(pixels.size())),
                  static_cast<tmsize_t>(pixels.size()));
    }
    TiffPtr tif(mem.open("r"), TIFFClose);
    ASSERT_NE(tif, nullptr);
    EXPECT_EQ(TIFFSetField(tif.get(), TIFFTAG_JPEG2000_PSNR, 40.0), 1);
    std::vector<uint8_t> decoded(pixels.size());
    ASSERT_EQ(TIFFReadEncodedStrip(tif.get(), 0, decoded.data(),
                                   static_cast<tmsize_t>(decoded.size())),
              static_cast<tmsize_t>(decoded.size()));
    EXPECT_EQ(decoded, pixels);
}

/* Sample i of the 8 x 4 lower-precision test images: 0 first, the maximum
 * last, and a spread of values between. */
uint32_t precisionValue(size_t i, uint16_t prec)
{
    const uint32_t max = sampleMax(prec);
    if (i == 0)
    {
        return 0;
    }
    if (i == 31)
    {
        return max;
    }
    return (static_cast<uint32_t>(i) * 977U + 5U) % (max + 1U);
}

/* Store raw as the single strip of an 8 x 4 MinIsBlack directory with one
 * sample per pixel and decode it. */
void decodeGray(const std::vector<uint8_t> &raw, uint16_t bits, uint16_t format,
                ErrorCapture &diag, std::vector<uint8_t> &out, tmsize_t &result)
{
    MemoryTiff mem;
    TiffPtr tif(mem.open("wl"), TIFFClose);
    ASSERT_NO_FATAL_FAILURE(setFields(tif.get(), 8, 4, 1, bits, format));
    ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_ROWSPERSTRIP, 4), 1);
    std::vector<uint8_t> data(raw);
    ASSERT_EQ(TIFFWriteRawStrip(tif.get(), 0, data.data(),
                                static_cast<tmsize_t>(data.size())),
              static_cast<tmsize_t>(data.size()));
    tif.reset();
    tif.reset(mem.open("r", diag.options()));
    ASSERT_NE(tif, nullptr);
    std::vector<uint8_t> buffer(static_cast<size_t>(TIFFStripSize(tif.get())));
    result = TIFFReadEncodedStrip(tif.get(), 0, buffer.data(), -1);
    out = std::move(buffer);
}

template <size_t N>
std::vector<uint8_t> bytesOf(const std::array<uint8_t, N> &a)
{
    return std::vector<uint8_t>(a.begin(), a.end());
}

uint16_t native16At(const std::vector<uint8_t> &data, size_t index)
{
    uint16_t v = 0;
    std::memcpy(&v, data.data() + index * sizeof(v), sizeof(v));
    return v;
}

/* 12-bit data in 16-bit samples is read unscaled. */
TEST_F(Jpeg2000, Unsigned12BitIn16BitSamples)
{
    ErrorCapture diag;
    std::vector<uint8_t> out;
    tmsize_t result = 0;
    ASSERT_NO_FATAL_FAILURE(
        decodeGray(bytesOf(gray12), 16, SAMPLEFORMAT_UINT, diag, out, result));
    ASSERT_EQ(result, 64);
    for (size_t i = 0; i < 32; ++i)
    {
        EXPECT_EQ(native16At(out, i), precisionValue(i, 12)) << i;
    }
    EXPECT_EQ(native16At(out, 0), 0U);
    EXPECT_EQ(native16At(out, 31), 4095U);
}

/* Signed 12-bit data in 16-bit samples is sign-extended. */
TEST_F(Jpeg2000, Signed12BitIn16BitSamples)
{
    ErrorCapture diag;
    std::vector<uint8_t> out;
    tmsize_t result = 0;
    ASSERT_NO_FATAL_FAILURE(decodeGray(bytesOf(graySigned12), 16,
                                       SAMPLEFORMAT_INT, diag, out, result));
    ASSERT_EQ(result, 64);
    for (size_t i = 0; i < 32; ++i)
    {
        const auto value = static_cast<int16_t>(native16At(out, i));
        EXPECT_EQ(value, static_cast<int32_t>(precisionValue(i, 12)) - 2048)
            << i;
    }
    EXPECT_EQ(static_cast<int16_t>(native16At(out, 0)), -2048);
    EXPECT_EQ(static_cast<int16_t>(native16At(out, 31)), 2047);
}

TEST_F(Jpeg2000, OneAndSevenBitIn8BitSamples)
{
    const std::pair<std::vector<uint8_t>, uint16_t> cases[] = {
        {bytesOf(gray1), 1}, {bytesOf(gray7), 7}};
    for (const auto &[raw, prec] : cases)
    {
        SCOPED_TRACE(prec);
        ErrorCapture diag;
        std::vector<uint8_t> out;
        tmsize_t result = 0;
        ASSERT_NO_FATAL_FAILURE(
            decodeGray(raw, 8, SAMPLEFORMAT_UINT, diag, out, result));
        ASSERT_EQ(result, 32);
        for (size_t i = 0; i < 32; ++i)
        {
            EXPECT_EQ(out[i], precisionValue(i, prec)) << i;
        }
    }
}

/* Each component may have its own precision. */
TEST_F(Jpeg2000, RgbComponentsWithDifferentPrecisions)
{
    ErrorCapture diag;
    std::vector<uint8_t> out;
    tmsize_t result = 0;
    ASSERT_NO_FATAL_FAILURE(decodeRaw(bytesOf(rgb101214), 8, 4, PHOTOMETRIC_RGB,
                                      COMPRESSION_JP2000, 1, 1, diag, out,
                                      result, 16));
    ASSERT_EQ(result, 8 * 4 * 3 * 2);
    const uint16_t precs[3] = {10, 12, 14};
    for (size_t i = 0; i < 32; ++i)
    {
        for (size_t c = 0; c < 3; ++c)
        {
            EXPECT_EQ(native16At(out, i * 3 + c),
                      precisionValue((i + 7 * c) % 32, precs[c]))
                << i << "," << c;
        }
    }
}

/* Lossy decoding is clipped to the codestream precision. lossy12 is a step
 * edge from 0 to 4095; its decoded samples differ from the source but reach
 * both ends of the 12-bit range, where the wavelet's overshoot is clipped. */
TEST_F(Jpeg2000, LossyLowerPrecisionStaysInRange)
{
    const std::vector<uint8_t> raw = bytesOf(lossy12);
    EXPECT_EQ(codTransform(raw), 0);
    ErrorCapture diag;
    std::vector<uint8_t> out;
    tmsize_t result = 0;
    ASSERT_NO_FATAL_FAILURE(
        decodeGray(raw, 16, SAMPLEFORMAT_UINT, diag, out, result));
    ASSERT_EQ(result, 64);
    uint16_t lowest = 0xFFFF;
    uint16_t highest = 0;
    size_t changed = 0;
    for (size_t i = 0; i < 32; ++i)
    {
        const uint16_t value = native16At(out, i);
        lowest = std::min(lowest, value);
        highest = std::max(highest, value);
        changed += value != ((i % 8) < 4 ? 0U : 4095U);
    }
    EXPECT_EQ(lowest, 0U);
    EXPECT_EQ(highest, 4095U);
    EXPECT_GT(changed, 0U);
}

TEST_F(Jpeg2000, PrecisionAboveBitsPerSampleIsRefused)
{
    ErrorCapture diag;
    std::vector<uint8_t> out;
    tmsize_t result = 0;
    ASSERT_NO_FATAL_FAILURE(
        decodeGray(bytesOf(gray12), 8, SAMPLEFORMAT_UINT, diag, out, result));
    EXPECT_EQ(result, -1);
    EXPECT_TRUE(diag.errorsContain("Codestream components do not match"));
}

TEST_F(Jpeg2000, SignednessMismatchIsStillRefused)
{
    const std::pair<std::vector<uint8_t>, uint16_t> cases[] = {
        {bytesOf(graySigned12), SAMPLEFORMAT_UINT},
        {bytesOf(gray12), SAMPLEFORMAT_INT}};
    for (const auto &[raw, format] : cases)
    {
        SCOPED_TRACE(format);
        ErrorCapture diag;
        std::vector<uint8_t> out;
        tmsize_t result = 0;
        ASSERT_NO_FATAL_FAILURE(decodeGray(raw, 16, format, diag, out, result));
        EXPECT_EQ(result, -1);
        EXPECT_TRUE(diag.errorsContain("Codestream components do not match"));
    }
}

/* Aperio YCbCr is converted to RGB at the codestream's precision: offset
 * 2048 and clamp 4095 for 12-bit components in 16-bit samples. */
TEST_F(Jpeg2000, AperioTwelveBitYCbCrDecodesToRgb)
{
    ErrorCapture diag;
    std::vector<uint8_t> out;
    tmsize_t result = 0;
    ASSERT_NO_FATAL_FAILURE(decodeRaw(bytesOf(ycbcr12), 8, 4, PHOTOMETRIC_RGB,
                                      COMPRESSION_APERIO_JP2000_MIL, 1, 1, diag,
                                      out, result, 16));
    ASSERT_EQ(result, 8 * 4 * 3 * 2);
    for (uint32_t y = 0; y < 4; ++y)
    {
        for (uint32_t x = 0; x < 8; ++x)
        {
            for (int c = 0; c < 3; ++c)
            {
                const size_t index = (static_cast<size_t>(y) * 8 + x) * 3 +
                                     static_cast<size_t>(c);
                const uint16_t value = native16At(out, index);
                EXPECT_EQ(value, expectedAperio(sampleY(x, y, 12),
                                                sampleCb(x / 2, y, 12),
                                                sampleCr(x / 2, y, 12), 12, c))
                    << x << "," << y << "," << c;
                EXPECT_LE(value, 4095U);
            }
        }
    }
}

TEST_F(Jpeg2000, AperioYCbCrWithMixedPrecisionIsRefused)
{
    ErrorCapture diag;
    std::vector<uint8_t> out;
    tmsize_t result = 0;
    ASSERT_NO_FATAL_FAILURE(
        decodeRaw(bytesOf(ycbcrMixed), 8, 4, PHOTOMETRIC_RGB,
                  COMPRESSION_APERIO_JP2000_MIL, 1, 1, diag, out, result, 16));
    EXPECT_EQ(result, -1);
    EXPECT_TRUE(diag.errorsContain("Codestream components do not match"));
}

/* Packed YCbCr under 34712 keeps lower-precision values unscaled. */
TEST_F(Jpeg2000, PackedTwelveBitYCbCrIsUnscaled)
{
    ErrorCapture diag;
    std::vector<uint8_t> out;
    tmsize_t result = 0;
    ASSERT_NO_FATAL_FAILURE(decodeRaw(bytesOf(ycbcr12), 8, 4, PHOTOMETRIC_YCBCR,
                                      COMPRESSION_JP2000, 2, 1, diag, out,
                                      result, 16));
    ASSERT_EQ(result, 4 * 4 * 4 * 2);
    size_t index = 0;
    for (uint32_t y = 0; y < 4; ++y)
    {
        for (uint32_t bx = 0; bx < 4; ++bx)
        {
            const uint32_t expected[4] = {
                sampleY(bx * 2, y, 12), sampleY(bx * 2 + 1, y, 12),
                sampleCb(bx, y, 12), sampleCr(bx, y, 12)};
            for (const uint32_t value : expected)
            {
                EXPECT_EQ(native16At(out, index), value)
                    << bx << "," << y << "," << index % 4;
                ++index;
            }
        }
    }
}

/* greyJp2's JP2 header box, which its codestream box follows. */
constexpr std::ptrdiff_t greyJp2Header = 32;
constexpr std::ptrdiff_t greyJp2Codestream = 77;

/* greyJp2 with boxes inserted at an offset, and the JP2 header box
 * lengthened to hold them if `inside`. */
std::vector<uint8_t> greyJp2With(const std::vector<uint8_t> &boxes,
                                 std::ptrdiff_t at, bool inside)
{
    std::vector<uint8_t> jp2(greyJp2.size() + boxes.size());
    auto next = std::copy(greyJp2.begin(), greyJp2.begin() + at, jp2.begin());
    next = std::copy(boxes.begin(), boxes.end(), next);
    std::copy(greyJp2.begin() + at, greyJp2.end(), next);
    if (inside)
    {
        putBigEndian32(
            jp2, greyJp2Header,
            static_cast<uint32_t>(greyJp2Codestream - greyJp2Header +
                                  static_cast<std::ptrdiff_t>(boxes.size())));
    }
    return jp2;
}

/* Read a 16 x 4 greyscale JP2 file as a strip. */
void readGreyJp2(std::vector<uint8_t> jp2, ErrorCapture &diag,
                 std::vector<uint8_t> &out, tmsize_t &result)
{
    MemoryTiff mem;
    TiffPtr tif(mem.open("wl"), TIFFClose);
    ASSERT_NO_FATAL_FAILURE(
        setFields(tif.get(), 16, 4, 1, 8, SAMPLEFORMAT_UINT));
    ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_ROWSPERSTRIP, 4), 1);
    const auto size = static_cast<tmsize_t>(jp2.size());
    ASSERT_EQ(TIFFWriteRawStrip(tif.get(), 0, jp2.data(), size), size);
    tif.reset();
    tif.reset(mem.open("r", diag.options()));
    ASSERT_NE(tif, nullptr);
    out.assign(16 * 4, 0);
    result = TIFFReadEncodedStrip(tif.get(), 0, out.data(), -1);
}

/* A JP2 palette would replace the samples that the TIFF tags describe, and
 * expand one component into as many as 255 channels inside OpenJPEG. A
 * file with one is refused before decoding, wherever the palette box is,
 * and whether or not OpenJPEG would use it. */
TEST_F(Jpeg2000, Jp2PaletteIsRefused)
{
    /* Two 8-bit entries for one channel, and that channel's mapping. */
    const std::vector<uint8_t> palette = {0,   0, 0, 14, 'p', 'c',  'l',
                                          'r', 0, 2, 1,  7,   0x10, 0xE0};
    const std::vector<uint8_t> mapped = {
        0,    0, 0, 14, 'p', 'c', 'l', 'r', 0,   2, 1, 7, 0x10,
        0xE0, 0, 0, 0,  12,  'c', 'm', 'a', 'p', 0, 0, 1, 0};
    /* The header box with a 64-bit length, holding both boxes: the length
     * goes between the box type and the first box in it. */
    const std::vector<uint8_t> inside =
        greyJp2With(mapped, greyJp2Codestream, true);
    std::vector<uint8_t> extended(inside.size() + 8);
    std::copy(inside.begin() + greyJp2Header + 8, inside.end(),
              std::copy(inside.begin(), inside.begin() + greyJp2Header + 8,
                        extended.begin()) +
                  8);
    putBigEndian32(extended, greyJp2Header, 1);
    putBigEndian32(extended, greyJp2Header + 12,
                   getBigEndian32(inside, greyJp2Header) + 8);

    /* A box of the codestream's type inside the header box is not the
     * codestream: OpenJPEG skips it and reads the boxes after it. */
    std::vector<uint8_t> hidden(8 + mapped.size());
    const std::vector<uint8_t> decoy = {0, 0, 0, 8, 'j', 'p', '2', 'c'};
    std::copy(mapped.begin(), mapped.end(),
              std::copy(decoy.begin(), decoy.end(), hidden.begin()));

    for (const auto &[name, jp2] :
         {std::make_pair("in the header box", inside),
          std::make_pair("in the header box after a codestream box",
                         greyJp2With(hidden, greyJp2Codestream, true)),
          std::make_pair("in a header box with a 64-bit length", extended),
          std::make_pair("after the header box",
                         greyJp2With(mapped, greyJp2Codestream, false)),
          std::make_pair("before the header box",
                         greyJp2With(palette, greyJp2Header, false)),
          std::make_pair("without a mapping",
                         greyJp2With(palette, greyJp2Codestream, true))})
    {
        SCOPED_TRACE(name);
        ErrorCapture diag;
        std::vector<uint8_t> out;
        tmsize_t result = 0;
        ASSERT_NO_FATAL_FAILURE(readGreyJp2(jp2, diag, out, result));
        EXPECT_EQ(result, -1);
        EXPECT_TRUE(
            diag.errorsContain("JP2 files with a palette are not supported"));
    }
}

/* Other boxes in the same places are no reason to refuse the file. */
TEST_F(Jpeg2000, OtherJp2BoxesAreIgnored)
{
    const std::vector<uint8_t> other = {0,   0,   0,   12,  'f', 'r',
                                        'e', 'e', 'p', 'c', 'l', 'r'};
    const std::vector<uint8_t> decoy = {0, 0, 0, 8, 'j', 'p', '2', 'c'};
    ErrorCapture diag;
    std::vector<uint8_t> expected;
    tmsize_t result = 0;
    ASSERT_NO_FATAL_FAILURE(
        readGreyJp2({greyJp2.begin(), greyJp2.end()}, diag, expected, result));
    ASSERT_EQ(result, 16 * 4);
    for (const auto &[name, jp2] :
         {std::make_pair("in the header box",
                         greyJp2With(other, greyJp2Codestream, true)),
          std::make_pair("a codestream box in the header box",
                         greyJp2With(decoy, greyJp2Codestream, true)),
          std::make_pair("after the header box",
                         greyJp2With(other, greyJp2Codestream, false)),
          std::make_pair("before the header box",
                         greyJp2With(other, greyJp2Header, false))})
    {
        SCOPED_TRACE(name);
        std::vector<uint8_t> out;
        ASSERT_NO_FATAL_FAILURE(readGreyJp2(jp2, diag, out, result));
        EXPECT_EQ(result, 16 * 4);
        EXPECT_EQ(out, expected);
    }
}

/* Some encoders write a TNsot one lower than the number of tile parts, so
 * that the last part has TPsot equal to TNsot. OpenJPEG looks ahead for the
 * part it was not told about; the codec must leave that correction on, or
 * the tile is decoded from its first parts only. */
TEST_F(Jpeg2000, TilePartCountOneTooLowDecodes)
{
    const std::vector<uint8_t> encoded(tileParts.begin(), tileParts.end());
    std::vector<uint8_t> undercounted(encoded);
    size_t parts = 0;
    for (size_t at = 0; at + 12 <= undercounted.size();)
    {
        if (undercounted[at] != 0xFF || undercounted[at + 1] != 0x90)
        {
            ++at;
            continue;
        }
        ASSERT_EQ(undercounted[at + 11], 3) << "TNsot";
        --undercounted[at + 11];
        ++parts;
        const uint32_t length = getBigEndian32(undercounted, at + 6);
        ASSERT_GE(length, 12U) << "Psot";
        at += length;
    }
    ASSERT_EQ(parts, 3U);

    std::vector<uint8_t> expected(16 * 16);
    for (uint32_t y = 0; y < 16; ++y)
    {
        for (uint32_t x = 0; x < 16; ++x)
        {
            expected[y * 16 + x] = tilePartSample(x, y);
        }
    }
    for (const auto &[name, codestream] :
         {std::make_pair("encoded", encoded),
          std::make_pair("undercounted", undercounted)})
    {
        SCOPED_TRACE(name);
        MemoryTiff mem;
        TiffPtr tif(mem.open("wl"), TIFFClose);
        ASSERT_NO_FATAL_FAILURE(
            setFields(tif.get(), 16, 16, 1, 8, SAMPLEFORMAT_UINT));
        ASSERT_EQ(TIFFSetField(tif.get(), TIFFTAG_ROWSPERSTRIP, 16), 1);
        std::vector<uint8_t> data(codestream);
        ASSERT_EQ(TIFFWriteRawStrip(tif.get(), 0, data.data(),
                                    static_cast<tmsize_t>(data.size())),
                  static_cast<tmsize_t>(data.size()));
        tif.reset();
        tif.reset(mem.open("r"));
        ASSERT_NE(tif, nullptr);
        std::vector<uint8_t> out(expected.size());
        ASSERT_EQ(TIFFReadEncodedStrip(tif.get(), 0, out.data(), -1),
                  static_cast<tmsize_t>(out.size()));
        EXPECT_EQ(out, expected);
    }
}

} // namespace
