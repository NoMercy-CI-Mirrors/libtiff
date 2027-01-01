/*
 * In-process tests of tools/tiffcrop/dump.c, which writes the files of -D, on
 * a stream of the test's own: the text and the raw form of each function, and
 * a stream which is missing.
 */

#include "tiffcrop_internals.h"

using namespace tiffcropinternals;

namespace
{

class TiffcropDumpOutput : public TiffcropState
{
  protected:
    void SetUp() override
    {
        TiffcropState::SetUp();
        stream_ = tifftest::openScratchFile();
        ASSERT_NE(stream_, nullptr);
    }

    void TearDown() override
    {
        if (stream_ != nullptr)
        {
            std::fclose(stream_);
        }
        TiffcropState::TearDown();
    }

    /* What has been written to the stream since the last call. */
    std::string written()
    {
        const long end = std::ftell(stream_);
        EXPECT_GE(end, read_);
        std::string text(static_cast<size_t>(end - read_), '\0');
        std::fseek(stream_, read_, SEEK_SET);
        EXPECT_EQ(std::fread(text.data(), 1, text.size(), stream_),
                  text.size());
        std::fseek(stream_, end, SEEK_SET);
        read_ = end;
        return text;
    }

    /* The bytes of @p value in the order of the host. */
    template <typename T> static std::string bytesOf(T value)
    {
        return std::string(reinterpret_cast<const char *>(&value),
                           sizeof(value));
    }

    std::FILE *stream_ = nullptr;

  private:
    long read_ = 0;
};

TEST_F(TiffcropDumpOutput, TextIsTheBitsOfEachValue)
{
    unsigned char data[] = {0xA5, 0x01};
    EXPECT_EQ(tiffcrop_dump_data(stream_, DUMP_TEXT, "tag", data, 2), 0);
    EXPECT_EQ(written(), " tag   10100101 00000001\n");
    EXPECT_EQ(tiffcrop_dump_byte(stream_, DUMP_TEXT, "tag", 0x80), 0);
    EXPECT_EQ(written(), " tag   10000000\n");
    /* A space parts the bytes of the wider values. */
    EXPECT_EQ(tiffcrop_dump_short(stream_, DUMP_TEXT, "tag", 0x8001), 0);
    EXPECT_EQ(written(), " tag   10000000 00000001\n");
    EXPECT_EQ(tiffcrop_dump_long(stream_, DUMP_TEXT, "tag", 0x80000001U), 0);
    EXPECT_EQ(written(), " tag   10000000 00000000 00000000 00000001\n");
    EXPECT_EQ(tiffcrop_dump_wide(stream_, DUMP_TEXT, "tag",
                                 UINT64_C(0x8000000000000001)),
              0);
    EXPECT_EQ(written(), " tag   10000000 00000000 00000000 00000000 00000000 "
                         "00000000 00000000 00000001\n");
    EXPECT_EQ(errorCount(), 0U);
}

TEST_F(TiffcropDumpOutput, RawIsTheBytes)
{
    unsigned char data[] = {0xA5, 0x01, 0x7F};
    EXPECT_EQ(tiffcrop_dump_data(stream_, DUMP_RAW, "tag", data, 3), 0);
    EXPECT_EQ(written(), std::string("\xA5\x01\x7F", 3));
    EXPECT_EQ(tiffcrop_dump_byte(stream_, DUMP_RAW, "tag", 0x42), 0);
    EXPECT_EQ(written(), "B");
    EXPECT_EQ(errorCount(), 0U);
}

/* The values of 2, 4 and 8 bytes are written, and reported as not written:
 * the count of items which fwrite() returns, 1, is compared with the number
 * of bytes.
 * See issue #1324. */
TEST_F(TiffcropDumpOutput, RawWordsAreReportedAsUnwritten)
{
    EXPECT_EQ(tiffcrop_dump_short(stream_, DUMP_RAW, "tag", 0x0102), 1);
    EXPECT_EQ(written(), bytesOf(uint16_t{0x0102}));
    EXPECT_EQ(tiffcrop_dump_long(stream_, DUMP_RAW, "tag", 0x01020304U), 1);
    EXPECT_EQ(written(), bytesOf(uint32_t{0x01020304U}));
    EXPECT_EQ(tiffcrop_dump_wide(stream_, DUMP_RAW, "tag",
                                 UINT64_C(0x0102030405060708)),
              1);
    EXPECT_EQ(written(), bytesOf(UINT64_C(0x0102030405060708)));
    EXPECT_EQ(errorCount(), 3U);
    EXPECT_TRUE(reported("", "Unable to write binary data to dump file"));
}

TEST_F(TiffcropDumpOutput, AMissingStreamIsRefused)
{
    unsigned char data[] = {0};
    EXPECT_EQ(tiffcrop_dump_data(nullptr, DUMP_TEXT, "tag", data, 1), 1);
    EXPECT_EQ(tiffcrop_dump_byte(nullptr, DUMP_TEXT, "tag", 0), 1);
    EXPECT_EQ(tiffcrop_dump_short(nullptr, DUMP_TEXT, "tag", 0), 1);
    EXPECT_EQ(tiffcrop_dump_long(nullptr, DUMP_TEXT, "tag", 0), 1);
    EXPECT_EQ(tiffcrop_dump_wide(nullptr, DUMP_TEXT, "tag", 0), 1);
    EXPECT_EQ(tiffcrop_dump_buffer(nullptr, DUMP_TEXT, 1, 1, 0, data), 1);
    EXPECT_EQ(errorCount(), 6U);
    EXPECT_TRUE(reported("", "Invalid FILE pointer for dump file"));
}

/* A line of text, formatted as by printf(), after the prefix and a space; the
 * other forms have none. */
TEST_F(TiffcropDumpOutput, InformationIsWrittenInTextOnly)
{
    tiffcrop_dump_info(stream_, DUMP_TEXT, "from", "%d rows, %s", 3, "good");
    EXPECT_EQ(written(), "from 3 rows, good\n");
    tiffcrop_dump_info(stream_, DUMP_RAW, "from", "%d rows", 3);
    tiffcrop_dump_info(stream_, DUMP_NONE, "from", "%d rows", 3);
    EXPECT_EQ(written(), "");
}

/* Two rows of 12 bytes: a heading for each, numbered from the row given, and
 * lines of ten bytes.  The offset of the heading is that of the first row for
 * every row.
 * See issue #1324. */
TEST_F(TiffcropDumpOutput, ABufferIsWrittenRowByRow)
{
    unsigned char data[24] = {};
    data[10] = 0xFF;
    data[12] = 0x01;
    EXPECT_EQ(tiffcrop_dump_buffer(stream_, DUMP_TEXT, 2, 12, 4, data), 0);
    /* A line of dump_data() with no tag: three spaces and then a space
     * before each byte. */
    std::string zeros = "   ";
    for (int i = 0; i < 10; i++)
    {
        zeros += " 00000000";
    }
    std::string second = "    00000001";
    for (int i = 0; i < 9; i++)
    {
        second += " 00000000";
    }
    EXPECT_EQ(written(), " Row    5, 12 bytes at offset 48\n" + zeros +
                             "\n    11111111 00000000\n"
                             " Row    6, 12 bytes at offset 48\n" +
                             second + "\n    00000000 00000000\n");

    EXPECT_EQ(tiffcrop_dump_buffer(stream_, DUMP_RAW, 2, 12, 0, data), 0);
    EXPECT_EQ(written(),
              std::string(reinterpret_cast<const char *>(data), sizeof(data)));
}

} // namespace
