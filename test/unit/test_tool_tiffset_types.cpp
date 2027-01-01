/*
 * Black-box tests of tiffset -s: one test for each data type and form of
 * count, reading the values back with the library, and the tags and values
 * which are refused.  See tool_tiffset.h.
 */

#include <algorithm>
#include <cfloat>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include "tool_tiffset.h"

namespace
{

using namespace tiffsettool;

std::string invalid(const std::string &value, const std::string &field)
{
    return "Invalid value " + value + " for " + field + " tag\n";
}

std::string privateName(TIFFDataType type)
{
    return "Tag " + std::to_string(anonymousTag(type));
}

/* Set the two values of the private tag of @p type to @p low and @p high,
 * and expect them to read back as @p T. */
template <typename T>
void expectSet(const std::string &path, TIFFDataType type,
               const std::string &low, const std::string &high, T lowValue,
               T highValue)
{
    SCOPED_TRACE(type);
    const std::string tag = std::to_string(anonymousTag(type));
    EXPECT_TRUE(ran(runOn({"-s", tag, "2", low, high}, path), 0));
    EXPECT_EQ((values32<T>(path, anonymousTag(type))),
              (std::vector<T>{lowValue, highValue}));
}

/* Expect @p text to be refused as a value of the private tag of @p type,
 * and the file to be left alone. */
void expectRefused(const std::string &path, TIFFDataType type,
                   const std::string &text)
{
    SCOPED_TRACE(type);
    const std::string before = readFile(path);
    EXPECT_TRUE(
        ran(runOn({"-s", std::to_string(anonymousTag(type)), "1", text}, path),
            1, invalid(text, privateName(type))))
        << text;
    EXPECT_EQ(readFile(path), before);
}

/* @p value as tiffset reads it back exactly. */
std::string exact(double value)
{
    char text[64];
    snprintf(text, sizeof(text), "%.17g", value);
    return text;
}

} // namespace

/* ----------------------- every type, by private tags --------------------- */

/* The smallest and largest value of each integer type are stored, and the
 * next ones are refused. */
TEST(TiffsetTypes, UnsignedIntegerLimits)
{
    Files files;
    const std::string path = files.name("a.tif");
    ASSERT_NO_FATAL_FAILURE(writeAnonymous(path));
    for (const TIFFDataType type : {TIFF_BYTE, TIFF_UNDEFINED})
    {
        expectSet<uint8_t>(path, type, "0", "255", 0, 255);
        expectRefused(path, type, "256");
        expectRefused(path, type, "-1");
    }
    expectSet<uint16_t>(path, TIFF_SHORT, "0", "65535", 0, 65535);
    expectRefused(path, TIFF_SHORT, "65536");
    expectRefused(path, TIFF_SHORT, "-1");
    expectSet<uint32_t>(path, TIFF_LONG, "0", "4294967295", 0, UINT32_MAX);
    expectRefused(path, TIFF_LONG, "4294967296");
    expectRefused(path, TIFF_LONG, "-1");
    for (const TIFFDataType type : {TIFF_LONG8, TIFF_IFD8})
    {
        expectSet<uint64_t>(path, type, "0", "18446744073709551615", 0,
                            UINT64_MAX);
        expectRefused(path, type, "18446744073709551616");
        expectRefused(path, type, "-1");
    }
}

/* libtiff keeps the values of an unknown IFD tag as 64-bit offsets, which
 * is the range accepted. */
TEST(TiffsetTypes, IfdValuesAre64Bits)
{
    Files files;
    const std::string path = files.name("a.tif");
    ASSERT_NO_FATAL_FAILURE(writeAnonymous(path));
    expectSet<uint64_t>(path, TIFF_IFD, "0", "18446744073709551615", 0,
                        UINT64_MAX);
    expectRefused(path, TIFF_IFD, "18446744073709551616");
}

TEST(TiffsetTypes, SignedIntegerLimits)
{
    Files files;
    const std::string path = files.name("a.tif");
    ASSERT_NO_FATAL_FAILURE(writeAnonymous(path));
    expectSet<int8_t>(path, TIFF_SBYTE, "-128", "127", -128, 127);
    expectRefused(path, TIFF_SBYTE, "128");
    expectRefused(path, TIFF_SBYTE, "-129");
    expectSet<int16_t>(path, TIFF_SSHORT, "-32768", "32767", INT16_MIN,
                       INT16_MAX);
    expectRefused(path, TIFF_SSHORT, "32768");
    expectRefused(path, TIFF_SSHORT, "-32769");
    expectSet<int32_t>(path, TIFF_SLONG, "-2147483648", "2147483647", INT32_MIN,
                       INT32_MAX);
    expectRefused(path, TIFF_SLONG, "2147483648");
    expectRefused(path, TIFF_SLONG, "-2147483649");
    expectSet<int64_t>(path, TIFF_SLONG8, "-9223372036854775808",
                       "9223372036854775807", INT64_MIN, INT64_MAX);
    expectRefused(path, TIFF_SLONG8, "9223372036854775808");
    expectRefused(path, TIFF_SLONG8, "-9223372036854775809");
}

