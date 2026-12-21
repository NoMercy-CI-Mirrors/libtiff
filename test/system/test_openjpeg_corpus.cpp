/*
 * Reads the codestreams of OpenJPEG's test data through libtiff's JPEG 2000
 * codec, each wrapped as one TIFF strip, and checks the outcomes recorded by
 * test/system/generate-corpus-reference.py --openjpeg. Only the public libtiff
 * API is used.
 */

#include "tiffio.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

namespace
{

/* The single-allocation limit for every read: libtiff refuses a larger
 * decoded strip before OpenJPEG decodes it. */
constexpr tmsize_t allocationLimit = 64 * 1024 * 1024;

constexpr std::array<uint32_t, 256> crcTable = []
{
    std::array<uint32_t, 256> table{};
    for (uint32_t i = 0; i < 256; ++i)
    {
        uint32_t value = i;
        for (int bit = 0; bit < 8; ++bit)
        {
            value = (value & 1U) != 0 ? 0xEDB88320U ^ (value >> 1) : value >> 1;
        }
        table[i] = value;
    }
    return table;
}();

/* CRC-32 as zlib.crc32() computes it. */
uint32_t crc32(const uint8_t *data, size_t size)
{
    uint32_t crc = 0xFFFFFFFFU;
    for (size_t i = 0; i < size; ++i)
    {
        crc = crcTable[(crc ^ data[i]) & 0xFFU] ^ (crc >> 8);
    }
    return crc ^ 0xFFFFFFFFU;
}

struct Record
{
    std::string path;
    uint64_t bytes = 0;
    uint32_t crc = 0;
    uint16_t compression = 0;
    uint32_t width = 0;
    uint32_t height = 0;
    uint16_t samples = 0;
    uint16_t bits = 0;
    uint16_t format = 0;
    uint16_t photometric = 0;
    uint16_t extra = 0;
    uint16_t ycbcrH = 0;
    uint16_t ycbcrV = 0;
    std::string outcome;
    std::vector<std::string> fields;
};

std::vector<std::string> splitTabs(const std::string &line)
{
    std::vector<std::string> fields;
    std::string::size_type start = 0;
    for (;;)
    {
        const auto end = line.find('\t', start);
        fields.push_back(line.substr(start, end - start));
        if (end == std::string::npos)
        {
            return fields;
        }
        start = end + 1;
    }
}

template <typename T> bool parse(const std::string &text, T &value)
{
    std::istringstream stream(text);
    uint64_t parsed = 0;
    if (!(stream >> parsed) || !stream.eof() ||
        parsed > static_cast<uint64_t>(static_cast<T>(~T{0})))
    {
        return false;
    }
    value = static_cast<T>(parsed);
    return true;
}

bool parseRecord(const std::vector<std::string> &fields, Record &record)
{
    if (fields.size() < 15 || fields[0] != "codestream")
    {
        return false;
    }
    record.path = fields[1];
    record.outcome = fields[14];
    record.fields.assign(fields.begin() + 15, fields.end());
    return parse(fields[2], record.bytes) && parse(fields[3], record.crc) &&
           parse(fields[4], record.compression) &&
           parse(fields[5], record.width) && parse(fields[6], record.height) &&
           parse(fields[7], record.samples) && parse(fields[8], record.bits) &&
           parse(fields[9], record.format) &&
           parse(fields[10], record.photometric) &&
           parse(fields[11], record.extra) &&
           parse(fields[12], record.ycbcrH) && parse(fields[13], record.ycbcrV);
}

/* A TIFF file in memory with a fixed capacity. */
struct MemoryFile
{
    std::vector<uint8_t> data;
    toff_t size = 0;
    toff_t position = 0;
};

tmsize_t memoryRead(thandle_t handle, void *buffer, tmsize_t count)
{
    auto *file = static_cast<MemoryFile *>(handle);
    if (count < 0 || file->position >= file->size)
    {
        return 0;
    }
    const toff_t copied =
        std::min(static_cast<toff_t>(count), file->size - file->position);
    std::memcpy(buffer, file->data.data() + file->position,
                static_cast<size_t>(copied));
    file->position += copied;
    return static_cast<tmsize_t>(copied);
}

tmsize_t memoryWrite(thandle_t handle, void *buffer, tmsize_t count)
{
    auto *file = static_cast<MemoryFile *>(handle);
    if (count < 0 || file->position > file->data.size() ||
        static_cast<toff_t>(count) > file->data.size() - file->position)
    {
        return 0;
    }
    std::memcpy(file->data.data() + file->position, buffer,
                static_cast<size_t>(count));
    file->position += static_cast<toff_t>(count);
    file->size = std::max(file->size, file->position);
    return count;
}

toff_t memorySeek(thandle_t handle, toff_t offset, int whence)
{
    auto *file = static_cast<MemoryFile *>(handle);
    int64_t base = 0;
    if (whence == SEEK_CUR)
    {
        base = static_cast<int64_t>(file->position);
    }
    else if (whence == SEEK_END)
    {
        base = static_cast<int64_t>(file->size);
    }
    /* A backwards seek passes a negative offset as a large unsigned one. */
    const int64_t target = base + static_cast<int64_t>(offset);
    if (target < 0 || static_cast<uint64_t>(target) > file->data.size())
    {
        return static_cast<toff_t>(-1);
    }
    file->position = static_cast<toff_t>(target);
    return file->position;
}

int memoryClose(thandle_t) { return 0; }

toff_t memorySize(thandle_t handle)
{
    return static_cast<MemoryFile *>(handle)->size;
}

int memoryMap(thandle_t, void **, toff_t *) { return 0; }

void memoryUnmap(thandle_t, void *, toff_t) {}

/* Record libtiff's messages instead of printing them. */
int recordMessage(TIFF *, void *userData, const char *module, const char *fmt,
                  va_list ap)
{
    std::array<char, 1024> text{};
    (void)std::vsnprintf(text.data(), text.size(), fmt, ap);
    static_cast<std::vector<std::string> *>(userData)->push_back(
        std::string(module ? module : "") + ": " + text.data());
    return 1;
}

struct Messages
{
    std::vector<std::string> errors;
    std::vector<std::string> warnings;

