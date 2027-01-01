/*
 * In-process tests of the writers of tiffcrop (tools/tiffcrop/write.c):
 * tiffcrop_writeCroppedImage(), tiffcrop_writeImageSections(),
 * tiffcrop_writeSelections() and tiffcrop_update_output_file(), with a write
 * procedure which fails at each writer of strips and tiles, an allocation
 * which is refused, and the guards and exits which no command line reaches.
 *
 * The outputs are held in memory and read back against the samples which
 * were given to be written.
 */

#include "tiffcrop_internals.h"

#include <filesystem>
#include <memory>
#include <system_error>

#include "tool_allocation_refusal.h"
#include "tool_memory_input.h"
#include "tool_scratch_file.h"

using namespace tiffcropinternals;

namespace
{

constexpr uint32_t kWidth = 20;
constexpr uint32_t kLength = 12;

/* The form of an output, and what each writer says of a write which fails. */
struct Writer
{
    const char *name;
    bool tiled;
    uint16_t planar;
    /* The writes of the data: one for each strip or tile. */
    unsigned writes;
    /* The report of the writer itself, with the name of the output where the
     * module is a file name. */
    const char *module;
    const char *text;
    /* The report of tiffcrop_writeCroppedImage(). */
    const char *kind;
};

/* 12 rows in strips of 4 rows; tiles of 16 by 16, two to a plane. */
constexpr Writer kWriters[] = {
    {"Strips", false, PLANARCONFIG_CONTIG, 3, "out.tif",
     "Error, can't write strip 0", "contiguous strip"},
    {"Planes", false, PLANARCONFIG_SEPARATE, 9, "out.tif",
     "Error, can't write strip 0", "separate strip"},
    {"Tiles", true, PLANARCONFIG_CONTIG, 2, "writeBufferToContigTiles",
     "Cannot write tile at 0 0", "contiguous tile"},
    {"TiledPlanes", true, PLANARCONFIG_SEPARATE, 6,
     "writeBufferToseparateTiles", "Cannot write tile at 0 0 sample 0",
     "separate tile"},
};

void PrintTo(const Writer &writer, std::ostream *out) { *out << writer.name; }

std::string writerName(const ::testing::TestParamInfo<Writer> &info)
{
    return info.param.name;
}

Raster sample() { return pattern(kWidth, kLength, 3, 8); }

/*
 * An input whose tags the writers copy, an output in memory, the image to be
 * written and its description.
 */
class TiffcropWrite : public TiffcropState
{
  protected:
    void SetUp() override
    {
        TiffcropState::SetUp();
        toolsamples::Layout layout;
        layout.rowsPerStrip = 4;
        input_ = std::make_unique<toolinputs::MemoryInput>(
            "in.tif", toolsamples::tiffBytes(sample(), layout));
        ASSERT_NE(input_->get(), nullptr);
        out_ = memory_.open("w");
        ASSERT_NE(out_, nullptr);
        TIFFSetFileName(out_, "out.tif");
        tiffcrop_initDumpOptions(&dump_);
        image_ = imageData(kWidth, kLength, 3, 8);
        data_ = padded(packed(sample()));
    }

    void TearDown() override
    {
        memory_.resetFaults();
        if (out_ != nullptr)
        {
            TIFFClose(out_);
        }
        input_.reset();
        TiffcropState::TearDown();
    }

    /* The settings which main() makes of the command line, for an output of
     * the given form. */
    static void asked(bool tiled, uint16_t planar)
    {
        tiffcrop_outtiled = tiled ? 1 : 0;
        tiffcrop_config = planar;
        tiffcrop_compression = COMPRESSION_NONE;
        tiffcrop_tilewidth = 16;
        tiffcrop_tilelength = 16;
    }

    int writeCropped(uint32_t width = kWidth, uint32_t length = kLength)
    {
        return tiffcrop_writeCroppedImage(input_->get(), out_, &image_, &dump_,
                                          width, length, data_.data(), 3, 4);
    }

    /* One section, the whole image. */
    int writeSections()
    {
        tiffcrop_check_buffsize = static_cast<tmsize_t>(data_.size());
        return tiffcrop_writeImageSections(input_->get(), out_, &image_, &page_,
                                           sections_, &dump_, data_.data(),
                                           &section_);
    }