TEST(TiffsetTypes, FloatingAndRationalValues)
{
    Files files;
    const std::string path = files.name("a.tif");
    ASSERT_NO_FATAL_FAILURE(writeAnonymous(path));
    const std::string max = exact(FLT_MAX);
    expectSet<float>(path, TIFF_FLOAT, "-" + max, max, -FLT_MAX, FLT_MAX);
    expectRefused(path, TIFF_FLOAT, "1e39");
    expectRefused(path, TIFF_FLOAT, "nan");
    expectRefused(path, TIFF_FLOAT, "inf");
    /* Too small for a float: stored as zero. */
    expectSet<float>(path, TIFF_FLOAT, "1e-60", "0x1p4", 0.0F, 16.0F);
    expectSet<double>(path, TIFF_DOUBLE, "-" + exact(DBL_MAX), exact(DBL_MAX),
                      -DBL_MAX, DBL_MAX);
    expectRefused(path, TIFF_DOUBLE, "1e309");
    expectRefused(path, TIFF_DOUBLE, "-inf");
    expectSet<float>(path, TIFF_RATIONAL, "0", "72.5", 0.0F, 72.5F);
    expectSet<float>(path, TIFF_SRATIONAL, "-1.5", "1.5", -1.5F, 1.5F);
    expectRefused(path, TIFF_RATIONAL, "72dpi");
}

/* A negative value of an unsigned rational tag which libtiff does not know
 * is reported, but stored as 0/0 with exit status 0.
 * See issue #1329. */
TEST(TiffsetTypes, NegativeUnsignedRationalIsWritten)
{
    Files files;
    const std::string path = files.name("a.tif");
    ASSERT_NO_FATAL_FAILURE(writeAnonymous(path));
    const uint32_t tag = anonymousTag(TIFF_RATIONAL);
    EXPECT_TRUE(ran(runOn({"-s", std::to_string(tag), "1", "-1"}, path), 0,
                    "DoubleToRational:  Negative Value for Unsigned Rational "
                    "given..\n"));
    uint64_t count = 0;
    EXPECT_EQ(storedBytes(path, tag, count, 8), std::string(8, '\0'));
    EXPECT_EQ(count, 1U);
}

/* Signs and surrounding white space are accepted; other forms are not. */
TEST(TiffsetTypes, NumberForms)
{
    Files files;
    const std::string path = files.name("a.tif");
    ASSERT_NO_FATAL_FAILURE(writeAnonymous(path));
    expectSet<uint16_t>(path, TIFF_SHORT, " 5", "+6 ", 5, 6);
    for (const char *text : {"0x10", "", "5x", "1.5", " "})
    {
        expectRefused(path, TIFF_SHORT, text);
    }
}

/* ASCII takes no count. */
TEST(TiffsetTypes, PrivateAsciiTag)
{
    Files files;
    const std::string path = files.name("a.tif");
    ASSERT_NO_FATAL_FAILURE(writeAnonymous(path));
    const uint32_t tag = anonymousTag(TIFF_ASCII);
    EXPECT_TRUE(ran(runOn({"-s", std::to_string(tag), "hello"}, path), 0));
    /* The count includes the terminating NUL. */
    EXPECT_EQ(values32<char>(path, tag),
              (std::vector<char>{'h', 'e', 'l', 'l', 'o', '\0'}));
}

/* A private tag can be named as libtiff names it, and unset. */
TEST(TiffsetTypes, PrivateTagByNameAndUnset)
{
    Files files;
    const std::string path = files.name("a.tif");
    ASSERT_NO_FATAL_FAILURE(writeAnonymous(path));
    const uint32_t tag = anonymousTag(TIFF_BYTE);
    EXPECT_TRUE(ran(runOn({"-s", privateName(TIFF_BYTE), "1", "9"}, path), 0));
    EXPECT_EQ(values32<uint8_t>(path, tag), std::vector<uint8_t>{9});
    EXPECT_TRUE(ran(runOn({"-u", std::to_string(tag)}, path), 0));
    EXPECT_EQ(values32<uint8_t>(path, tag), std::vector<uint8_t>{});
    EXPECT_NE(values32<uint16_t>(path, anonymousTag(TIFF_SHORT)),
              std::vector<uint16_t>{});
}

