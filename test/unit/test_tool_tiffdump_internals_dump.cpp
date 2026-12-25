/*
 * In-process tests of tools/tiffdump/dump.c: the header, the walk of the
 * directories and the reading of each entry, on a scratch file read through
 * its descriptor.  The layouts which end the run are death tests; main()'s
 * part, such as the file name printed before each of several files, is
 * tested by test_tool_tiffdump_*.cpp.
 */

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tiffdump_internals.h"

using namespace tiffdumptool;

namespace
{

using TiffdumpInternalsDump = TiffdumpState;

const char kWidth[] = "ImageWidth (256) SHORT (3) 1<1>\n";

/* The start of the diagnostics of the tool about the scratch file. */
std::string diagnostic(const std::string &message)
{
    return errorText("scratch.tif", message);
}

std::string start(const Format &format, uint64_t next = 0)
{
    return headerText(format.order, format.variant) +
           directoryText(0, firstDirectory(format.variant), next);
}

Bytes widthFile(const Format &format)
{
    return oneDirectory(format.order, format.variant,
                        {shorts(format.order, 256, {1})});
}

Bytes head(const Bytes &bytes, size_t size)
{
    return Bytes(bytes.begin(),
                 bytes.begin() + static_cast<std::ptrdiff_t>(size));
}

/* A file whose entries, all of @p count zero bytes of type BYTE, are held at
 * an offset which is then replaced by @p offset. */
Bytes entryAtOffset(const Format &format, uint64_t offset)
{
    Bytes bytes = oneDirectory(format.order, format.variant,
                               {RawTiff::entryRaw(65001, 1, 16, Bytes(16, 0))});
    const bool big = format.variant == Variant::bigtiff;
    /* The directory's count, then tag, type and count of the entry. */
    const size_t at = static_cast<size_t>(firstDirectory(format.variant)) +
                      (big ? 8 + 12 : 2 + 8);
    const Bytes value = encode(format.order, big ? 8 : 4, {offset});
    std::copy(value.begin(), value.end(),
              bytes.begin() + static_cast<std::ptrdiff_t>(at));
    return bytes;
}

constexpr uint64_t kAllBits = std::numeric_limits<uint64_t>::max();

/* A BigTIFF file of one directory, holding ImageWidth 1, with @p count in
 * place of the directory's count of entries. */
Bytes withDirectoryCount(Order order, uint64_t count)
{
    Bytes bytes =
        oneDirectory(order, Variant::bigtiff, {shorts(order, 256, {1})});
    const Bytes encoded = encode(order, 8, {count});
    std::copy(encoded.begin(), encoded.end(), bytes.begin() + 16);
    return bytes;
}

/* An entry of @p count LONG values at the offset @p offset. */
RawTiff::Entry longsAt(const Format &format, uint64_t count, uint64_t offset)
{
    const size_t slot = format.variant == Variant::bigtiff ? 8 : 4;
    return RawTiff::entryRaw(65001, 4, count,
                             encode(format.order, slot, {offset}));
}

/* "1 2 ... count" */
std::string fromOne(size_t count)
{
    std::string text;
    for (size_t i = 1; i <= count; i++)
    {
        text += (i != 1 ? " " : "") + std::to_string(i);
    }
    return text;
}

TEST_F(TiffdumpInternalsDump, OneDirectoryInEveryFormat)
{
    for (const Format &format : allFormats())
    {
        SCOPED_TRACE(format.name);
        const Output output = dumped(widthFile(format));
        EXPECT_EQ(output.out, start(format) + kWidth);
        EXPECT_EQ(output.err, "");
        EXPECT_EQ(tiffdump_bigtiff, format.variant == Variant::bigtiff ? 1 : 0);
        EXPECT_EQ(tiffdump_swabflag,
                  (format.order == Order::big) != (hostIsBigEndian() != 0));
    }
}

/* Multi-byte values are swapped to the host's order before printing. */
TEST_F(TiffdumpInternalsDump, ValuesOfEveryWidthInEveryFormat)
{
    for (const Format &format : allFormats())
    {
        SCOPED_TRACE(format.name);
        const Order order = format.order;
        const Output output = dumped(oneDirectory(
            order, format.variant,
            {RawTiff::entryRaw(65001, 3, 2, encode(order, 2, {1, 2})),
             RawTiff::entryRaw(65002, 4, 3, encode(order, 4, {3, 4, 5})),
             RawTiff::entryRaw(65003, 5, 2, encode(order, 4, {1, 2, 3, 4})),
             RawTiff::entryRaw(65004, 16, 2, encode(order, 8, {6, 7}))}));
        EXPECT_EQ(output.out, start(format) +
                                  "65001 (0xfde9) SHORT (3) 2<1 2>\n"
                                  "65002 (0xfdea) LONG (4) 3<3 4 5>\n"
                                  "65003 (0xfdeb) RATIONAL (5) 2<0.5 0.75>\n"
                                  "65004 (0xfdec) LONG8 (16) 2<6 7>\n");
        EXPECT_EQ(output.err, "");
    }
}

TEST_F(TiffdumpInternalsDump, TheOptionsReachTheValues)
{
    tiffdump_maxitems = 2;
    tiffdump_hex_mode = 1;
    const Format format = allFormats()[0];
    const Output output =
        dumped(oneDirectory(format.order, format.variant,
                            {shorts(format.order, 65001, {10, 11, 12})}));
    EXPECT_EQ(output.out,
              start(format) + "65001 (0xfde9) SHORT (3) 3<0xa 0xb ...>\n");
}

TEST_F(TiffdumpInternalsDump, AtMostSixtyFourKibibytesOfOneEntry)
{
    tiffdump_maxitems = 100000;
    const Format format = allFormats()[0];
    const Output output = dumped(
        oneDirectory(format.order, format.variant,
                     {RawTiff::entryRaw(65001, 2, 65537, Bytes(65537, 'b'))}));
    EXPECT_EQ(output.out, start(format) + "65001 (0xfde9) ASCII (2) 65537<" +
                              std::string(65536, 'b') + " ...>\n");
}

/* TODO(maintainer): cite the issue number once filed.  An entry of no
 * values, or of a type the tool does not know, is reported as a lack of
 * space. */
TEST_F(TiffdumpInternalsDump, EntriesWithNoBytes)
{
    const Format format = allFormats()[0];
    const Output output =
        dumped(oneDirectory(format.order, format.variant,
                            {shorts(format.order, 65001, {}),
                             RawTiff::entryRaw(65002, 99, 1, Bytes(1, 0))}));
    EXPECT_EQ(output.out, start(format) + "65001 (0xfde9) SHORT (3) 0<>\n"
                                          "65002 (0xfdea) 99 (0x63) 1<>\n");
    EXPECT_EQ(output.err, diagnostic("No space for data for tag 65001") +
                              diagnostic("No space for data for tag 65002"));
}

TEST_F(TiffdumpInternalsDump, AChainAndAStartingOffset)
{
    for (const Format &format : allFormats())
    {
        SCOPED_TRACE(format.name);
        RawTiff tiff(format.order, format.variant);
        const uint64_t first = tiff.addIfd({shorts(format.order, 256, {1})});
        const uint64_t second = tiff.addIfd({shorts(format.order, 256, {1})});
        const std::string header = headerText(format.order, format.variant);
        std::string both = header;
        both += directoryText(0, first, second);
        both += kWidth;
        both += '\n';
        both += directoryText(1, second);
        both += kWidth;
        EXPECT_EQ(dumped(tiff.bytes()).out, both);
        EXPECT_EQ(dumped(tiff.bytes(), second).out,
                  header + directoryText(0, second) + kWidth);
    }
}

TEST_F(TiffdumpInternalsDump, AValueWhichCannotBeRead)
{
    for (const Format &format : allFormats())
    {
        SCOPED_TRACE(format.name);
        const Output output = dumped(entryAtOffset(format, 100000));
        EXPECT_EQ(output.out, start(format) + "65001 (0xfde9) BYTE (1) 16<>\n");
        EXPECT_EQ(output.err,
                  diagnostic("Read error accessing tag 65001 value"));
    }
}

/* An offset which is negative as a file offset cannot be sought. */
TEST_F(TiffdumpInternalsDump, AValueWhichCannotBeSought)
{
    const Format format = allFormats()[2];
    const Output output = dumped(entryAtOffset(format, 0x8000000000000000ULL));
    EXPECT_EQ(output.out, start(format) + "65001 (0xfde9) BYTE (1) 16<>\n");
    EXPECT_EQ(output.err, diagnostic("Seek error accessing tag 65001 value"));
}

TEST_F(TiffdumpInternalsDump, ATruncatedDirectory)
{
    for (const Format &format : allFormats())
    {
        SCOPED_TRACE(format.name);
        const bool big = format.variant == Variant::bigtiff;
        const size_t entries =
            static_cast<size_t>(firstDirectory(format.variant) + (big ? 8 : 2));
        const Output output = dumped(head(widthFile(format), entries + 3));
        EXPECT_EQ(output.out, start(format));
        EXPECT_EQ(output.err,
                  diagnostic("Could only read 0 of 1 entries in directory at "
                             "offset " +
                             std::to_string(firstDirectory(format.variant))));
    }
}

/* TODO(maintainer): cite the issue number once filed.  A next pointer cut
 * short by the end of the file is taken to be 0. */
TEST_F(TiffdumpInternalsDump, ATruncatedNextPointer)
{
    for (const Format &format : allFormats())
    {
        SCOPED_TRACE(format.name);
        const Bytes whole = widthFile(format);
        const Output output = dumped(head(whole, whole.size() - 1));
        EXPECT_EQ(output.out, start(format) + kWidth);
        EXPECT_EQ(output.err, "");
    }
}

TEST_F(TiffdumpInternalsDump, ABigTiffEntryCountAboveSixteenBits)
{
    for (const Order order : {Order::little, Order::big})
    {
        for (const uint64_t count : {uint64_t{65536}, kAllBits})
        {
            SCOPED_TRACE(count);
            const Output output = dumped(withDirectoryCount(order, count));
            EXPECT_EQ(output.out, headerText(order, Variant::bigtiff));
            EXPECT_EQ(output.err,
                      diagnostic("Sanity check on directory count failed"));
        }
    }
}

/* 65535 is allowed, and reads the one entry which is there; the rest of the
 * bytes are too few for a second. */
TEST_F(TiffdumpInternalsDump, TheLargestBigTiffEntryCount)
{
    for (const Order order : {Order::little, Order::big})
    {
        const Output output = dumped(withDirectoryCount(order, 65535));
        EXPECT_EQ(output.out, headerText(order, Variant::bigtiff) +
                                  directoryText(0, 16) + kWidth);
        EXPECT_EQ(output.err,
                  diagnostic("Could only read 1 of 65535 entries in directory "
                             "at offset 16"));
    }
}

/* A header alone, with a first directory offset of 0. */
TEST_F(TiffdumpInternalsDump, NoDirectory)
{
    for (const Format &format : allFormats())
    {
        SCOPED_TRACE(format.name);
        const Output output =
            dumped(RawTiff(format.order, format.variant).bytes());
        EXPECT_EQ(output.out, headerText(format.order, format.variant));
        EXPECT_EQ(output.err, "");
    }
}

/* TODO(maintainer): cite the issue number once filed.  The size of a BigTIFF
 * offset and the reserved word are printed but not checked. */
TEST_F(TiffdumpInternalsDump, TheBigTiffOffsetSizeIsNotChecked)
{
    for (const Order order : {Order::little, Order::big})
    {
        Bytes bytes =
            oneDirectory(order, Variant::bigtiff, {shorts(order, 256, {1})});
        const Bytes sizes = encode(order, 2, {4, 7});
        std::copy(sizes.begin(), sizes.end(), bytes.begin() + 4);
        std::string expected = order == Order::big
                                   ? "Magic: 0x4d4d <big-endian>"
                                   : "Magic: 0x4949 <little-endian>";
        expected += " Version: 0x2b <BigTIFF>\n"
                    "OffsetSize: 0x4 Unused: 0x7\n";
        expected += directoryText(0, 16);
        expected += kWidth;
        const Output output = dumped(bytes);
        EXPECT_EQ(output.out, expected);
        EXPECT_EQ(output.err, "");
    }
}

/* TODO(maintainer): cite the issue number once filed.  A BigTIFF directory
 * offset of 2^64 - 1 is the failure value of the seek, so the failed seek
 * passes for a good one and the bytes which follow the header are read as
 * the directory.  This relies on a failed seek leaving the position
 * unchanged, which is untested on Windows. */
TEST_F(TiffdumpInternalsDump, ADirectoryOffsetOfAllBits)
{
    for (const Order order : {Order::little, Order::big})
    {
        Bytes bytes =
            oneDirectory(order, Variant::bigtiff, {shorts(order, 256, {1})});
        std::fill(bytes.begin() + 8, bytes.begin() + 16, uint8_t{0xff});
        const Output output = dumped(bytes);
        EXPECT_EQ(output.out, headerText(order, Variant::bigtiff) +
                                  directoryText(0, kAllBits) + kWidth);
        EXPECT_EQ(output.err, "");
    }
}

/* TODO(maintainer): cite the issue number once filed.  A BigTIFF value
 * offset of 2^64 - 1 likewise passes the seek, and the bytes which follow
 * the directory are printed as the value.  Untested on Windows, as above. */
TEST_F(TiffdumpInternalsDump, AValueOffsetOfAllBits)
{
    for (const Order order : {Order::little, Order::big})
    {
        const Format format = {order, Variant::bigtiff, ""};
        const Bytes file = oneDirectory(order, Variant::bigtiff,
                                        {longsAt(format, 3, kAllBits)});
        const Bytes after = encode(order, 4, {11, 22, 33});
        Bytes bytes(file.size() + after.size());
        std::copy(after.begin(), after.end(),
                  std::copy(file.begin(), file.end(), bytes.begin()));
        const Output output = dumped(bytes);
        EXPECT_EQ(output.out, headerText(order, Variant::bigtiff) +
                                  directoryText(0, 16) +
                                  "65001 (0xfde9) LONG (4) 3<11 22 33>\n");
        EXPECT_EQ(output.err, "");
    }
}

/* A count whose size in bytes does not fit the entry: the values at the
 * offset are read, as many as -m allows. */
TEST_F(TiffdumpInternalsDump, CountsTooLargeToRead)
{
    constexpr uint64_t count = 0xffffffffULL;
    for (const Format &format : allFormats())
    {
        SCOPED_TRACE(format.name);
        RawTiff tiff(format.order, format.variant);
        std::vector<uint64_t> values(30);
        for (size_t i = 0; i < values.size(); i++)
        {
            values[i] = i + 1;
        }
        const Bytes data = encode(format.order, 4, values);
        const uint64_t at = tiff.addData(data.data(), data.size());
        const uint64_t directory = tiff.addIfd({longsAt(format, count, at)});
        std::string head = headerText(format.order, format.variant);
        head += directoryText(0, directory);
        head += "65001 (0xfde9) LONG (4) ";
        head += std::to_string(count);
        head += '<';

        tiffdump_maxitems = 24;
        Output output = dumped(tiff.bytes());
        EXPECT_EQ(output.out, head + fromOne(24) + " ...>\n");
        EXPECT_EQ(output.err, "");
        /* With room for more values than the file holds, the read fails. */
        tiffdump_maxitems = 100000;
        output = dumped(tiff.bytes());
        EXPECT_EQ(output.out, head + ">\n");
        EXPECT_EQ(output.err,
                  diagnostic("Read error accessing tag 65001 value"));
    }
}

/* The magic number "EP" of the Microsoft Document Imaging format is read
 * as little-endian TIFF. */
TEST_F(TiffdumpInternalsDump, TheMdiMagicNumber)
{
    if (hostIsBigEndian() != 0)
    {
        GTEST_SKIP() << "the MDI numbers accepted depend on the host";
    }
    Bytes bytes = oneDirectory(Order::little, Variant::classic,
                               {shorts(Order::little, 256, {1})});
    bytes[0] = 'E';
    bytes[1] = 'P';
    const Output output = dumped(bytes);
    EXPECT_EQ(output.out,
              "Magic: 0x5045 <little-endian> Version: 0x2a <ClassicTIFF>\n" +
                  directoryText(0, 8) + kWidth);
    EXPECT_EQ(output.err, "");
}

/* Nothing of one file is left for the next, given the reset which main()
 * makes. */
TEST_F(TiffdumpInternalsDump, OneFileAfterAnother)
{
    for (const Format &first : allFormats())
    {
        for (const Format &second : allFormats())
        {
            SCOPED_TRACE(std::string(first.name) + ", then " + second.name);
            EXPECT_EQ(dumped(widthFile(first)).out, start(first) + kWidth);
            EXPECT_EQ(dumped(widthFile(second)).out, start(second) + kWidth);
        }
    }
}

/* -------------------------------------------------------------------- */
/* tiffdump_ReadDirectory()                                              */

using TiffdumpInternalsReadDirectory = TiffdumpState;

/* It reads one directory, in the variant and byte order the caller has set,
 * and returns the offset of the next. */
TEST_F(TiffdumpInternalsReadDirectory, ReadsOneDirectory)
{
    for (const Format &format : allFormats())
    {
        SCOPED_TRACE(format.name);
        RawTiff tiff(format.order, format.variant);
        const uint64_t first = tiff.addIfd({shorts(format.order, 256, {1})});
        const uint64_t second = tiff.addIfd({shorts(format.order, 256, {1})});
        const int fd = openInput(tiff.bytes());
        ASSERT_GE(fd, 0);
        tiffdump_bigtiff = format.variant == Variant::bigtiff;
        tiffdump_swabflag =
            (format.order == Order::big) != (hostIsBigEndian() != 0);
        uint64_t next = 0;
        const Output output =
            capture([&next, fd, first]
                    { next = tiffdump_ReadDirectory(fd, 5, first); });
        EXPECT_EQ(next, second);
        EXPECT_EQ(output.out, directoryText(5, first, second) + kWidth);
        EXPECT_EQ(output.err, "");
    }
}

TEST_F(TiffdumpInternalsReadDirectory, OffsetZeroIsTheEnd)
{
    uint64_t next = 1;
    const Output output =
        capture([&next] { next = tiffdump_ReadDirectory(-1, 0, 0); });
    EXPECT_EQ(next, 0U);
    EXPECT_EQ(output.out, "");
    EXPECT_EQ(output.err, "");
}

/* -------------------------------------------------------------------- */
/* The files which end the run                                           */

#ifdef GTEST_HAS_DEATH_TEST

class TiffdumpInternalsDumpDeathTest : public TiffdumpState
{
  protected:
    /* Expect tiffdump_dump() of @p bytes to report @p message, a regular
     * expression, and to exit with a failure status. */
    void expectFatal(const Bytes &bytes, const std::string &message)
    {
        const int fd = openInput(bytes);
        ASSERT_GE(fd, 0);
        EXPECT_EXIT(
            {
                std::fputs("calling\n", stderr);
                tiffdump_dump(fd, 0);
            },
            ::testing::ExitedWithCode(EXIT_FAILURE),
            "calling\nscratch.tif: " + message + "\\.\n");
    }
};

TEST_F(TiffdumpInternalsDumpDeathTest, AShortHeader)
{
    const Format classic = allFormats()[0];
    const Format bigtiff = allFormats()[2];
    ASSERT_NO_FATAL_FAILURE(expectFatal(head(widthFile(classic), 3),
                                        "Error while reading TIFF header"));
    ASSERT_NO_FATAL_FAILURE(expectFatal(head(widthFile(classic), 7),
                                        "Error while reading TIFF header"));
    ASSERT_NO_FATAL_FAILURE(expectFatal(head(widthFile(bigtiff), 15),
                                        "Error while reading TIFF header"));
}

TEST_F(TiffdumpInternalsDumpDeathTest, ABadMagicOrVersionNumber)
{
    Bytes bytes = widthFile(allFormats()[0]);
    bytes[0] = 'X';
    bytes[1] = 'X';
    ASSERT_NO_FATAL_FAILURE(expectFatal(
        bytes, "Not a TIFF or MDI file, bad magic number 22616 \\(0x5858\\)"));
    bytes = widthFile(allFormats()[0]);
    bytes[2] = 44;
    ASSERT_NO_FATAL_FAILURE(expectFatal(
        bytes, "Not a TIFF file, bad version number 44 \\(0x2c\\)"));
}

TEST_F(TiffdumpInternalsDumpDeathTest, AShortDirectoryCount)
{
    for (const size_t i : {size_t{0}, size_t{2}})
    {
        const Format format = allFormats()[i];
        ASSERT_NO_FATAL_FAILURE(expectFatal(
            head(widthFile(format),
                 static_cast<size_t>(firstDirectory(format.variant)) + 1),
            "Error while reading directory count"));
    }
}

/* A directory offset which is negative as a file offset cannot be sought. */
TEST_F(TiffdumpInternalsDumpDeathTest, ADirectoryWhichCannotBeSought)
{
    Bytes bytes = head(widthFile(allFormats()[2]), 16);
    bytes[15] = 0x80;
    ASSERT_NO_FATAL_FAILURE(
        expectFatal(bytes, "Seek error accessing TIFF directory"));
}

TEST_F(TiffdumpInternalsDumpDeathTest, ALoopOfDirectories)
{
    const Format format = allFormats()[0];
    RawTiff tiff(format.order, format.variant);
    RawTiff::IfdOptions options;
    options.nextIfdOffset = firstDirectory(format.variant);
    tiff.addIfd({shorts(format.order, 256, {1})}, options);
    ASSERT_NO_FATAL_FAILURE(expectFatal(
        tiff.bytes(), "Cycle detected in chaining of TIFF directories!"));
}

#endif /* GTEST_HAS_DEATH_TEST */

} // namespace