    void onePage()
    {
        struct buffinfo buffers[MAX_OUTBUFFS];
        tiffcrop_initPageSetup(&page_, sections_, buffers);
        page_.cols = 1;
        page_.rows = 1;
        page_.total_sections = 1;
        page_.hres = 72.0;
        page_.vres = 72.0;
        sections_[0].x2 = kWidth - 1;
        sections_[0].y2 = kLength - 1;
    }

    /* The image of the output, which is closed. */
    Raster written()
    {
        TIFFClose(out_);
        out_ = nullptr;
        TIFF *tif = memory_.open("r");
        if (tif == nullptr)
        {
            return Raster();
        }
        const Raster image = toolsamples::readImage(tif);
        TIFFClose(tif);
        return image;
    }

    tifftest::MemoryTiff memory_;
    std::unique_ptr<toolinputs::MemoryInput> input_;
    TIFF *out_ = nullptr;
    struct image_data image_;
    struct dump_opts dump_;
    Bytes data_;
    struct pagedef page_ = {};
    struct pageseg sections_[MAX_SECTIONS] = {};
    unsigned char *section_ = nullptr;
};

class TiffcropWriter : public TiffcropWrite,
                       public ::testing::WithParamInterface<Writer>
{
};

TEST_P(TiffcropWriter, WritesTheImage)
{
    asked(GetParam().tiled, GetParam().planar);
    ASSERT_EQ(writeCropped(), 0);
    EXPECT_EQ(errorCount(), 0U);
    EXPECT_EQ(written(), sample());
}

TEST_P(TiffcropWriter, ReportsAStripOrTileWhichCannotBeWritten)
{
    const Writer writer = GetParam();
    asked(writer.tiled, writer.planar);
    memory_.failWritesAfter(0);
    EXPECT_EQ(writeCropped(), -1);
    EXPECT_TRUE(reported(writer.module, writer.text));
    EXPECT_TRUE(reported("", std::string("Unable to write ") + writer.kind +
                                 " data for page 3"));
}

/* Every write of the data works; the first of the directory fails. */
TEST_P(TiffcropWriter, ReportsADirectoryWhichCannotBeWritten)
{
    asked(GetParam().tiled, GetParam().planar);
    memory_.failWritesAfter(GetParam().writes);
    EXPECT_EQ(writeCropped(), -1);
    EXPECT_TRUE(reported("", "Failed to write IFD for page number 3"));
}

INSTANTIATE_TEST_SUITE_P(Forms, TiffcropWriter, ::testing::ValuesIn(kWriters),
                         writerName);

/* A width whose row of three samples passes 2^32 bytes is refused before the
 * buffer is read. */
TEST_F(TiffcropWrite, PlaneStripRowsOfMoreThan32BitsAreRefused)
{
    asked(false, PLANARCONFIG_SEPARATE);
    EXPECT_EQ(writeCropped(1U << 31, 4), -1);
    EXPECT_TRUE(reported("writeBufferToSeparateStrips",
                         "Integer overflow detected while calculating row "
                         "size"));
    EXPECT_TRUE(reported("", "Unable to write separate strip data for page 3"));
}

TEST_F(TiffcropWrite, TileRowsOfMoreThan32BitsAreRefused)
{
    for (const uint16_t planar :
         {uint16_t{PLANARCONFIG_CONTIG}, uint16_t{PLANARCONFIG_SEPARATE}})
    {
        asked(true, planar);
        EXPECT_EQ(writeCropped(1U << 31, 4), -1);
        EXPECT_TRUE(reported("out.tif", "Error, integer overflow when "
                                        "computing source row size"));
        tifftest::GlobalDiagnostics::errors().clear();
    }
}

#ifdef TIFFTEST_CAN_REFUSE_ALLOCATION

/* The one buffer of a writer: strips of 4 rows of one plane take
 * 4 * (20 + 1) bytes, a tile 16 * 16 samples for each plane it holds, and
 * each three spare bytes. */
TEST_F(TiffcropWrite, ARefusedBufferFailsTheImage)
{
    const struct
    {
        bool tiled;
        uint16_t planar;
        tmsize_t size;
        const char *kind;
    } cases[] = {
        {false, PLANARCONFIG_SEPARATE, 4 * 21 + 3, "separate strip"},
        {true, PLANARCONFIG_CONTIG, 16 * 16 * 3 + 3, "contiguous tile"},
        {true, PLANARCONFIG_SEPARATE, 16 * 16 + 3, "separate tile"}};
    for (const auto &c : cases)
    {
        asked(c.tiled, c.planar);
        const int requests = toolalloc::requestsIn(
            c.size, [&] { EXPECT_EQ(writeCropped(), 0); });
        SKIP_UNLESS_REFUSABLE(requests, 1);
        tifftest::GlobalDiagnostics::errors().clear();
        toolalloc::refuse(c.size);
        const int status = writeCropped();
        toolalloc::allowAll();
        EXPECT_EQ(status, -1) << c.size;
        EXPECT_TRUE(reported("", std::string("Unable to write ") + c.kind +
                                     " data for page 3"));
    }
}

#endif /* TIFFTEST_CAN_REFUSE_ALLOCATION */

/* ------------------------- writeImageSections ------------------------- */

TEST_F(TiffcropWrite, SectionsAreWritten)
{
    asked(false, PLANARCONFIG_CONTIG);
    onePage();
    ASSERT_EQ(writeSections(), 0);
    _TIFFfree(section_);
    EXPECT_EQ(errorCount(), 0U);
    EXPECT_EQ(written(), sample());
}

/* main() gives the sections which computeOutputPixelOffsets() made, which
 * has refused these already. */
TEST_F(TiffcropWrite, SectionsOfNoUseAreRefused)
{
    asked(false, PLANARCONFIG_CONTIG);
    onePage();
    page_.cols = 0;
    EXPECT_EQ(writeSections(), -1);
    EXPECT_TRUE(
        reported("Invalid subdivisions", "Rows and columns must be non-zero"));
    page_.cols = 1;
    page_.rows = 0;
    EXPECT_EQ(writeSections(), -1);

    onePage();
    page_.cols = 7;
    page_.rows = 5;
    EXPECT_EQ(writeSections(), -1);
    EXPECT_TRUE(reported("writeImageSections",
                         "Rows and Columns exceed maximum sections"));

    onePage();
    page_.total_sections = MAX_SECTIONS + 1;
    EXPECT_EQ(writeSections(), -1);
    EXPECT_TRUE(reported("writeImageSections",
                         "33 Rows and Columns exceed maximum sections"));
}

TEST_F(TiffcropWrite, TheNumberOfSectionsIsTakenFromRowsAndColumns)
{
    asked(false, PLANARCONFIG_CONTIG);
    onePage();
    page_.total_sections = 0;
    ASSERT_EQ(writeSections(), 0);
    _TIFFfree(section_);
    EXPECT_EQ(page_.total_sections, 1U);
}

TEST_F(TiffcropWrite, SectionSizesWhichOverflowAreRefused)
{
    asked(false, PLANARCONFIG_CONTIG);

    onePage();
    image_.spp = 0;
    EXPECT_EQ(writeSections(), -1);
    EXPECT_TRUE(reported("writeImageSections",
                         "Integer overflow detected while calculating row "
                         "size"));

    /* A section whose size passes 64 bits. */
    onePage();
    image_ = imageData(kWidth, kLength, UINT16_MAX, UINT16_MAX);
    sections_[0].x2 = UINT32_MAX - 1;
    sections_[0].y2 = UINT32_MAX - 1;
    EXPECT_EQ(writeSections(), -1);
    EXPECT_TRUE(reported("writeImageSections",
                         "Integer overflow detected while calculating section "
                         "size"));

    /* 2^31 columns of three bytes. */
    onePage();
    image_ = imageData(kWidth, kLength, 3, 8);
    sections_[0].x2 = (1U << 31) - 1;
    EXPECT_EQ(writeSections(), -1);
    EXPECT_TRUE(
        reported("writeImageSections", "Section size exceeds UINT32_MAX"));
}

#ifdef GTEST_HAS_DEATH_TEST

using TiffcropWriteDeathTest = TiffcropWrite;

/* A section which cannot be allocated, extracted or written ends the
 * program. */
TEST_F(TiffcropWriteDeathTest, ASectionWhichCannotBeAllocatedExits)
{
    asked(false, PLANARCONFIG_CONTIG);
    onePage();
    tiffcrop_maxMalloc = 1;
    EXPECT_EXIT(
        {
            callingWithMessages();
            (void)writeSections();
            std::exit(2);
        },
        ::testing::ExitedWithCode(EXIT_FAILURE),
        "calling\nMemoryLimitError: allocation of 723 bytes is forbidden");
}

TEST_F(TiffcropWriteDeathTest, ASectionWhichCannotBeExtractedExits)
{
    asked(false, PLANARCONFIG_CONTIG);
    onePage();
    /* A row of the image of more than 2^32 bytes. */
    image_.width = 1U << 31;
    EXPECT_EXIT(
        {
            callingWithMessages();
            (void)writeSections();
            std::exit(2);
        },
        ::testing::ExitedWithCode(EXIT_FAILURE),
        "writeImageSections: Unable to extract image sections\\.\n");
}

TEST_F(TiffcropWriteDeathTest, ASectionWhichCannotBeWrittenExits)
{
    onePage();
    for (const Writer &writer : kWriters)
    {
        SCOPED_TRACE(writer.name);
        asked(writer.tiled, writer.planar);
        EXPECT_EXIT(
            {
                callingWithMessages();
                memory_.failWritesAfter(0);
                (void)writeSections();
                std::exit(2);
            },
            ::testing::ExitedWithCode(EXIT_FAILURE),
            "writeSingleSection: Unable to write image data\\.\n"
            "writeImageSections: Unable to write image section\\.\n");
    }
}

/* The three strips of the section are written; the first write of the
 * directory fails, which is reported next after the marker. */
TEST_F(TiffcropWriteDeathTest, ASectionWhoseDirectoryCannotBeWrittenExits)
{
    asked(false, PLANARCONFIG_CONTIG);
    onePage();
    EXPECT_EXIT(
        {
            callingWithMessages();
            memory_.failWritesAfter(3);
            (void)writeSections();
            std::exit(2);
        },
        ::testing::ExitedWithCode(EXIT_FAILURE),
        "calling\nTIFFWriteDirectoryTagData: IO error writing tag data");
}

/* A depth of 0, which loadImage() refuses, gives tiles of no size. */
TEST_F(TiffcropWriteDeathTest, TilesOfNoSizeExit)
{
    asked(true, PLANARCONFIG_CONTIG);
    image_.bps = 0;
    EXPECT_EXIT(
        {
            callingWithMessages();
            (void)writeCropped();
            std::exit(2);
        },
        ::testing::ExitedWithCode(EXIT_FAILURE),
        "writeBufferToContigTiles: Tile size, tile row size, tile width, or "
        "tile length is zero\\.\n");
}

#endif /* GTEST_HAS_DEATH_TEST */

/* -------------------------- writeSelections --------------------------- */

class TiffcropWriteSelections : public TiffcropWrite
{
  protected:
    void SetUp() override
    {
        TiffcropWrite::SetUp();
        tiffcrop_initCropMasks(&crop_);
        asked(false, PLANARCONFIG_CONTIG);
        crop_.selections = 2;
        crop_.combined_width = kWidth;
        crop_.combined_length = kLength;
        for (int i = 0; i < 2; i++)
        {
            crop_.regionlist[i].width = kWidth;
            crop_.regionlist[i].length = kLength;
            buffers_[i].buffer = data_.data();
        }
    }