    std::string text() const
    {
        std::string all;
        for (const auto &error : errors)
        {
            all += "\n  " + error;
        }
        return all;
    }

    bool contain(const std::string &message) const
    {
        return std::any_of(
            errors.begin(), errors.end(), [&message](const std::string &error)
            { return error.find(message) != std::string::npos; });
    }
};

using Options =
    std::unique_ptr<TIFFOpenOptions, decltype(&TIFFOpenOptionsFree)>;
using Tiff = std::unique_ptr<TIFF, decltype(&TIFFClose)>;

Options openOptions(Messages &messages)
{
    Options options(TIFFOpenOptionsAlloc(), TIFFOpenOptionsFree);
    if (options)
    {
        TIFFOpenOptionsSetMaxSingleMemAlloc(options.get(), allocationLimit);
        TIFFOpenOptionsSetErrorHandlerExtR(options.get(), recordMessage,
                                           &messages.errors);
        TIFFOpenOptionsSetWarningHandlerExtR(options.get(), recordMessage,
                                             &messages.warnings);
    }
    return options;
}

Tiff openMemory(MemoryFile &file, const char *mode, Messages &messages)
{
    const Options options = openOptions(messages);
    if (!options)
    {
        return {nullptr, TIFFClose};
    }
    file.position = 0;
    return {TIFFClientOpenExt("wrapped", mode, &file, memoryRead, memoryWrite,
                              memorySeek, memoryClose, memorySize, memoryMap,
                              memoryUnmap, options.get()),
            TIFFClose};
}

/* Write a codestream as the only strip of a TIFF file in memory. */
bool wrap(const Record &record, std::vector<uint8_t> &codestream,
          MemoryFile &file, Messages &messages)
{
    Tiff tif = openMemory(file, "w", messages);
    if (!tif)
    {
        return false;
    }
    TIFF *t = tif.get();
    bool ok = TIFFSetField(t, TIFFTAG_IMAGEWIDTH, record.width) &&
              TIFFSetField(t, TIFFTAG_IMAGELENGTH, record.height) &&
              TIFFSetField(t, TIFFTAG_BITSPERSAMPLE, record.bits) &&
              TIFFSetField(t, TIFFTAG_SAMPLESPERPIXEL, record.samples) &&
              TIFFSetField(t, TIFFTAG_SAMPLEFORMAT, record.format) &&
              TIFFSetField(t, TIFFTAG_PHOTOMETRIC, record.photometric) &&
              TIFFSetField(t, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG) &&
              TIFFSetField(t, TIFFTAG_ROWSPERSTRIP, record.height) &&
              TIFFSetField(t, TIFFTAG_COMPRESSION, record.compression);
    if (ok && record.extra > 0)
    {
        std::vector<uint16_t> types(record.extra, EXTRASAMPLE_UNSPECIFIED);
        if (record.photometric == PHOTOMETRIC_RGB)
        {
            types[0] = EXTRASAMPLE_UNASSALPHA;
        }
        ok = TIFFSetField(t, TIFFTAG_EXTRASAMPLES, record.extra, types.data());
    }
    if (ok && record.photometric == PHOTOMETRIC_YCBCR)
    {
        ok = TIFFSetField(t, TIFFTAG_YCBCRSUBSAMPLING, record.ycbcrH,
                          record.ycbcrV);
    }
    const auto size = static_cast<tmsize_t>(codestream.size());
    ok = ok && TIFFWriteRawStrip(t, 0, codestream.data(), size) == size &&
         TIFFWriteDirectory(t);
    return ok;
}

void checkRecord(const Record &record, const std::filesystem::path &root,
                 std::vector<std::string> &skipped)
{
    std::error_code ec;
    const auto path = root / record.path;
    const auto size = std::filesystem::file_size(path, ec);
    ASSERT_FALSE(ec) << ec.message();
    ASSERT_EQ(size, record.bytes);
    std::vector<uint8_t> codestream(static_cast<size_t>(size));
    std::ifstream input(path, std::ios::binary);
    ASSERT_TRUE(input.read(reinterpret_cast<char *>(codestream.data()),
                           static_cast<std::streamsize>(codestream.size())));
    ASSERT_EQ(crc32(codestream.data(), codestream.size()), record.crc);

    if (record.outcome == "skip")
    {
        ASSERT_EQ(record.fields.size(), 1U);
        skipped.push_back(record.path + ": " + record.fields[0]);
        return;
    }

    /* The directory takes well under a kilobyte. */
    MemoryFile file{std::vector<uint8_t>(codestream.size() + 65536)};
    Messages written;
    ASSERT_TRUE(wrap(record, codestream, file, written))
        << "Could not wrap the codestream" << written.text();
    Messages messages;
    const Tiff tif = openMemory(file, "r", messages);
    ASSERT_NE(tif, nullptr) << messages.text();

    if (record.outcome == "fails" || record.outcome == "refused")
    {
        /* Never allocate the declared strip: it may be enormous. */
        std::array<uint8_t, 16> buffer{};
        EXPECT_EQ(TIFFReadEncodedStrip(tif.get(), 0, buffer.data(),
                                       static_cast<tmsize_t>(buffer.size())),
                  -1)
            << "The read succeeded";
        if (record.outcome == "refused")
        {
            ASSERT_EQ(record.fields.size(), 1U);
            EXPECT_TRUE(messages.contain(record.fields[0]))
                << "Missing \"" << record.fields[0] << "\"" << messages.text();
        }
        return;
    }

    const tmsize_t capacity = TIFFStripSize(tif.get());
    ASSERT_GT(capacity, 0);
    ASSERT_LE(capacity, allocationLimit);
    std::vector<uint8_t> strip(static_cast<size_t>(capacity));
    ASSERT_EQ(TIFFReadEncodedStrip(tif.get(), 0, strip.data(), capacity),
              capacity)
        << messages.text();

    if (record.outcome == "exact")
    {
        uint32_t expected = 0;
        ASSERT_EQ(record.fields.size(), 1U);
        ASSERT_TRUE(parse(record.fields[0], expected));
        if (std::endian::native == std::endian::big && record.bits == 16)
        {
            /* The reference hashes little-endian samples. */
            for (size_t i = 0; i + 1 < strip.size(); i += 2)
            {
                std::swap(strip[i], strip[i + 1]);
            }
        }
        EXPECT_EQ(crc32(strip.data(), strip.size()), expected);
    }
    else if (record.outcome == "probes")
    {
        size_t count = 0;
        ASSERT_FALSE(record.fields.empty());
        ASSERT_TRUE(parse(record.fields[0], count));
        ASSERT_EQ(record.fields.size(), 1 + 3 * count);
        for (size_t i = 0; i < count; ++i)
        {
            size_t offset = 0;
            int value = 0;
            int tolerance = 0;
            ASSERT_TRUE(parse(record.fields[1 + 3 * i], offset));
            ASSERT_TRUE(parse(record.fields[2 + 3 * i], value));
            ASSERT_TRUE(parse(record.fields[3 + 3 * i], tolerance));
            ASSERT_LT(offset, strip.size());
            EXPECT_NEAR(strip[offset], value, tolerance)
                << "Decoded byte at " << offset;
        }
    }
    else if (record.outcome != "decodes")
    {
        ADD_FAILURE() << "Unknown outcome " << record.outcome;
    }
}

TEST(ExtendedTiffCorpus, OpenJpegReference)
{
    const char *root = std::getenv("TIFF_CORPUS_OPENJPEG_DIR");
    const char *reference = std::getenv("TIFF_CORPUS_OPENJPEG_REFERENCE");
    if (!root || !*root || !reference || !*reference)
    {
        GTEST_SKIP() << "Set TIFF_CORPUS_OPENJPEG_DIR and "
                        "TIFF_CORPUS_OPENJPEG_REFERENCE";
    }
    ASSERT_TRUE(TIFFIsCODECConfigured(COMPRESSION_JP2000))
        << "The JPEG 2000 codec is needed for the OpenJPEG corpus";

    std::ifstream manifest(reference);
    ASSERT_TRUE(manifest) << "Could not read " << reference;
    std::string line;
    std::vector<std::string> skipped;
    unsigned records = 0;
    for (unsigned lineNumber = 1; std::getline(manifest, line); ++lineNumber)
    {
        if (line.rfind("# openjpeg ", 0) == 0)
        {
            std::cout << "Reference: " << line.substr(2) << '\n';
        }
        if (line.empty() || line.front() == '#')
        {
            continue;
        }
        SCOPED_TRACE(::testing::Message() << "Reference line " << lineNumber);
        Record record;
        if (!parseRecord(splitTabs(line), record))
        {
            ADD_FAILURE() << "Malformed reference record";
            continue;
        }
        SCOPED_TRACE(record.path);
        ++records;
        checkRecord(record, root, skipped);
    }
    EXPECT_GT(records, 0U) << "Empty reference";
    std::cout << records << " codestreams, " << skipped.size() << " skipped\n";
    for (const auto &reason : skipped)
    {
        std::cout << "  skipped " << reason << '\n';
    }
}

} // namespace