/* The count of a private tag. */
TEST(TiffsetTypes, CountOfAPrivateTag)
{
    Files files;
    const std::string path = files.name("a.tif");
    ASSERT_NO_FATAL_FAILURE(writeAnonymous(path));
    const uint32_t tag = anonymousTag(TIFF_SHORT);
    const std::string number = std::to_string(tag);
    const std::string name = privateName(TIFF_SHORT);
    /* A count of more, or fewer, than two. */
    EXPECT_TRUE(ran(runOn({"-s", number, "3", "7", "8", "9"}, path), 0));
    EXPECT_EQ(values32<uint16_t>(path, tag), (std::vector<uint16_t>{7, 8, 9}));
    EXPECT_TRUE(ran(runOn({"-s", number, "1", "7"}, path), 0));
    EXPECT_EQ(values32<uint16_t>(path, tag), std::vector<uint16_t>{7});

    const std::string before = readFile(path);
    for (const char *count : {"-1", "1x", "2147483648"})
    {
        EXPECT_TRUE(ran(runOn({"-s", number, count, "1"}, path), 1,
                        std::string("Invalid count ") + count + " for " + name +
                            " tag\n"))
            << count;
    }
    EXPECT_TRUE(ran(runOn({"-s", number, "0"}, path), 1,
                    "Invalid size for " + number + " tag\n"));
    EXPECT_TRUE(ran(runOn({"-s", number, "3", "1", "2"}, path), 1,
                    "Number of tag values is not enough. Expected 3 values "
                    "for " +
                        name + " tag, got 2\n"));
    /* One value more than the count is taken for an option. */
    EXPECT_TRUE(ran(runOn({"-s", number, "1", "1", "2"}, path), 1,
                    unrecognised("2") + usageText()));
    EXPECT_EQ(readFile(path), before);
}

/* ------------------------------ library tags ----------------------------- */

TEST(TiffsetFields, SingleValues)
{
    Files files;
    const std::string path = files.name("a.tif");
    ASSERT_NO_FATAL_FAILURE(writeImage(path));
    /* SHORT, LONG, BYTE, DOUBLE, RATIONAL, SRATIONAL, FLOAT, LONG8 and
     * IFD8. */
    EXPECT_TRUE(ran(runOn({"-s",
                           "Orientation",
                           "3",
                           "-s",
                           "ImageDepth",
                           "70000",
                           "-s",
                           "FaxProfile",
                           "1",
                           "-s",
                           "ModeNumber",
                           "2",
                           "-s",
                           "StoNits",
                           "1.25",
                           "-s",
                           "XResolution",
                           "72.5",
                           "-s",
                           "BaselineExposure",
                           "-1.5",
                           "-s",
                           "FieldOfViewCotangent",
                           "1.5",
                           "-s",
                           "EXIFIFDOffset",
                           "8",
                           "-s",
                           "GlobalParametersIFD",
                           "4294967295"},
                          path),
                    0));
    EXPECT_EQ(value<uint16_t>(path, TIFFTAG_ORIENTATION), 3);
    EXPECT_EQ(value<uint32_t>(path, TIFFTAG_IMAGEDEPTH), 70000U);
    EXPECT_EQ(value<uint8_t>(path, TIFFTAG_FAXPROFILE), 1);
    EXPECT_EQ(value<uint8_t>(path, TIFFTAG_MODENUMBER), 2);
    EXPECT_EQ(value<double>(path, TIFFTAG_STONITS), 1.25);
    EXPECT_EQ(value<float>(path, TIFFTAG_XRESOLUTION), 72.5F);
    EXPECT_EQ(value<float>(path, TIFFTAG_BASELINEEXPOSURE), -1.5F);
    EXPECT_EQ(value<float>(path, TIFFTAG_PIXAR_FOVCOT), 1.5F);
    EXPECT_EQ(value<uint64_t>(path, TIFFTAG_EXIFIFD), 8U);
    EXPECT_EQ(value<uint64_t>(path, TIFFTAG_GLOBALPARAMETERSIFD), UINT32_MAX);
}

