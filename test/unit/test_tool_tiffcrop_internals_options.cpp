/*
 * In-process tests of tools/tiffcrop/options.c and init.c: what
 * tiffcrop_process_command_opts() makes of each option argument, the
 * allocation limit of tiffcrop_limitMalloc() and the start-up values of the
 * structures.
 *
 * The expected values are those which the manual page gives each option.  The
 * options which are refused are tested through the command line.
 */

#include "tiffcrop_internals.h"

#include <cstring>

/* optind of the getopt() which the tool uses: that of the C library, or else
 * that of port/. */
#ifdef HAVE_UNISTD_H
#include <unistd.h>
#else
extern "C" int optind;
#endif

/* A getopt() keeps its place within the word it is scanning, as a pointer
 * into the argument vector of the scan before.  Setting optind alone leaves
 * that pointer, which here is into freed memory.  The BSD implementations,
 * and that of port/ which MSVC builds use, start afresh when optreset is set;
 * glibc, musl and mingw-w64 do when optind is 0. */
#if defined(__APPLE__) || defined(__FreeBSD__) || defined(__NetBSD__) ||       \
    defined(__OpenBSD__) || defined(__DragonFly__) || defined(__CYGWIN__)
#define TIFFCROP_TEST_HAS_OPTRESET 1
#elif defined(_MSC_VER)
#define TIFFCROP_TEST_HAS_OPTRESET 1
extern "C" int optreset;
#endif

using namespace tiffcropinternals;

namespace
{

/* What main() gives the parser, and what it keeps of the command line. */
class TiffcropOptions : public TiffcropState
{
  protected:
    void SetUp() override
    {
        TiffcropState::SetUp();
        tiffcrop_initImageData(&image_);
        tiffcrop_initCropMasks(&crop_);
        struct pageseg sections[MAX_SECTIONS];
        struct buffinfo buffers[MAX_OUTBUFFS];
        tiffcrop_initPageSetup(&page_, sections, buffers);
        tiffcrop_initDumpOptions(&dump_);
    }

    /* Parse @p options, which are all of them options. */
    void parse(const std::vector<std::string> &options)
    {
        std::vector<std::string> words(options.size() + 1);
        std::copy(options.begin(), options.end(), words.begin() + 1);
        words[0] = "tiffcrop";
        std::vector<char *> argv(words.size() + 1);
        for (size_t i = 0; i < words.size(); i++)
        {
            argv[i] = words[i].data();
        }
        /* Each scan ends with every argument taken, and the next starts
         * afresh at the first. */
#ifdef TIFFCROP_TEST_HAS_OPTRESET
        optreset = 1;
        optind = 1;
#else
        optind = 0;
#endif
        tiffcrop_process_command_opts(
            static_cast<int>(words.size()), argv.data(), mode_, mode_, &dirnum_,
            &config_, &fillorder_, &tilewidth_, &tilelength_, &rowsperstrip_,
            &crop_, &page_, &dump_, images_.data(), &count_);
        EXPECT_EQ(optind, static_cast<int>(words.size()));
    }