    int select(const std::string &name, unsigned int totalPages = 2)
    {
        char mode[] = "w";
        std::string file = name;
        return tiffcrop_writeSelections(input_->get(), &out_, &crop_, &image_,
                                        &dump_, buffers_, mode, file.data(),
                                        &page_number_, totalPages);
    }

    struct crop_mask crop_;
    struct buffinfo buffers_[MAX_OUTBUFFS] = {};
    unsigned int page_number_ = 0;
};

/* The output is open already, so no file is opened by name. */
TEST_F(TiffcropWriteSelections, AFailedWriteIsReportedInEachModeOfOneFile)
{
    for (const uint16_t mode :
         {uint16_t{ONE_FILE_COMPOSITE}, uint16_t{ONE_FILE_SEPARATED}})
    {
        SCOPED_TRACE(mode);
        crop_.exp_mode = mode;
        memory_.failWritesAfter(0);
        EXPECT_EQ(select("unused.tif"), -1);
        EXPECT_TRUE(reported("writeRegions", "Unable to write new image"));
        memory_.resetFaults();
        tifftest::GlobalDiagnostics::errors().clear();
    }
}

/* The page number counts from the open output: the first image written is
 * page 1. */
TEST_F(TiffcropWriteSelections, AnOpenOutputTakesAFurtherPage)
{
    crop_.exp_mode = ONE_FILE_COMPOSITE;
    ASSERT_EQ(select("unused.tif"), 0);
    EXPECT_EQ(page_number_, 1U);
    EXPECT_EQ(written(), sample());
}

TEST_F(TiffcropWriteSelections, AnUnknownModeWritesNothing)
{
    crop_.exp_mode = FILE_PER_SELECTION + 1;
    const uint64_t before = memory_.writeCalls();
    EXPECT_EQ(select("unused.tif"), 1);
    EXPECT_EQ(memory_.writeCalls(), before);
    EXPECT_EQ(errorCount(), 0U);
}

/* 2 selections of 2^32 - 1 pages are more than INT_MAX. */
TEST_F(TiffcropWriteSelections, APageCountPastIntIsRefused)
{
    crop_.exp_mode = ONE_FILE_SEPARATED;
    EXPECT_EQ(select("unused.tif", UINT32_MAX), 1);
    EXPECT_TRUE(reported("writeSelections",
                         "Integer overflow detected while calculating page "
                         "count"));
}

/* --------------------------- the output file -------------------------- */

/* A path below a name which is no directory. */
std::string unopenable(const toolscratch::ScratchFile &missing)
{
    return missing.path() + "/out.tif";
}

TEST_F(TiffcropWriteSelections, AFileWhichCannotBeOpenedFailsEveryMode)
{
    const toolscratch::ScratchFile missing("tool_tiffcrop_write_");
    const std::string path = unopenable(missing);
    for (int mode = ONE_FILE_COMPOSITE; mode <= FILE_PER_SELECTION; mode++)
    {
        SCOPED_TRACE(mode);
        if (out_ != nullptr)
        {
            TIFFClose(out_);
            out_ = nullptr;
        }
        crop_.exp_mode = static_cast<uint16_t>(mode);
        EXPECT_EQ(select(path), 1);
        EXPECT_EQ(out_, nullptr);
        EXPECT_TRUE(
            reported("update_output_file", "Unable to open output file"));
        tifftest::GlobalDiagnostics::errors().clear();
    }
}

/* The numbers of the files count up from one call to the next, whatever they
 * started at. */
TEST_F(TiffcropWrite, NumberedOutputsFollowOneAnother)
{
    const toolscratch::ScratchFile scratch("tool_tiffcrop_write_", ".d");
    const std::string &dir = scratch.path();
    std::error_code error;
    std::filesystem::remove_all(dir, error);
    ASSERT_TRUE(std::filesystem::create_directory(dir, error));
    std::string base = dir + "/n.tif";
    char mode[] = "w";
    TIFF *out = nullptr;
    unsigned int page = 7;
    ASSERT_EQ(tiffcrop_update_output_file(&out, mode, 1, base.data(), &page),
              0);
    const std::string first = TIFFFileName(out);
    EXPECT_EQ(page, 0U);
    ASSERT_EQ(tiffcrop_update_output_file(&out, mode, 1, base.data(), &page),
              0);
    const std::string second = TIFFFileName(out);
    TIFFClose(out);

    const size_t dash = first.rfind('-');
    ASSERT_NE(dash, std::string::npos);
    const int number = std::stoi(first.substr(dash + 1));
    char expected[64];
    std::snprintf(expected, sizeof(expected), "/n-%03d.tif", number + 1);
    EXPECT_EQ(second, dir + expected);
    std::filesystem::remove_all(dir, error);
}

#ifdef GTEST_HAS_DEATH_TEST

/* The numbers end at 999999.  The child opens nothing: each name is below a
 * directory which does not exist, so the calls up to the last number fail to
 * open and the next is refused for its number.  It exits with 3 when the
 * message about the number is the one reported. */
TEST_F(TiffcropWriteDeathTest, NumbersEndAtAMillion)
{
    const toolscratch::ScratchFile missing("tool_tiffcrop_write_");
    std::string path = unopenable(missing);
    EXPECT_EXIT(
        {
            std::fputs("calling\n", stderr);
            TIFFSetErrorHandler(nullptr);
            char mode[] = "w";
            TIFF *out = nullptr;
            unsigned int page = 0;
            for (long i = 0; i < 1000000; i++)
            {
                if (tiffcrop_update_output_file(&out, mode, 1, path.data(),
                                                &page) != 1)
                {
                    std::exit(2);
                }
            }
            TIFFSetErrorHandler(printDiagnostic);
            std::exit(tiffcrop_update_output_file(&out, mode, 1, path.data(),
                                                  &page) == 1
                          ? 3
                          : 2);
        },
        ::testing::ExitedWithCode(3),
        "update_output_file: Maximum of 999999 pages per file exceeded");
}

#endif /* GTEST_HAS_DEATH_TEST */

} // namespace