TEST(TiffsetFields, PairsOfValues)
{
    Files files;
    const std::string path = files.name("a.tif");
    ASSERT_NO_FATAL_FAILURE(writeImage(path));
    EXPECT_TRUE(ran(runOn({"-s", "PageNumber", "3", "7", "-s", "HalftoneHints",
                           "1", "200", "-s", "YCbCrSubsampling", "2", "1", "-s",
                           "DotRange", "4", "250"},
                          path),
                    0));
    const TiffPtr tif = openRead(path);
    ASSERT_NE(tif, nullptr);
    for (const auto &[tag, first, second] :
         {std::tuple<uint32_t, int, int>{TIFFTAG_PAGENUMBER, 3, 7},
          {TIFFTAG_HALFTONEHINTS, 1, 200},
          {TIFFTAG_YCBCRSUBSAMPLING, 2, 1},
          {TIFFTAG_DOTRANGE, 4, 250}})
    {
        uint16_t a = 0;
        uint16_t b = 0;
        EXPECT_EQ(TIFFGetField(tif.get(), tag, &a, &b), 1) << tag;
        EXPECT_EQ(a, first) << tag;
        EXPECT_EQ(b, second) << tag;
    }
}

/* Fields of a fixed number of values above two take them with no count. */
TEST(TiffsetFields, FixedArrays)
{
    Files files;
    const std::string path = files.name("a.tif");
    ASSERT_NO_FATAL_FAILURE(writeImage(path));
    const std::vector<std::string> head = {"-s",   "WhitePoint",
                                           "0.25", "0.5",
                                           "-s",   "ReferenceBlackWhite",
                                           "1",    "2",
                                           "3",    "4",
                                           "5",    "6",
                                           "-s",   "DNGVersion",
                                           "1",    "4",
                                           "0",    "0",
                                           "-s",   "ActiveArea",
                                           "0",    "0",
                                           "1",    "70000",
                                           "-s",   "RawDataUniqueID"};
    /* Then its 16 values, "-s MatrixWorldToScreen" and 16 more. */
    std::vector<std::string> args(head.size() + 16 + 2 + 16);
    std::copy(head.begin(), head.end(), args.begin());
    const size_t matrixAt = head.size() + 16;
    args[matrixAt] = "-s";
    args[matrixAt + 1] = "MatrixWorldToScreen";
    for (size_t i = 0; i < 16; i++)
    {
        args[head.size() + i] = std::to_string(i);
        args[matrixAt + 2 + i] = std::to_string(i) + ".5";
    }
    EXPECT_TRUE(ran(runOn(args, path), 0));
    EXPECT_EQ(fixedValues<float>(path, TIFFTAG_WHITEPOINT, 2),
              (std::vector<float>{0.25F, 0.5F}));
    EXPECT_EQ(fixedValues<float>(path, TIFFTAG_REFERENCEBLACKWHITE, 6),
              (std::vector<float>{1, 2, 3, 4, 5, 6}));
    EXPECT_EQ(fixedValues<uint8_t>(path, TIFFTAG_DNGVERSION, 4),
              (std::vector<uint8_t>{1, 4, 0, 0}));
    EXPECT_EQ(fixedValues<uint32_t>(path, TIFFTAG_ACTIVEAREA, 4),
              (std::vector<uint32_t>{0, 0, 1, 70000}));
    std::vector<uint8_t> id(16);
    std::vector<float> matrix(16);
    for (size_t i = 0; i < 16; i++)
    {
        id[i] = static_cast<uint8_t>(i);
        matrix[i] = static_cast<float>(i) + 0.5F;
    }
    EXPECT_EQ(fixedValues<uint8_t>(path, TIFFTAG_RAWDATAUNIQUEID, 16), id);
    EXPECT_EQ(fixedValues<float>(path, TIFFTAG_PIXAR_MATRIX_WORLDTOSCREEN, 16),
              matrix);
}

/* Fields with a 16-bit count: BYTE, SHORT, LONG, RATIONAL, SRATIONAL,
 * UNDEFINED and IFD8. */
