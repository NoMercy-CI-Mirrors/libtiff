/*
 * Black-box tests of tiffdump's walk of the directories and of values held
 * at offsets: chains and loops, offsets past the end of the file, truncated
 * directories, and counts too large to read.
 */

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tool_tiffdump.h"

using namespace tiffdumptool;

namespace
{

constexpr uint64_t kAllBits = std::numeric_limits<uint64_t>::max();

std::string widthLine(uint64_t value)
{
    return "ImageWidth (256) SHORT (3) 1<" + std::to_string(value) + ">\n";
}

/* A chain of @p count directories, the n-th holding ImageWidth n + 1. */
struct Chain
{
    Bytes bytes;
    std::vector<uint64_t> offsets;
};

Chain makeChain(const Format &format, size_t count)
{
    RawTiff tiff(format.order, format.variant);
    Chain chain;
    chain.offsets = std::vector<uint64_t>(count);
    for (size_t i = 0; i < count; i++)
    {
        chain.offsets[i] = tiff.addIfd(
            {shorts(format.order, 256, {static_cast<uint64_t>(i) + 1})});
    }
    chain.bytes = tiff.bytes();
    return chain;
}

TEST(TiffdumpDirectories, ChainIsFollowedAndNumbered)
{
    Files files;
    for (const Format &format : allFormats())
    {
        SCOPED_TRACE(format.name);
        const Chain chain = makeChain(format, 3);
        const std::string path = files.write("chain", chain.bytes);
        ASSERT_FALSE(path.empty());
        const std::vector<uint64_t> &at = chain.offsets;
        EXPECT_TRUE(
            dumps(runTiffdump({path}), 0,
                  path + ":\n" + headerText(format.order, format.variant) +
                      directoryText(0, at[0], at[1]) + widthLine(1) + "\n" +
                      directoryText(1, at[1], at[2]) + widthLine(2) + "\n" +
                      directoryText(2, at[2]) + widthLine(3)));
    }
}

/* -o starts the walk at the given directory, which is numbered 0. */
TEST(TiffdumpDirectories, OffsetOptionStartsTheChain)
{
    Files files;
    for (const Format &format : allFormats())
    {
        SCOPED_TRACE(format.name);
        const Chain chain = makeChain(format, 3);
        const std::string path = files.write("chain", chain.bytes);
        ASSERT_FALSE(path.empty());
        const std::vector<uint64_t> &at = chain.offsets;
        const std::string expected =
            path + ":\n" + headerText(format.order, format.variant) +
            directoryText(0, at[1], at[2]) + widthLine(2) + "\n" +
            directoryText(1, at[2]) + widthLine(3);
        char hex[24];
        std::snprintf(hex, sizeof(hex), "0x%llx",
                      static_cast<unsigned long long>(at[1]));
        char octal[24];
        std::snprintf(octal, sizeof(octal), "0%llo",
                      static_cast<unsigned long long>(at[1]));
        for (const std::string &offset :
             {std::to_string(at[1]), std::string(hex), std::string(octal),
              std::to_string(at[1]) + "junk"})
        {
            SCOPED_TRACE(offset);
            EXPECT_TRUE(dumps(runTiffdump({"-o", offset, path}), 0, expected));
        }
        /* The last -o wins. */
        EXPECT_TRUE(dumps(runTiffdump({"-o", std::to_string(at[2]), "-o",
                                       std::to_string(at[1]), path}),
                          0, expected));
    }
}

/* TODO(maintainer): cite the issue number once filed.  -o 0, and a value
 * of -o which is not a number, list from the header's directory. */
TEST(TiffdumpDirectories, ZeroOrBadOffsetOptionIsIgnored)
{
    Files files;
    const Format format = allFormats()[0];
    const Chain chain = makeChain(format, 1);
    const std::string path = files.write("chain", chain.bytes);
    ASSERT_FALSE(path.empty());
    for (const char *offset : {"0", "abc", ""})
    {
        SCOPED_TRACE(offset);
        EXPECT_TRUE(dumps(runTiffdump({"-o", offset, path}), 0,
                          oneDirectoryText(path, format.order, format.variant,
                                           widthLine(1))));
    }
}

TEST(TiffdumpDirectories, DirectoryOffsetPastTheEnd)
{
    Files files;
    for (const Format &format : allFormats())
    {
        SCOPED_TRACE(format.name);
        const Chain chain = makeChain(format, 1);
        const std::string good = files.write("good", chain.bytes);
        ASSERT_FALSE(good.empty());
        const std::string head =
            ":\n" + headerText(format.order, format.variant);
        /* From -o: past the end, and one byte before it. */
        for (const uint64_t offset :
             {uint64_t{100000}, uint64_t{chain.bytes.size() - 1}})
        {
            EXPECT_TRUE(
                dumps(runTiffdump({"-o", std::to_string(offset), good}), 1,
                      good + head,
                      errorText(good, "Error while reading directory count")));
        }
        /* From the header. */
        RawTiff tiff(format.order, format.variant);
        tiff.setFirstIfd(100000);
        const std::string bad = files.write("bad", tiff.bytes());
        ASSERT_FALSE(bad.empty());
        EXPECT_TRUE(
            dumps(runTiffdump({bad}), 1, bad + head,
                  errorText(bad, "Error while reading directory count")));
    }
}

/* A next pointer past the end stops the run after the directories before
 * it. */
TEST(TiffdumpDirectories, NextPointerPastTheEnd)
{
    Files files;
    for (const Format &format : allFormats())
    {
        SCOPED_TRACE(format.name);
        RawTiff tiff(format.order, format.variant);
        const uint64_t first = tiff.addIfd({shorts(format.order, 256, {1})});
        tiff.setNextIfd(first, 100000);
        const std::string path = files.write("next", tiff.bytes());
        ASSERT_FALSE(path.empty());
        EXPECT_TRUE(
            dumps(runTiffdump({path}), 1,
                  path + ":\n" + headerText(format.order, format.variant) +
                      directoryText(0, first, 100000) + widthLine(1) + "\n",
                  errorText(path, "Error while reading directory count")));
    }
}

/* A directory linked to itself, to the one before it, or back over two is
 * dumped once, and the loop reported. */
TEST(TiffdumpDirectories, LoopsAreDetected)
{
    Files files;
    for (const Format &format : allFormats())
    {
        for (size_t length = 1; length <= 3; length++)
        {
            SCOPED_TRACE(std::string(format.name) + ", " +
                         std::to_string(length));
            RawTiff tiff(format.order, format.variant);
            std::vector<uint64_t> at(length);
            for (size_t i = 0; i < length; i++)
            {
                at[i] = tiff.addIfd({shorts(format.order, 256,
                                            {static_cast<uint64_t>(i) + 1})});
            }
            tiff.setNextIfd(at.back(), at.front());
            const std::string path = files.write("loop", tiff.bytes());
            ASSERT_FALSE(path.empty());
            std::string expected =
                path + ":\n" + headerText(format.order, format.variant);
            for (size_t i = 0; i < length; i++)
            {
                expected += (i != 0 ? "\n" : "") +
                            directoryText(static_cast<unsigned>(i), at[i],
                                          at[(i + 1) % length]) +
                            widthLine(i + 1);
            }
            EXPECT_TRUE(
                dumps(runTiffdump({path}), 1, expected,
                      errorText(path, "Cycle detected in chaining of TIFF "
                                      "directories!")));
        }
    }
}

/* The tool follows the chain only: a SubIFD offset is printed as a value,
 * even one which points at the directory itself. */
TEST(TiffdumpDirectories, SubDirectoriesAreNotFollowed)
{
    Files files;
    for (const Format &format : allFormats())
    {
        SCOPED_TRACE(format.name);
        const uint64_t here = firstDirectory(format.variant);
        const std::string path = files.write(
            "sub",
            oneDirectory(
                format.order, format.variant,
                {RawTiff::entryRaw(330, 13, 1, encode(format.order, 4, {here})),
                 RawTiff::entryRaw(34665, 4, 1,
                                   encode(format.order, 4, {here}))}));
        ASSERT_FALSE(path.empty());
        const std::string lines = std::string("SubIFD (330) IFD (13) 1<") +
                                  (here == 8 ? "0x08" : "0x10") + ">\n" +
                                  "34665 (0x8769) LONG (4) 1<" +
                                  std::to_string(here) + ">\n";
        EXPECT_TRUE(
            dumps(runTiffdump({path}), 0,
                  oneDirectoryText(path, format.order, format.variant, lines)));
    }
}

/* TODO(maintainer): cite the issue number once filed.  A directory with
 * fewer entries than it declares is reported, but the exit status is 0 and
 * its next pointer is taken to be 0. */
TEST(TiffdumpDirectories, TruncatedDirectory)
{
    Files files;
    for (const Format &format : allFormats())
    {
        const bool big = format.variant == Variant::bigtiff;
        const size_t countSize = big ? 8 : 2;
        const size_t entrySize = big ? 20 : 12;
        const Bytes whole = oneDirectory(format.order, format.variant,
                                         {shorts(format.order, 256, {1}),
                                          shorts(format.order, 257, {2}),
                                          shorts(format.order, 258, {3})});
        const uint64_t at = firstDirectory(format.variant);
        const std::vector<std::string> lines = {
            widthLine(1), "ImageLength (257) SHORT (3) 1<2>\n",
            "BitsPerSample (258) SHORT (3) 1<3>\n"};
        for (size_t length = 0; length < 3 * entrySize; length++)
        {
            SCOPED_TRACE(std::string(format.name) + ", " +
                         std::to_string(length) + " bytes of entries");
            const size_t size = static_cast<size_t>(at) + countSize + length;
            const std::string path = files.write(
                "cut",
                Bytes(whole.begin(),
                      whole.begin() + static_cast<std::ptrdiff_t>(size)));
            ASSERT_FALSE(path.empty());
            const size_t entries = length / entrySize;
            std::string expected = path + ":\n" +
                                   headerText(format.order, format.variant) +
                                   directoryText(0, at);
            for (size_t i = 0; i < entries; i++)
            {
                expected += lines[i];
            }
            EXPECT_TRUE(dumps(
                runTiffdump({path}), 0, expected,
                errorText(path, "Could only read " + std::to_string(entries) +
                                    " of 3 entries in directory at offset " +
                                    std::to_string(at))));
        }
    }
}

/* TODO(maintainer): cite the issue number once filed.  A next pointer cut
 * short by the end of the file is taken to be 0, without a diagnostic. */
TEST(TiffdumpDirectories, TruncatedNextPointer)
{
    Files files;
    for (const Format &format : allFormats())
    {
        const size_t slot = format.variant == Variant::bigtiff ? 8 : 4;
        RawTiff tiff(format.order, format.variant);
        RawTiff::IfdOptions options;
        options.nextIfdOffset = kAllBits;
        tiff.addIfd({shorts(format.order, 256, {1})}, options);
        const Bytes whole = tiff.bytes();
        for (size_t length = 0; length < slot; length++)
        {
            SCOPED_TRACE(std::string(format.name) + ", " +
                         std::to_string(length) + " bytes of the pointer");
            const std::string path = files.write(
                "next", Bytes(whole.begin(),
                              whole.end() -
                                  static_cast<std::ptrdiff_t>(slot - length)));
            ASSERT_FALSE(path.empty());
            EXPECT_TRUE(dumps(runTiffdump({path}), 0,
                              oneDirectoryText(path, format.order,
                                               format.variant, widthLine(1))));
        }
    }
}

/* A BigTIFF file with @p count in place of the count of one entry. */
Bytes withDirectoryCount(Order order, uint64_t count)
{
    Bytes bytes =
        oneDirectory(order, Variant::bigtiff, {shorts(order, 256, {1})});
    const Bytes encoded = encode(order, 8, {count});
    std::copy(encoded.begin(), encoded.end(), bytes.begin() + 16);
    return bytes;
}

/* TODO(maintainer): cite the issue number once filed.  A BigTIFF entry
 * count above 65535 is reported, no directory is listed and the exit status
 * is 0. */
TEST(TiffdumpDirectories, BigTiffEntryCountAboveSixteenBits)
{
    Files files;
    for (const Order order : {Order::little, Order::big})
    {
        for (const uint64_t count : {uint64_t{65536}, kAllBits})
        {
            const std::string path =
                files.write("count", withDirectoryCount(order, count));
            ASSERT_FALSE(path.empty());
            EXPECT_TRUE(dumps(
                runTiffdump({path}), 0,
                path + ":\n" + headerText(order, Variant::bigtiff),
                errorText(path, "Sanity check on directory count failed")));
        }
    }
}

/* 65535 is allowed, and reads the one entry which is there; the rest of
 * the bytes are too few for a second. */
TEST(TiffdumpDirectories, BigTiffLargestEntryCount)
{
    Files files;
    for (const Order order : {Order::little, Order::big})
    {
        const std::string path =
            files.write("count", withDirectoryCount(order, 65535));
        ASSERT_FALSE(path.empty());
        EXPECT_TRUE(dumps(
            runTiffdump({path}), 0,
            oneDirectoryText(path, order, Variant::bigtiff, widthLine(1)),
            errorText(path, "Could only read 1 of 65535 entries in directory "
                            "at offset 16")));
    }
}

/* An entry of @p type with @p count values at the offset @p offset. */
RawTiff::Entry atOffset(const Format &format, uint16_t tag, uint16_t type,
                        uint64_t count, uint64_t offset)
{
    const size_t slot = format.variant == Variant::bigtiff ? 8 : 4;
    return RawTiff::entryRaw(tag, type, count,
                             encode(format.order, slot, {offset}));
}

/* TODO(maintainer): cite the issue number once filed.  A value which
 * cannot be read is reported and left empty, with exit status 0; the
 * entries after it are still listed. */
TEST(TiffdumpDirectories, ValueOffsetPastTheEnd)
{
    Files files;
    for (const Format &format : allFormats())
    {
        SCOPED_TRACE(format.name);
        /* The second entry starts inside the file and ends past it. */
        const Bytes probe = oneDirectory(format.order, format.variant,
                                         {atOffset(format, 65001, 4, 3, 0),
                                          atOffset(format, 65002, 4, 3, 0),
                                          shorts(format.order, 256, {1})});
        const std::string path = files.write(
            "past",
            oneDirectory(format.order, format.variant,
                         {atOffset(format, 65001, 4, 3, 100000),
                          atOffset(format, 65002, 4, 3, probe.size() - 4),
                          shorts(format.order, 256, {1})}));
        ASSERT_FALSE(path.empty());
        const std::string lines = "65001 (0xfde9) LONG (4) 3<>\n"
                                  "65002 (0xfdea) LONG (4) 3<>\n" +
                                  widthLine(1);
        EXPECT_TRUE(
            dumps(runTiffdump({path}), 0,
                  oneDirectoryText(path, format.order, format.variant, lines),
                  errorText(path, "Read error accessing tag 65001 value") +
                      errorText(path, "Read error accessing tag 65002 value")));
    }
}

/* An offset which is negative as a file position cannot be sought to. */
TEST(TiffdumpDirectories, BigTiffValueOffsetWhichCannotBeSought)
{
    Files files;
    for (const Order order : {Order::little, Order::big})
    {
        const Format format = {order, Variant::bigtiff, ""};
        const std::string path = files.write(
            "seek", oneDirectory(order, Variant::bigtiff,
                                 {atOffset(format, 65001, 4, 3, kAllBits - 1),
                                  shorts(order, 256, {1})}));
        ASSERT_FALSE(path.empty());
        EXPECT_TRUE(dumps(
            runTiffdump({path}), 0,
            oneDirectoryText(path, order, Variant::bigtiff,
                             "65001 (0xfde9) LONG (4) 3<>\n" + widthLine(1)),
            errorText(path, "Seek error accessing tag 65001 value")));
    }
}

TEST(TiffdumpDirectories, BigTiffDirectoryOffsetWhichCannotBeSought)
{
    Files files;
    for (const Order order : {Order::little, Order::big})
    {
        RawTiff tiff(order, Variant::bigtiff);
        tiff.setFirstIfd(kAllBits - 1);
        const std::string path = files.write("seek", tiff.bytes());
        ASSERT_FALSE(path.empty());
        EXPECT_TRUE(
            dumps(runTiffdump({path}), 1,
                  path + ":\n" + headerText(order, Variant::bigtiff),
                  errorText(path, "Seek error accessing TIFF directory")));
    }
}

/* TODO(maintainer): cite the issue number once filed.  A BigTIFF directory
 * offset of 2^64 - 1 is the failure value of the seek, so the failed seek
 * passes for a good one and the bytes which follow the header are read as
 * the directory.  A 32-bit file offset of -1 does the same.  This relies on
 * a failed seek leaving the position unchanged, which is untested on Windows
 * (_lseeki64). */
TEST(TiffdumpDirectories, BigTiffDirectoryOffsetOfAllBits)
{
    Files files;
    for (const Order order : {Order::little, Order::big})
    {
        Bytes bytes =
            oneDirectory(order, Variant::bigtiff, {shorts(order, 256, {1})});
        std::fill(bytes.begin() + 8, bytes.begin() + 16, uint8_t{0xff});
        const std::string path = files.write("minus1", bytes);
        ASSERT_FALSE(path.empty());
        EXPECT_TRUE(dumps(runTiffdump({path}), 0,
                          path + ":\n" + headerText(order, Variant::bigtiff) +
                              directoryText(0, kAllBits) + widthLine(1)));
    }
}

/* TODO(maintainer): cite the issue number once filed.  A BigTIFF value
 * offset of 2^64 - 1 likewise passes the seek, and the bytes which follow
 * the directory are printed as the value.  Untested on Windows, as above. */
TEST(TiffdumpDirectories, BigTiffValueOffsetOfAllBits)
{
    Files files;
    for (const Order order : {Order::little, Order::big})
    {
        const Format format = {order, Variant::bigtiff, ""};
        const Bytes file = oneDirectory(
            order, Variant::bigtiff, {atOffset(format, 65001, 4, 3, kAllBits)});
        const Bytes after = encode(order, 4, {11, 22, 33});
        Bytes bytes(file.size() + after.size());
        std::copy(after.begin(), after.end(),
                  std::copy(file.begin(), file.end(), bytes.begin()));
        const std::string path = files.write("minus1", bytes);
        ASSERT_FALSE(path.empty());
        EXPECT_TRUE(
            dumps(runTiffdump({path}), 0,
                  oneDirectoryText(path, order, Variant::bigtiff,
                                   "65001 (0xfde9) LONG (4) 3<11 22 33>\n")));
    }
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

/* A file whose one entry has @p count values of @p type at the offset of 30
 * values of 4 bytes, 1 to 30, which precede the directory. */
Bytes withLargeCount(const Format &format, uint16_t type, uint64_t count,
                     uint64_t &directory)
{
    RawTiff tiff(format.order, format.variant);
    std::vector<uint64_t> values(30);
    for (size_t i = 0; i < values.size(); i++)
    {
        values[i] = i + 1;
    }
    const Bytes data = encode(format.order, 4, values);
    const uint64_t at = tiff.addData(data.data(), data.size());
    directory = tiff.addIfd({atOffset(format, 65001, type, count, at)});
    return tiff.bytes();
}

/* The entry of @p count LONG values reads the values at the offset, as many
 * as -m allows. */
void checkLargeCount(const Format &format, uint64_t count)
{
    Files files;
    uint64_t directory = 0;
    const std::string path =
        files.write("count", withLargeCount(format, 4, count, directory));
    ASSERT_FALSE(path.empty());
    const std::string head =
        path + ":\n" + headerText(format.order, format.variant) +
        directoryText(0, directory) + "65001 (0xfde9) LONG (4) " +
        std::to_string(count) + "<";
    EXPECT_TRUE(dumps(runTiffdump({path}), 0, head + fromOne(24) + " ...>\n"));
    /* With room for more values than the file holds, the read fails. */
    EXPECT_TRUE(dumps(runTiffdump({"-m", "100000", path}), 0, head + ">\n",
                      errorText(path, "Read error accessing tag 65001 value")));
}

/* A count whose size in bytes does not fit the entry. */
TEST(TiffdumpDirectories, CountsTooLargeToRead)
{
    for (const Format &format : allFormats())
    {
        SCOPED_TRACE(format.name);
        ASSERT_NO_FATAL_FAILURE(checkLargeCount(format, 0xffffffffULL));
    }
}

/*
 * A BigTIFF count whose size in bytes does not fit 64 bits: it wraps to 4,
 * to 0, or to nearly all bits.  The output is as for any other large count.
 *
 * Disabled because the multiplication which detects the overflow wraps an
 * unsigned integer, which CI's sanitizer job treats as a failure:
 * "tiffdump.c: runtime error: unsigned integer overflow: 4611686018427387905
 * * 4 cannot be represented in type 'uint64_t'".  To reproduce, with a build
 * using -fsanitize=unsigned-integer-overflow -fno-sanitize-recover=all:
 *   printf 'II+\0\10\0\0\0\20\0\0\0\0\0\0\0' > big.tif
 *   printf '\1\0\0\0\0\0\0\0\351\375\4\0' >> big.tif
 *   printf '\1\0\0\0\0\0\0\100' >> big.tif
 *   printf '\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0' >> big.tif
 *   tiffdump big.tif
 * TODO(maintainer): cite the issue number once filed.
 */
TEST(TiffdumpDirectories, DISABLED_CountsWhoseSizeOverflows)
{
    for (const Order order : {Order::little, Order::big})
    {
        const Format format = {order, Variant::bigtiff, ""};
        for (const uint64_t count : {uint64_t{0x4000000000000001ULL},
                                     uint64_t{0x4000000000000000ULL}, kAllBits})
        {
            SCOPED_TRACE(count);
            ASSERT_NO_FATAL_FAILURE(checkLargeCount(format, count));
        }
    }
}

} // namespace
