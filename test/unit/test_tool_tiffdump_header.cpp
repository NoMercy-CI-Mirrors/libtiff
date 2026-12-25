/*
 * Black-box tests of the file header as tiffdump reads it: both variants
 * and byte orders, short files, and bad magic and version numbers.
 */

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tool_tiffdump.h"

using namespace tiffdumptool;

namespace
{

/* Write @p bytes and expect the tool to stop with the diagnostic
 * @p message, having printed nothing but the file's name. */
void expectHeaderFailure(const Bytes &bytes, const std::string &message)
{
    Files files;
    const std::string path = files.write("bad", bytes);
    ASSERT_FALSE(path.empty());
    EXPECT_TRUE(
        dumps(runTiffdump({path}), 1, path + ":\n", errorText(path, message)));
}

bool hostIsLittleEndian()
{
    const uint16_t one = 1;
    unsigned char first = 0;
    std::memcpy(&first, &one, 1);
    return first == 1;
}

/* A header alone, with a first directory offset of 0. */
TEST(TiffdumpHeader, NoDirectory)
{
    Files files;
    for (const Format &format : allFormats())
    {
        SCOPED_TRACE(format.name);
        const RawTiff tiff(format.order, format.variant);
        const std::string path = files.write("header", tiff.bytes());
        ASSERT_FALSE(path.empty());
        EXPECT_TRUE(
            dumps(runTiffdump({path}), 0,
                  path + ":\n" + headerText(format.order, format.variant)));
    }
}

TEST(TiffdumpHeader, FileShorterThanTheHeader)
{
    for (const Format &format : allFormats())
    {
        const Bytes whole = RawTiff(format.order, format.variant).bytes();
        for (size_t length = 0; length < whole.size(); length++)
        {
            SCOPED_TRACE(std::string(format.name) + ", " +
                         std::to_string(length) + " bytes");
            const Bytes part(whole.begin(),
                             whole.begin() +
                                 static_cast<std::ptrdiff_t>(length));
            ASSERT_NO_FATAL_FAILURE(
                expectHeaderFailure(part, "Error while reading TIFF header"));
        }
    }
}

/* A magic number whose value is the same in either host byte order. */
TEST(TiffdumpHeader, BadMagicNumber)
{
    ASSERT_NO_FATAL_FAILURE(expectHeaderFailure(
        {'X', 'X', 42, 0, 0, 0, 0, 0},
        "Not a TIFF or MDI file, bad magic number 22616 (0x5858)"));
}

TEST(TiffdumpHeader, BadVersionNumber)
{
    ASSERT_NO_FATAL_FAILURE(
        expectHeaderFailure({'I', 'I', 44, 0, 0, 0, 0, 0},
                            "Not a TIFF file, bad version number 44 (0x2c)"));
    ASSERT_NO_FATAL_FAILURE(
        expectHeaderFailure({'M', 'M', 0, 44, 0, 0, 0, 0},
                            "Not a TIFF file, bad version number 44 (0x2c)"));
    /* The version is read in the byte order the magic number names. */
    ASSERT_NO_FATAL_FAILURE(expectHeaderFailure(
        {'M', 'M', 42, 0, 0, 0, 0, 0},
        "Not a TIFF file, bad version number 10752 (0x2a00)"));
    ASSERT_NO_FATAL_FAILURE(expectHeaderFailure(
        {'I', 'I', 0, 0}, "Not a TIFF file, bad version number 0 (0)"));
}

/* TODO(maintainer): cite the issue number once filed.  The size of a
 * BigTIFF offset and the reserved word are printed but not checked. */
TEST(TiffdumpHeader, BigTiffOffsetSizeIsNotChecked)
{
    Files files;
    for (const Order order : {Order::little, Order::big})
    {
        RawTiff tiff(order, Variant::bigtiff);
        tiff.addIfd({shorts(order, 256, {5})});
        Bytes bytes = tiff.bytes();
        const Bytes sizes = encode(order, 2, {4, 7});
        std::memcpy(bytes.data() + 4, sizes.data(), sizes.size());
        const std::string path = files.write("size", bytes);
        ASSERT_FALSE(path.empty());
        std::string expected = path + ":\n";
        expected += order == Order::big ? "Magic: 0x4d4d <big-endian>"
                                        : "Magic: 0x4949 <little-endian>";
        expected += " Version: 0x2b <BigTIFF>\n"
                    "OffsetSize: 0x4 Unused: 0x7\n";
        expected += directoryText(0, 16);
        expected += "ImageWidth (256) SHORT (3) 1<5>\n";
        EXPECT_TRUE(dumps(runTiffdump({path}), 0, expected));
    }
}

/* The magic number "EP" of the Microsoft Document Imaging format is read
 * as little-endian TIFF. */
TEST(TiffdumpHeader, MdiMagicNumber)
{
    if (!hostIsLittleEndian())
    {
        GTEST_SKIP() << "the MDI numbers accepted depend on the host";
    }
    RawTiff tiff(Order::little, Variant::classic);
    tiff.addIfd({shorts(Order::little, 256, {5})});
    Bytes bytes = tiff.bytes();
    bytes[0] = 'E';
    bytes[1] = 'P';
    Files files;
    const std::string path = files.write("mdi", bytes);
    ASSERT_FALSE(path.empty());
    EXPECT_TRUE(dumps(runTiffdump({path}), 0,
                      path + ":\n" +
                          "Magic: 0x5045 <little-endian> Version: 0x2a "
                          "<ClassicTIFF>\n" +
                          directoryText(0, 8) +
                          "ImageWidth (256) SHORT (3) 1<5>\n"));

    /* The same two bytes the other way round are refused. */
    bytes[0] = 'P';
    bytes[1] = 'E';
    ASSERT_NO_FATAL_FAILURE(expectHeaderFailure(
        bytes, "Not a TIFF or MDI file, bad magic number 17744 (0x4550)"));
}

} // namespace