TEST(TiffsetFields, ArraysWithA16BitCount)
{
    Files files;
    const std::string path = files.name("a.tif");
    ASSERT_NO_FATAL_FAILURE(writeImage(path));
    EXPECT_TRUE(ran(runOn({"-s",
                           "CFAPlaneColor",
                           "3",
                           "0",
                           "1",
                           "2",
                           "-s",
                           "LinearizationTable",
                           "2",
                           "0",
                           "65535",
                           "-s",
                           "ExtraSamples",
                           "1",
                           "0",
                           "-s",
                           "MaskedAreas",
                           "4",
                           "0",
                           "0",
                           "1",
                           "70000",
                           "-s",
                           "BlackLevel",
                           "2",
                           "0.5",
                           "16",
                           "-s",
                           "ColorMatrix1",
                           "3",
                           "-1.5",
                           "0",
                           "1.5",
                           "-s",
                           "OriginalRawFileData",
                           "2",
                           "0",
                           "255",
                           "-s",
                           "SubIFD",
                           "1",
                           "0"},
                          path),
                    0));
    EXPECT_EQ(values16<uint8_t>(path, TIFFTAG_CFAPLANECOLOR),
              (std::vector<uint8_t>{0, 1, 2}));
    EXPECT_EQ(values16<uint16_t>(path, TIFFTAG_LINEARIZATIONTABLE),
              (std::vector<uint16_t>{0, 65535}));
    EXPECT_EQ(values16<uint16_t>(path, TIFFTAG_EXTRASAMPLES),
              (std::vector<uint16_t>{0}));
    EXPECT_EQ(values16<uint32_t>(path, TIFFTAG_MASKEDAREAS),
              (std::vector<uint32_t>{0, 0, 1, 70000}));
    EXPECT_EQ(values16<float>(path, TIFFTAG_BLACKLEVEL),
              (std::vector<float>{0.5F, 16.0F}));
    EXPECT_EQ(values16<float>(path, TIFFTAG_COLORMATRIX1),
              (std::vector<float>{-1.5F, 0.0F, 1.5F}));
    EXPECT_EQ(values16<uint8_t>(path, TIFFTAG_ORIGINALRAWFILEDATA),
              (std::vector<uint8_t>{0, 255}));
    EXPECT_EQ(values16<uint64_t>(path, TIFFTAG_SUBIFD),
              (std::vector<uint64_t>{0}));
}

TEST(TiffsetFields, CountAbove16BitsFails)
{
    Files files;
    const std::string path = files.name("a.tif");
    ASSERT_NO_FATAL_FAILURE(writeImage(path));
    const std::string before = readFile(path);
    EXPECT_TRUE(ran(runOn({"-s", "BlackLevel", "32768", "1"}, path), 1,
                    "Invalid count 32768 for BlackLevel tag\n"));
    EXPECT_EQ(readFile(path), before);
}

TEST(TiffsetFields, AsciiTags)
{
    Files files;
    const std::string path = files.name("a.tif");
    ASSERT_NO_FATAL_FAILURE(writeImage(path));
    EXPECT_TRUE(
        ran(runOn({"-s", "Make", "a maker", "-s", "316", "", "-s", "InkNames",
                   "cyan", "-s", "DateTime", "0123456789012345678901234"},
                  path),
            0));
    EXPECT_EQ(ascii(path, TIFFTAG_MAKE), "a maker");
    EXPECT_EQ(ascii(path, TIFFTAG_HOSTCOMPUTER), "");
    /* A DateTime of more than its 19 characters is kept whole. */
    EXPECT_EQ(ascii(path, TIFFTAG_DATETIME), "0123456789012345678901234");
    EXPECT_EQ(ascii(path, TIFFTAG_INKNAMES), "cyan");
    EXPECT_EQ(value<uint16_t>(path, TIFFTAG_NUMBEROFINKS), 1);
}

/* An ASCII tag with a count takes at most 65535 bytes, the NUL included. */
TEST(TiffsetFields, CountedAsciiLengthLimit)
{
#ifdef _WIN32
    GTEST_SKIP() << "the argument exceeds the Windows command line limit";
#else
    Files files;
    const std::string path = files.name("a.tif");
    ASSERT_NO_FATAL_FAILURE(writeAnonymous(path));
    const uint32_t tag = anonymousTag(TIFF_ASCII);
    const std::string longest(65534, 'c');
    EXPECT_TRUE(ran(runOn({"-s", std::to_string(tag), longest}, path), 0));
    EXPECT_EQ(values32<char>(path, tag).size(), 65535U);
    const std::string before = readFile(path);
    const std::string tooLong(65535, 'd');
    EXPECT_TRUE(
        ran(runOn({"-s", std::to_string(tag), tooLong}, path), 1,
            "Failed to set " + privateName(TIFF_ASCII) + "=" + tooLong + "\n"));
    EXPECT_EQ(readFile(path), before);
#endif
}

/* ------------------------------- refusals -------------------------------- */