    struct image_data image_ = {};
    struct crop_mask crop_ = {};
    struct pagedef page_ = {};
    struct dump_opts dump_ = {};
    char mode_[10] = {};
    uint32_t dirnum_ = 0;
    uint16_t config_ = UINT16_MAX;
    uint16_t fillorder_ = 0;
    uint32_t tilewidth_ = 0;
    uint32_t tilelength_ = 0;
    uint32_t rowsperstrip_ = 0;
    std::vector<unsigned int> images_ =
        std::vector<unsigned int>(MAX_IMAGES + 1);
    unsigned int count_ = 0;
};

TEST_F(TiffcropOptions, NothingAskedLeavesTheStartUpValues)
{
    parse({});
    EXPECT_STREQ(mode_, "w");
    EXPECT_EQ(crop_.crop_mode, CROP_NONE);
    EXPECT_EQ(crop_.exp_mode, ONE_FILE_COMPOSITE);
    EXPECT_EQ(crop_.img_mode, COMPOSITE_IMAGES);
    EXPECT_EQ(crop_.edge_ref, EDGE_TOP);
    EXPECT_EQ(crop_.photometric, INVERT_DATA_AND_TAG);
    EXPECT_EQ(page_.mode, static_cast<uint32_t>(PAGE_MODE_NONE));
    EXPECT_EQ(config_, UINT16_MAX);
    EXPECT_EQ(count_, 0U);
    EXPECT_EQ(dump_.format, DUMP_NONE);
    EXPECT_EQ(dump_.level, 1);
    EXPECT_EQ(tiffcrop_defcompression, UINT16_MAX);
}

/* The open mode of the output gathers -a, -B, -L, -M and -C. */
TEST_F(TiffcropOptions, TheOutputAndItsOrganisation)
{
    parse({"-a",       "-B", "-L",      "-M", "-C", "-i", "-p",
           "separate", "-f", "lsb2msb", "-w", "64", "-l", "32",
           "-r",       "7",  "-d",      "3",  "-k", "2"});
    EXPECT_STREQ(mode_, "ablmc");
    EXPECT_EQ(tiffcrop_ignore, 1);
    EXPECT_EQ(config_, PLANARCONFIG_SEPARATE);
    EXPECT_EQ(fillorder_, FILLORDER_LSB2MSB);
    EXPECT_EQ(tiffcrop_outtiled, 1);
    EXPECT_EQ(tilewidth_, 64U);
    EXPECT_EQ(tilelength_, 32U);
    EXPECT_EQ(rowsperstrip_, 7U);
    EXPECT_EQ(dirnum_, 2U);
    EXPECT_EQ(tiffcrop_maxMalloc, 2 * 1024 * 1024);

    parse({"-s", "-p", "contig", "-f", "msb2lsb"});
    EXPECT_EQ(tiffcrop_outtiled, 0);
    EXPECT_EQ(config_, PLANARCONFIG_CONTIG);
    EXPECT_EQ(fillorder_, FILLORDER_MSB2LSB);
    parse({"-t"});
    EXPECT_EQ(tiffcrop_outtiled, 1);
}

TEST_F(TiffcropOptions, TheCompressionAndItsParameters)
{
    const struct
    {
        const char *text;
        uint16_t compression;
    } cases[] = {
        {"none", COMPRESSION_NONE},         {"packbits", COMPRESSION_PACKBITS},
        {"g4", COMPRESSION_CCITTFAX4},      {"lzw", COMPRESSION_LZW},
        {"zip", COMPRESSION_ADOBE_DEFLATE}, {"jpeg", COMPRESSION_JPEG},
        {"g3", COMPRESSION_CCITTFAX3},
    };
    for (const auto &c : cases)
    {
        parse({"-c", c.text});
        EXPECT_EQ(tiffcrop_defcompression, c.compression) << c.text;
    }
    EXPECT_EQ(tiffcrop_defg3opts, UINT32_MAX);

    parse({"-c", "lzw:2"});
    EXPECT_EQ(tiffcrop_defpredictor, 2);
    parse({"-c", "zip:3"});
    EXPECT_EQ(tiffcrop_defpredictor, 3);
    parse({"-c", "jpeg:42:raw"});
    EXPECT_EQ(tiffcrop_quality, 42);
    EXPECT_EQ(tiffcrop_jpegcolormode, JPEGCOLORMODE_RAW);
    parse({"-c", "jpeg:rgb"});
    EXPECT_EQ(tiffcrop_jpegcolormode, JPEGCOLORMODE_RGB);
    parse({"-c", "g3:2d:fill"});
    EXPECT_EQ(tiffcrop_defg3opts,
              static_cast<uint32_t>(GROUP3OPT_2DENCODING | GROUP3OPT_FILLBITS));
    /* A later "1d" takes the two-dimensional bit away again. */
    parse({"-c", "g3:1d"});
    EXPECT_EQ(tiffcrop_defg3opts, static_cast<uint32_t>(GROUP3OPT_FILLBITS));
}

TEST_F(TiffcropOptions, TheExportModes)
{
    const struct
    {
        const char *name;
        uint16_t exp, img;
    } cases[] = {
        {"divided", ONE_FILE_SEPARATED, SEPARATED_IMAGES},
        {"image", FILE_PER_IMAGE_COMPOSITE, COMPOSITE_IMAGES},
        {"multiple", FILE_PER_IMAGE_SEPARATED, SEPARATED_IMAGES},
        {"separate", FILE_PER_SELECTION, SEPARATED_IMAGES},
        {"Combined", ONE_FILE_COMPOSITE, COMPOSITE_IMAGES},
    };
    for (const auto &c : cases)
    {
        parse({"-e", c.name});
        EXPECT_EQ(crop_.exp_mode, c.exp) << c.name;
        EXPECT_EQ(crop_.img_mode, c.img) << c.name;
    }
}

TEST_F(TiffcropOptions, TheSelectionByMarginsWidthAndLength)
{
    parse({"-U", "cm", "-E", "right", "-X", "1.5", "-Y", "2.25", "-m",
           "1,2,3,4"});
    EXPECT_EQ(crop_.res_unit, RESUNIT_CENTIMETER);
    EXPECT_EQ(page_.res_unit, RESUNIT_CENTIMETER);
    EXPECT_EQ(crop_.edge_ref, EDGE_RIGHT);
    EXPECT_EQ(crop_.crop_mode, CROP_MARGINS | CROP_WIDTH | CROP_LENGTH);
    EXPECT_EQ(crop_.width, 1.5);
    EXPECT_EQ(crop_.length, 2.25);
    /* Top, left, bottom, right. */
    EXPECT_EQ(crop_.margins[0], 1.0);
    EXPECT_EQ(crop_.margins[1], 2.0);
    EXPECT_EQ(crop_.margins[2], 3.0);
    EXPECT_EQ(crop_.margins[3], 4.0);
    parse({"-U", "in", "-E", "bottom"});
    EXPECT_EQ(crop_.res_unit, RESUNIT_INCH);
    EXPECT_EQ(crop_.edge_ref, EDGE_BOTTOM);
    parse({"-U", "px", "-E", "left"});
    EXPECT_EQ(crop_.res_unit, RESUNIT_NONE);
    EXPECT_EQ(crop_.edge_ref, EDGE_LEFT);
    parse({"-E", "top"});
    EXPECT_EQ(crop_.edge_ref, EDGE_TOP);
}

TEST_F(TiffcropOptions, TheZones)
{
    parse({"-Z", "1:3,2:3"});
    EXPECT_EQ(crop_.crop_mode, CROP_ZONES);
    ASSERT_EQ(crop_.zones, 2);
    EXPECT_EQ(crop_.zonelist[0].position, 1);
    EXPECT_EQ(crop_.zonelist[0].total, 3);
    EXPECT_EQ(crop_.zonelist[1].position, 2);
    EXPECT_EQ(crop_.zonelist[1].total, 3);
}

/* The corners are x1,y1,x2,y2. */
TEST_F(TiffcropOptions, TheRegions)
{
    parse({"-z", "1,2,3,4:5,6,7,8"});
    EXPECT_EQ(crop_.crop_mode, CROP_REGIONS);
    ASSERT_EQ(crop_.regions, 2);
    EXPECT_EQ(crop_.corners[0].X1, 1.0);
    EXPECT_EQ(crop_.corners[0].Y1, 2.0);
    EXPECT_EQ(crop_.corners[0].X2, 3.0);
    EXPECT_EQ(crop_.corners[0].Y2, 4.0);
    EXPECT_EQ(crop_.corners[1].X1, 5.0);
    EXPECT_EQ(crop_.corners[1].Y2, 8.0);
}

TEST_F(TiffcropOptions, TheTransforms)
{
    const struct
    {
        const char *flip;
        uint16_t mirror;
    } flips[] = {
        {"horiz", MIRROR_HORIZ}, {"vert", MIRROR_VERT}, {"both", MIRROR_BOTH}};
    for (const auto &c : flips)
    {
        parse({"-F", c.flip});
        EXPECT_EQ(crop_.mirror, c.mirror) << c.flip;
    }
    EXPECT_EQ(crop_.crop_mode, CROP_MIRROR);
    for (const uint16_t angle : {uint16_t{90}, uint16_t{180}, uint16_t{270}})
    {
        parse({"-R", std::to_string(angle)});
        EXPECT_EQ(crop_.rotation, angle);
    }
    EXPECT_EQ(crop_.crop_mode, CROP_MIRROR | CROP_ROTATE);
    const struct
    {
        const char *name;
        uint16_t value;
    } inversions[] = {{"black", PHOTOMETRIC_MINISBLACK},
                      {"white", PHOTOMETRIC_MINISWHITE},
                      {"data", INVERT_DATA_ONLY},
                      {"both", INVERT_DATA_AND_TAG}};
    for (const auto &c : inversions)
    {
        parse({"-I", c.name});
        EXPECT_EQ(crop_.photometric, c.value) << c.name;
    }
    EXPECT_EQ(crop_.crop_mode, CROP_MIRROR | CROP_ROTATE | CROP_INVERT);
}

TEST_F(TiffcropOptions, ThePages)
{
    parse({"-P", "letter", "-O", "landscape", "-H", "300", "-V", "150", "-J",
           "0.5", "-K", "0.25"});
    EXPECT_STREQ(page_.name, "letter");
    EXPECT_EQ(page_.width, 8.5);
    EXPECT_EQ(page_.length, 11.0);
    EXPECT_EQ(page_.orient, static_cast<unsigned>(ORIENTATION_LANDSCAPE));
    EXPECT_EQ(page_.hres, 300.0);
    EXPECT_EQ(page_.vres, 150.0);
    EXPECT_EQ(page_.hmargin, 0.5);
    EXPECT_EQ(page_.vmargin, 0.25);
    EXPECT_EQ(page_.mode,
              static_cast<uint32_t>(PAGE_MODE_PAPERSIZE | PAGE_MODE_RESOLUTION |
                                    PAGE_MODE_MARGINS));
    /* A name in any case, and a size of width by length. */
    parse({"-P", "A4", "-O", "portrait"});
    EXPECT_STREQ(page_.name, "a4");
    EXPECT_EQ(page_.width, 8.268);
    EXPECT_EQ(page_.orient, static_cast<unsigned>(ORIENTATION_PORTRAIT));
    parse({"-P", "4.5x6", "-O", "auto"});
    EXPECT_STREQ(page_.name, "Custom");
    EXPECT_EQ(page_.width, 4.5);
    EXPECT_EQ(page_.length, 6.0);
    EXPECT_EQ(page_.orient, static_cast<unsigned>(ORIENTATION_AUTO));
}

/* Columns by rows; one number is both. */
TEST_F(TiffcropOptions, TheSections)
{
    parse({"-S", "3:2"});
    EXPECT_EQ(page_.cols, 3U);
    EXPECT_EQ(page_.rows, 2U);
    EXPECT_EQ(page_.total_sections, 6U);
    EXPECT_EQ(page_.mode, static_cast<uint32_t>(PAGE_MODE_ROWSCOLS));
    parse({"-S", "4"});
    EXPECT_EQ(page_.cols, 4U);
    EXPECT_EQ(page_.rows, 4U);
    EXPECT_EQ(page_.total_sections, 16U);
}

TEST_F(TiffcropOptions, TheImageList)
{
    parse({"-N", "2,4-6,last"});
    ASSERT_EQ(count_, 5U);
    EXPECT_EQ((std::vector<unsigned int>(images_.begin(), images_.begin() + 5)),
              (std::vector<unsigned int>{2, 4, 5, 6, MAX_IMAGES}));
    parse({"-N", "odd"});
    ASSERT_EQ(count_, MAX_IMAGES / 2U);
    EXPECT_EQ(images_[0], 1U);
    EXPECT_EQ(images_[1], 3U);
    parse({"-N", "even"});
    ASSERT_EQ(count_, MAX_IMAGES / 2U);
    EXPECT_EQ(images_[0], 2U);
    EXPECT_EQ(images_[1], 4U);
}

/* The names are kept as given; the files are opened by main(). */
TEST_F(TiffcropOptions, TheDumpSettings)
{
    parse({"-D", "format:raw,level:3,debug:2,input:in,output:out"});
    EXPECT_EQ(dump_.format, DUMP_RAW);
    EXPECT_STREQ(dump_.mode, "wb");
    EXPECT_EQ(dump_.level, 3);
    EXPECT_EQ(dump_.debug, 2);
    EXPECT_STREQ(dump_.infilename, "in");
    EXPECT_STREQ(dump_.outfilename, "out");
    EXPECT_EQ(dump_.infile, nullptr);
    parse({"-D", "FORMAT=TXT"});
    EXPECT_EQ(dump_.format, DUMP_TEXT);
    EXPECT_STREQ(dump_.mode, "w");
}

/* --------------------------- the allocations -------------------------- */

using TiffcropLimit = TiffcropState;

/* A size below 0, which no caller of the tool makes, is refused as one above
 * the limit is; a limit of 0 is none. */
TEST_F(TiffcropLimit, RefusesWhatIsAboveTheLimit)
{
    tiffcrop_maxMalloc = 64;
    void *within = tiffcrop_limitMalloc(64);
    EXPECT_NE(within, nullptr);
    _TIFFfree(within);
    void *over = nullptr;
    const tifftest::Output output =
        tifftest::capture([&] { over = tiffcrop_limitMalloc(65); });
    EXPECT_EQ(over, nullptr);
    EXPECT_EQ(output.err, "MemoryLimitError: allocation of 65 bytes is "
                          "forbidden. Limit is 64.\n"
                          "                  use -k option to change limit.\n");

    tiffcrop_maxMalloc = 0;
    void *unlimited = tiffcrop_limitMalloc(65);
    EXPECT_NE(unlimited, nullptr);
    _TIFFfree(unlimited);
    const tifftest::Output negative =
        tifftest::capture([&] { over = tiffcrop_limitMalloc(-1); });
    EXPECT_EQ(over, nullptr);
    EXPECT_NE(negative.err.find("MemoryLimitError"), std::string::npos);
}

/* -------------------------------- init.c ------------------------------ */

using TiffcropInit = TiffcropState;

TEST_F(TiffcropInit, EveryMemberIsGivenItsStartUpValue)
{
    struct image_data image;
    std::memset(&image, 0xFF, sizeof(image));
    tiffcrop_initImageData(&image);
    EXPECT_EQ(image.xres, 0.0F);
    EXPECT_EQ(image.yres, 0.0F);
    EXPECT_EQ(image.width, 0U);
    EXPECT_EQ(image.length, 0U);
    EXPECT_EQ(image.planar, 0);
    EXPECT_EQ(image.photometric, 0);
    EXPECT_EQ(image.orientation, 0);
    EXPECT_EQ(image.bps, 0);
    EXPECT_EQ(image.spp, 0);
    EXPECT_EQ(image.res_unit, RESUNIT_NONE);
    EXPECT_EQ(image.compression, COMPRESSION_NONE);
    EXPECT_EQ(image.adjustments, 0);

    struct crop_mask crop;
    std::memset(&crop, 0xFF, sizeof(crop));
    tiffcrop_initCropMasks(&crop);
    EXPECT_EQ(crop.crop_mode, CROP_NONE);
    EXPECT_EQ(crop.edge_ref, EDGE_TOP);
    EXPECT_EQ(crop.photometric, INVERT_DATA_AND_TAG);
    EXPECT_EQ(crop.exp_mode, ONE_FILE_COMPOSITE);
    EXPECT_EQ(crop.img_mode, COMPOSITE_IMAGES);
    EXPECT_EQ(crop.zones, 0);
    EXPECT_EQ(crop.regions, 0);
    EXPECT_EQ(crop.selections, 0);
    EXPECT_EQ(crop.res_unit, RESUNIT_NONE);
    EXPECT_EQ(crop.width, 0.0);
    EXPECT_EQ(crop.length, 0.0);
    EXPECT_EQ(crop.bufftotal, 0U);
    EXPECT_EQ(crop.combined_width, 0U);
    EXPECT_EQ(crop.combined_length, 0U);
    EXPECT_EQ(crop.rotation, 0);
    EXPECT_EQ(crop.mirror, 0);
    EXPECT_EQ(crop.invert, 0);
    for (const double margin : crop.margins)
    {
        EXPECT_EQ(margin, 0.0);
    }
    for (int i = 0; i < MAX_REGIONS; i++)
    {
        SCOPED_TRACE(i);
        const struct coordpairs &corners = crop.corners[i];
        EXPECT_EQ(corners.X1, 0.0);
        EXPECT_EQ(corners.X2, 0.0);
        EXPECT_EQ(corners.Y1, 0.0);
        EXPECT_EQ(corners.Y2, 0.0);
        const struct region &region = crop.regionlist[i];
        EXPECT_EQ(region.x1, 0U);
        EXPECT_EQ(region.x2, 0U);
        EXPECT_EQ(region.y1, 0U);
        EXPECT_EQ(region.y2, 0U);
        EXPECT_EQ(region.width, 0U);
        EXPECT_EQ(region.length, 0U);
        EXPECT_EQ(region.buffsize, 0U);
        EXPECT_EQ(crop.zonelist[i].position, 0);
        EXPECT_EQ(crop.zonelist[i].total, 0);
    }

    struct pagedef page;
    std::memset(&page, 0xFF, sizeof(page));
    std::vector<struct pageseg> sections(MAX_SECTIONS);
    std::memset(sections.data(), 0xFF,
                sections.size() * sizeof(struct pageseg));
    struct buffinfo buffers[MAX_OUTBUFFS];
    std::memset(buffers, 0xFF, sizeof(buffers));
    tiffcrop_initPageSetup(&page, sections.data(), buffers);
    EXPECT_STREQ(page.name, "");
    EXPECT_EQ(page.mode, static_cast<uint32_t>(PAGE_MODE_NONE));
    EXPECT_EQ(page.total_sections, 0U);
    EXPECT_EQ(page.orient, static_cast<unsigned>(ORIENTATION_NONE));
    EXPECT_EQ(page.res_unit, RESUNIT_NONE);
    EXPECT_EQ(page.hres, 0.0);
    EXPECT_EQ(page.vres, 0.0);
    EXPECT_EQ(page.width, 0.0);
    EXPECT_EQ(page.length, 0.0);
    EXPECT_EQ(page.hmargin, 0.0);
    EXPECT_EQ(page.vmargin, 0.0);
    EXPECT_EQ(page.rows, 0U);
    EXPECT_EQ(page.cols, 0U);
    for (size_t i = 0; i < sections.size(); i++)
    {
        SCOPED_TRACE(i);
        EXPECT_EQ(sections[i].x1, 0U);
        EXPECT_EQ(sections[i].x2, 0U);
        EXPECT_EQ(sections[i].y1, 0U);
        EXPECT_EQ(sections[i].y2, 0U);
        EXPECT_EQ(sections[i].position, 0);
        EXPECT_EQ(sections[i].total, 0);
        EXPECT_EQ(sections[i].buffsize, 0U);
    }
    for (const struct buffinfo &buffer : buffers)
    {
        EXPECT_EQ(buffer.buffer, nullptr);
        EXPECT_EQ(buffer.size, 0U);
    }

    struct dump_opts dump;
    std::memset(&dump, 0xFF, sizeof(dump));
    tiffcrop_initDumpOptions(&dump);
    EXPECT_EQ(dump.debug, 0);
    EXPECT_EQ(dump.format, DUMP_NONE);
    EXPECT_EQ(dump.level, 1);
    EXPECT_STREQ(dump.mode, "w");
    EXPECT_STREQ(dump.infilename, "");
    EXPECT_STREQ(dump.outfilename, "");
    EXPECT_EQ(dump.infile, nullptr);
    EXPECT_EQ(dump.outfile, nullptr);
}

} // namespace