TEST(TiffsetRefused, TagWithNoCallingForm)
{
    Files files;
    const std::string path = files.name("a.tif");
    ASSERT_NO_FATAL_FAILURE(writeImage(path));
    const std::string before = readFile(path);
    for (const char *name : {"StripOffsets", "StripByteCounts", "FreeOffsets",
                             "FreeByteCounts", "PerSample"})
    {
        EXPECT_TRUE(ran(runOn({"-s", name, "1", "8"}, path), 1,
                        std::string("tiffset cannot set ") + name + "\n"))
            << name;
    }
    EXPECT_EQ(readFile(path), before);
}

/* Tags whose set/get type is TIFF_SETGET_UNDEFINED and which take one
 * value are refused by libtiff. */
TEST(TiffsetRefused, TagWhichLibtiffDoesNotStore)
{
    Files files;
    const std::string path = files.name("a.tif");
    ASSERT_NO_FATAL_FAILURE(writeImage(path));
    const std::string before = readFile(path);
    const auto report =
        [&path](const std::string &name, const std::string &reason)
    {
        return "_TIFFVSetField: " + path + ": " + reason + ".\nFailed to set " +
               name + "\n";
    };
    for (const std::string name :
         {"OldSubfileType", "GrayResponseUnit", "ColorResponseUnit"})
    {
        EXPECT_TRUE(ran(runOn({"-s", name, "1"}, path), 1,
                        report(name, "Ignored tag \"" + name +
                                         "\" (not supported by libtiff)")))
            << name;
    }
    for (const std::string name : {"TileOffsets", "TileByteCounts"})
    {
        EXPECT_TRUE(ran(runOn({"-s", name, "8"}, path), 1,
                        report(name, "Invalid tag \"" + name +
                                         "\" (not supported by codec)")))
            << name;
    }
    EXPECT_EQ(readFile(path), before);
}

/* A value which libtiff refuses. */
TEST(TiffsetRefused, ValueWhichLibtiffRefuses)
{
    Files files;
    const std::string path = files.name("a.tif");
    ASSERT_NO_FATAL_FAILURE(writeImage(path));
    const std::string before = readFile(path);
    /* An offset which needs 64 bits, in a classic file. */
    EXPECT_TRUE(
        endsWith(runOn({"-s", "GlobalParametersIFD", "4294967296"}, path), 1,
                 "Failed to set GlobalParametersIFD\n"));
    EXPECT_TRUE(endsWith(runOn({"-s", "XResolution", "-1"}, path), 1,
                         "Failed to set XResolution\n"));
    EXPECT_TRUE(endsWith(runOn({"-s", "ExtraSamples", "1", "7"}, path), 1,
                         "Failed to set ExtraSamples\n"));
    EXPECT_TRUE(endsWith(
        runOn({"-s", "InkNames", "cyan", "-s", "NumberOfInks", "2"}, path), 1,
        "Failed to set NumberOfInks\n"));
    EXPECT_EQ(readFile(path), before);
}

/* A value of a single-value field which does not parse is reported twice. */
TEST(TiffsetRefused, BadValueOfAOneValueForAllSamplesField)
{
    Files files;
    const std::string path = files.name("a.tif");
    ASSERT_NO_FATAL_FAILURE(writeImage(path));
    const std::string before = readFile(path);
    EXPECT_TRUE(
        ran(runOn({"-s", "SampleFormat", "2", "1", "x"}, path), 1,
            invalid("x", "SampleFormat") + "Failed to set SampleFormat\n"));
    EXPECT_TRUE(ran(runOn({"-s", "SampleFormat", "0"}, path), 1,
                    "SampleFormat takes one value, the same for every "
                    "sample\nFailed to set SampleFormat\n"));
    EXPECT_EQ(readFile(path), before);
}

/* A tag number is decimal, and is found only if libtiff knows it. */
TEST(TiffsetRefused, UnknownTag)
{
    Files files;
    const std::string path = files.name("a.tif");
    ASSERT_NO_FATAL_FAILURE(writeImage(path));
    const std::string before = readFile(path);
    for (const char *name : {"0", "0x10e", "65000", "4294967296"})
    {
        const std::string message =
            std::string("Field name \"") + name + "\" is not recognised.\n";
        EXPECT_TRUE(ran(runOn({"-s", name, "x"}, path), 1, message)) << name;
        EXPECT_TRUE(ran(runOn({"-u", name}, path), 1, message)) << name;
    }
    EXPECT_EQ(readFile(path), before);
}
