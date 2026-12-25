/*
 * Command-line tests of tiff2pdf: strips, tiles and pages, and the memory
 * limit.
 */

#include "tool_tiff2pdf_jpeg.h"

using namespace tiff2pdftool;

namespace
{

/* ----------------------------- structure ----------------------------- */

TEST(Tiff2PdfStructure, StripsAreJoined)
{
    for (const uint32_t rows : {1u, 5u, 12u})
    {
        SCOPED_TRACE(rows);
        tifftest::ScratchFiles scratch;
        Img image = rgbImage();
        image.rowsPerStrip = rows;
        const Conversion out =
            convertImage(scratch, "tool_tiff2pdf_strips", image, {});
        ASSERT_EQ(out.result.exitCode, 0) << out.result.errors;
        EXPECT_EQ(imageData(out.pdf),
                  std::vector<std::string>{asString(patternSamples(image))});
    }
}

/* The part of @p data, of @p bytes bytes per pixel, covered by the tile of
 * @p image at (@p x0, @p y0) cropped to the image. */
std::string cropTile(const std::string &data, const Img &image, size_t bytes,
                     uint32_t x0, uint32_t y0)
{
    std::string tile;
    const uint32_t width = std::min(image.tileWidth, image.width - x0);
    const uint32_t length = std::min(image.tileLength, image.length - y0);
    for (uint32_t y = 0; y < length; y++)
    {
        tile += data.substr((static_cast<size_t>(y0 + y) * image.width + x0) *
                                bytes,
                            width * bytes);
    }
    return tile;
}

/* A 40x24 image in 32x16 tiles. */
Img tiledImage(uint16_t photometric, uint16_t spp)
{
    Img image;
    image.width = 40;
    image.length = 24;
    image.tileWidth = 32;
    image.tileLength = 16;
    image.photometric = photometric;
    image.spp = spp;
    return image;
}

struct TiledClass
{
    const char *name;
    uint16_t photometric;
    uint16_t spp;
    Convert conversion;
};

void PrintTo(const TiledClass &c, std::ostream *os) { *os << c.name; }

class Tiff2PdfTiledClass : public testing::TestWithParam<TiledClass>
{
};

/* Tiles, of which the right and bottom ones are cropped to the image. */
TEST_P(Tiff2PdfTiledClass, TilesHoldTheirPartOfTheImage)
{
    const TiledClass &c = GetParam();
    tifftest::ScratchFiles scratch;
    const Img image = tiledImage(c.photometric, c.spp);
    const Conversion out =
        convertImage(scratch, std::string("tool_tiff2pdf_tiled_") + c.name,
                     image, {"-d", "-n"});
    ASSERT_EQ(out.result.exitCode, 0) << out.result.errors;
    EXPECT_EQ(out.result.errors, "");
    const std::string data =
        asString(converted(patternSamples(image), c.conversion));
    const size_t bytes = data.size() / image.width / image.length;
    EXPECT_EQ(imageData(out.pdf),
              (std::vector<std::string>{cropTile(data, image, bytes, 0, 0),
                                        cropTile(data, image, bytes, 32, 0),
                                        cropTile(data, image, bytes, 0, 16),
                                        cropTile(data, image, bytes, 32, 16)}));
    EXPECT_EQ(pdfValues(out.pdf, "/Width "),
              (std::vector<std::string>{"32", "8", "32", "8"}));
    EXPECT_EQ(pdfValues(out.pdf, "/Height "),
              (std::vector<std::string>{"16", "16", "8", "8"}));
}

const TiledClass kTiledClasses[] = {
    {"Grey", PHOTOMETRIC_MINISBLACK, 1, Convert::None},
    {"Rgb", PHOTOMETRIC_RGB, 3, Convert::None},
    {"Cmyk", PHOTOMETRIC_SEPARATED, 4, Convert::None},
    {"CieLab", PHOTOMETRIC_CIELAB, 3, Convert::FlipLabSigns},
};

INSTANTIATE_TEST_SUITE_P(Classes, Tiff2PdfTiledClass,
                         testing::ValuesIn(kTiledClasses),
                         [](const testing::TestParamInfo<TiledClass> &info)
                         { return std::string(info.param.name); });

TEST(Tiff2PdfStructure, BilevelTiles)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX4, "CCITT");
    tifftest::ScratchFiles scratch;
    Img image;
    image.width = 80;
    image.length = 24;
    image.bps = 1;
    image.photometric = PHOTOMETRIC_MINISWHITE;
    image.tileWidth = 64;
    image.tileLength = 16;
    const Conversion out =
        convertImage(scratch, "tool_tiff2pdf_tiled_g4", image, {"-b", "-i"});
    ASSERT_EQ(out.result.exitCode, 0) << out.result.errors;
    const std::vector<std::string> streams = imageData(out.pdf);
    ASSERT_EQ(streams.size(), 4u);
    EXPECT_EQ(pdfValues(out.pdf, "/Interpolate ").size(), 4u);
    /* -i inverts every tile: min-is-white has no BlackIs1 without it. */
    EXPECT_EQ(pdfValues(out.pdf, "/BlackIs1 true").size(), 4u);
    const std::vector<uint8_t> data = patternSamples(image);
    const uint32_t xs[] = {0, 64, 0, 64};
    const uint32_t ys[] = {0, 0, 16, 16};
    for (size_t t = 0; t < 4; t++)
    {
        SCOPED_TRACE(t);
        Img tile = image;
        tile.width = t % 2 == 0 ? 64 : 16;
        tile.length = t < 2 ? 16 : 8;
        std::vector<uint8_t> expected;
        for (uint32_t y = 0; y < tile.length; y++)
        {
            const uint8_t *row =
                data.data() + static_cast<size_t>(ys[t] + y) * 10 + xs[t] / 8;
            expected.insert(expected.end(), row, row + tile.width / 8);
        }
        EXPECT_TRUE(g4Holds(scratch, "tool_tiff2pdf_tiled_g4", streams[t], tile,
                            expected));
    }
}

/* Deflate tiles are passed through whole, but not the cropped edge ones. */
TEST(Tiff2PdfStructure, DeflateEdgeTilesAreReencoded)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_ADOBE_DEFLATE, "Deflate");
    tifftest::ScratchFiles scratch;
    const std::string in = scratch.add("tool_tiff2pdf_tiled_dz.tiff");
    Img image = tiledImage(PHOTOMETRIC_MINISBLACK, 1);
    image.compression = COMPRESSION_ADOBE_DEFLATE;
    ASSERT_TRUE(writeImage(in, image));
    const Conversion out =
        convert(scratch, "tool_tiff2pdf_tiled_dz", {"-b", "-i"}, in);
    ASSERT_EQ(out.result.exitCode, 0) << out.result.errors;
    const std::vector<std::string> streams = imageData(out.pdf);
    ASSERT_EQ(streams.size(), 4u);
    EXPECT_EQ(streams[0], readRawStrile(in, 0));
    const std::string data = asString(patternSamples(image));
    const std::pair<uint32_t, uint32_t> origins[] = {
        {32, 0}, {0, 16}, {32, 16}};
    for (size_t t = 1; t < 4; t++)
    {
        SCOPED_TRACE(t);
        const std::string expected = cropTile(
            data, image, 1, origins[t - 1].first, origins[t - 1].second);
        const std::optional<std::string> inflated = inflatePdfStream(
            scratch.add("tool_tiff2pdf_tiled_dz-w.tiff"), streams[t],
            static_cast<uint32_t>(expected.size()));
        ASSERT_TRUE(inflated.has_value());
        EXPECT_EQ(*inflated, expected);
    }
    EXPECT_EQ(pdfValues(out.pdf, "/Decode [").size(), 4u);
    EXPECT_EQ(pdfValues(out.pdf, "/Interpolate ").size(), 4u);
}

/* Whole Group 4 tiles are passed through. */
TEST(Tiff2PdfStructure, Group4TilesArePassedThrough)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX4, "CCITT");
    for (const int fillOrder : {FILLORDER_MSB2LSB, FILLORDER_LSB2MSB})
    {
        SCOPED_TRACE(fillOrder);
        tifftest::ScratchFiles scratch;
        const std::string in = scratch.add("tool_tiff2pdf_g4tiles.tiff");
        Img image;
        image.width = 128;
        image.length = 32;
        image.bps = 1;
        image.tileWidth = 64;
        image.tileLength = 16;
        image.compression = COMPRESSION_CCITTFAX4;
        ASSERT_TRUE(
            writeImage(in, image, [fillOrder](TIFF *tif)
                       { TIFFSetField(tif, TIFFTAG_FILLORDER, fillOrder); }));
        std::vector<std::string> stored;
        for (uint32_t t = 0; t < 4; t++)
        {
            stored.push_back(readRawStrile(in, t));
            if (fillOrder == FILLORDER_LSB2MSB)
            {
                TIFFReverseBits(
                    reinterpret_cast<uint8_t *>(stored.back().data()),
                    static_cast<tmsize_t>(stored.back().size()));
            }
        }
        const Conversion out =
            convert(scratch, "tool_tiff2pdf_g4tiles", {}, in);
        ASSERT_EQ(out.result.exitCode, 0) << out.result.errors;
        EXPECT_EQ(imageData(out.pdf), stored);
    }
}

/* See issue #1319.  Tiles of separate
 * planes are interleaved, but only as many bytes are written as one plane
 * holds, and the run succeeds. */
TEST(Tiff2PdfStructure, SeparatePlaneTilesAreTruncated)
{
    tifftest::ScratchFiles scratch;
    Img image = tiledImage(PHOTOMETRIC_RGB, 3);
    image.planar = PLANARCONFIG_SEPARATE;
    const Conversion out =
        convertImage(scratch, "tool_tiff2pdf_tiled_sep", image, {});
    ASSERT_EQ(out.result.exitCode, 0) << out.result.errors;
    EXPECT_EQ(out.result.errors, "");
    const std::vector<std::string> streams = imageData(out.pdf);
    ASSERT_EQ(streams.size(), 4u);
    const std::string data = asString(patternSamples(image));
    EXPECT_EQ(streams[0], cropTile(data, image, 3, 0, 0).substr(0, 32 * 16));
    EXPECT_EQ(streams[1].size(), 8u * 16u);
    EXPECT_EQ(streams[2].size(), 32u * 8u);
    EXPECT_EQ(streams[3].size(), 8u * 8u);
}

/* See issue #1319.  Tiled RGBA images
 * cannot be converted: the output still has four samples per pixel after the
 * alpha has been removed from the data. */
TEST(Tiff2PdfStructure, TiledRgbaFails)
{
    for (void (*alpha)(TIFF *) : {associatedAlpha, unassociatedAlpha})
    {
        tifftest::ScratchFiles scratch;
        const Conversion out =
            convertImage(scratch, "tool_tiff2pdf_tiled_rgba",
                         tiledImage(PHOTOMETRIC_RGB, 4), {}, alpha);
        EXPECT_EQ(out.result.exitCode, 1) << out.result.errors;
        EXPECT_TRUE(tifftest::contains(out.result.errors,
                                       "Size mismatch input 1536, output 2048"))
            << out.result.errors;
    }
}

/* The palette is shared by the tiles; -j cannot expand it for tiles.
 * See issue #1319. */
TEST(Tiff2PdfStructure, PaletteTiles)
{
    tifftest::ScratchFiles scratch;
    const std::string in = scratch.add("tool_tiff2pdf_tiled_pal.tiff");
    const Img image = tiledImage(PHOTOMETRIC_PALETTE, 1);
    ASSERT_TRUE(
        writeImage(in, image, [](TIFF *tif) { setColorMap(tif, 8, 257); }));
    const Conversion out = convert(scratch, "tool_tiff2pdf_tiled_pal", {}, in);
    ASSERT_EQ(out.result.exitCode, 0) << out.result.errors;
    const std::string data = asString(patternSamples(image));
    EXPECT_EQ(imageData(out.pdf),
              (std::vector<std::string>{cropTile(data, image, 1, 0, 0),
                                        cropTile(data, image, 1, 32, 0),
                                        cropTile(data, image, 1, 0, 16),
                                        cropTile(data, image, 1, 32, 16)}));
    /* One lookup table, object 7, which every tile refers to. */
    EXPECT_EQ(pdfValues(out.pdf, "/ColorSpace "),
              std::vector<std::string>(4, "[ /Indexed /DeviceRGB "));
    EXPECT_EQ(pdfValues(out.pdf, "\n255 "),
              std::vector<std::string>(4, "7 0 R ]"));
    EXPECT_EQ(streamAfter(out.pdf, "7 0 obj"), paletteTable(8));
    EXPECT_TRUE(tifftest::contains(out.pdf, "/ImageI "));
    if (TIFFIsCODECConfigured(COMPRESSION_JPEG))
    {
        const Conversion jpeg =
            convert(scratch, "tool_tiff2pdf_tiled_pal", {"-j"}, in);
        EXPECT_EQ(jpeg.result.exitCode, 1);
        EXPECT_TRUE(
            tifftest::contains(jpeg.result.errors, "Size mismatch input"))
            << jpeg.result.errors;
    }
}

/* One page of @p width pixels at 72 dpi, so that its page is as wide in
 * points, with @p tags. */
Page widthPage(uint32_t width, const TagSetup &tags = TagSetup())
{
    Img image;
    image.width = width;
    return {image, [tags](TIFF *tif)
            {
                TIFFSetField(tif, TIFFTAG_XRESOLUTION, 72.0);
                TIFFSetField(tif, TIFFTAG_YRESOLUTION, 72.0);
                if (tags)
                {
                    tags(tif);
                }
            }};
}

/* The widths of the pages of the PDF of @p pages, in order. */
std::vector<int> pageWidths(const std::vector<Page> &pages)
{
    tifftest::ScratchFiles scratch;
    const std::string in = scratch.add("tool_tiff2pdf_pages.tiff");
    EXPECT_TRUE(writePages(in, pages));
    const Conversion out = convert(scratch, "tool_tiff2pdf_pages", {}, in);
    EXPECT_EQ(out.result.exitCode, 0) << out.result.errors;
    std::vector<int> widths;
    for (const std::string &box : mediaBoxes(out.pdf))
    {
        const std::vector<double> numbers = pdfNumbers(box);
        widths.push_back(numbers.size() == 4 ? static_cast<int>(numbers[2])
                                             : -1);
    }
    EXPECT_EQ(pdfValue(out.pdf, "/Count "),
              std::to_string(widths.size()) + " ");
    return widths;
}

TagSetup pageNumber(uint16_t page, uint16_t total)
{
    return [page, total](TIFF *tif)
    { TIFFSetField(tif, TIFFTAG_PAGENUMBER, page, total); };
}

TagSetup subfileType(uint32_t type)
{
    return [type](TIFF *tif) { TIFFSetField(tif, TIFFTAG_SUBFILETYPE, type); };
}

TEST(Tiff2PdfStructure, PagesFollowTheDirectories)
{
    EXPECT_EQ(pageWidths({widthPage(10), widthPage(20), widthPage(30)}),
              (std::vector<int>{10, 20, 30}));
}

TEST(Tiff2PdfStructure, PagesAreSortedByPageNumber)
{
    EXPECT_EQ(pageWidths({widthPage(10, pageNumber(2, 3)),
                          widthPage(20, pageNumber(0, 3)),
                          widthPage(30, pageNumber(1, 3))}),
              (std::vector<int>{20, 30, 10}));
    /* equal numbers keep the order of the file */
    EXPECT_EQ(pageWidths({widthPage(10, pageNumber(1, 0)),
                          widthPage(20, pageNumber(1, 0)),
                          widthPage(30, pageNumber(0, 0))}),
              (std::vector<int>{30, 10, 20}));
    /* a page number beyond the total is replaced by the total */
    EXPECT_EQ(pageWidths({widthPage(10, pageNumber(9, 1)),
                          widthPage(20, pageNumber(2, 3)),
                          widthPage(30, pageNumber(0, 3))}),
              (std::vector<int>{30, 10, 20}));
}

TEST(Tiff2PdfStructure, SubfileTypeSelectsThePages)
{
    EXPECT_EQ(
        pageWidths(
            {widthPage(10, subfileType(0)),
             widthPage(20, subfileType(FILETYPE_REDUCEDIMAGE)),
             widthPage(30, subfileType(FILETYPE_PAGE | FILETYPE_REDUCEDIMAGE)),
             widthPage(40, subfileType(FILETYPE_MASK)), widthPage(50)}),
        (std::vector<int>{10, 30, 50}));
    /* PageNumber makes a page of a reduced image */
    EXPECT_EQ(pageWidths({widthPage(10, pageNumber(0, 2)),
                          widthPage(20,
                                    [](TIFF *tif)
                                    {
                                        TIFFSetField(tif, TIFFTAG_PAGENUMBER, 1,
                                                     2);
                                        TIFFSetField(tif, TIFFTAG_SUBFILETYPE,
                                                     FILETYPE_REDUCEDIMAGE);
                                    })}),
              (std::vector<int>{10, 20}));
}

/* A SubIFD is not a page, whatever it holds. */
TEST(Tiff2PdfStructure, SubIfdsAreNotPages)
{
    for (const uint32_t type : {static_cast<uint32_t>(FILETYPE_PAGE),
                                static_cast<uint32_t>(FILETYPE_REDUCEDIMAGE)})
    {
        SCOPED_TRACE(type);
        const uint64_t offset = 0;
        EXPECT_EQ(
            pageWidths(
                {widthPage(10, [&offset](TIFF *tif)
                           { TIFFSetField(tif, TIFFTAG_SUBIFD, 1, &offset); }),
                 widthPage(20, subfileType(type)), widthPage(30)}),
            (std::vector<int>{10, 30}));
    }
}

/* See issue #1319.  A file with no page
 * gives a PDF with no page, and success. */
TEST(Tiff2PdfStructure, NoPageAtAll)
{
    EXPECT_EQ(pageWidths({widthPage(10, subfileType(FILETYPE_REDUCEDIMAGE))}),
              std::vector<int>{});
}

/* Each page has its own colour space, tiles and palette. */
TEST(Tiff2PdfStructure, MixedPages)
{
    tifftest::ScratchFiles scratch;
    const std::string in = scratch.add("tool_tiff2pdf_mixed.tiff");
    const Img tiled = tiledImage(PHOTOMETRIC_RGB, 3);
    Img palette;
    palette.photometric = PHOTOMETRIC_PALETTE;
    ASSERT_TRUE(
        writePages(in, {{tiled, TagSetup()},
                        {palette, [](TIFF *tif) { setColorMap(tif, 8, 257); }},
                        {Img(), TagSetup()}}));
    const Conversion out = convert(scratch, "tool_tiff2pdf_mixed", {}, in);
    ASSERT_EQ(out.result.exitCode, 0) << out.result.errors;
    EXPECT_EQ(out.result.errors, "");
    EXPECT_EQ(pdfValue(out.pdf, "/Count "), "3 ");
    const std::string rgb = asString(patternSamples(tiled));
    EXPECT_EQ(imageData(out.pdf),
              (std::vector<std::string>{cropTile(rgb, tiled, 3, 0, 0),
                                        cropTile(rgb, tiled, 3, 32, 0),
                                        cropTile(rgb, tiled, 3, 0, 16),
                                        cropTile(rgb, tiled, 3, 32, 16),
                                        asString(patternSamples(palette)),
                                        asString(patternSamples(Img()))}));
    std::vector<std::string> spaces(4, "/DeviceRGB ");
    spaces.emplace_back("[ /Indexed /DeviceRGB ");
    spaces.emplace_back("/DeviceGray ");
    EXPECT_EQ(pdfValues(out.pdf, "/ColorSpace "), spaces);
    const std::vector<std::string> lookups = pdfValues(out.pdf, "\n255 ");
    ASSERT_EQ(lookups.size(), 1u);
    const std::string table = lookups[0].substr(0, lookups[0].find(' '));
    EXPECT_EQ(streamAfter(out.pdf, "\n" + table + " 0 obj"), paletteTable(8));
}

/* JPEG strips whose restart interval does not fit in 16 bits, here 512 x 129
 * blocks, are re-encoded. */
TEST(Tiff2PdfStructure, JpegStripsTooLargeToJoinAreReencoded)
{
    SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    tifftest::ScratchFiles scratch;
    Img image;
    image.width = 4096;
    image.length = 1040;
    image.rowsPerStrip = 1032;
    image.compression = COMPRESSION_JPEG;
    const Conversion out =
        convertImage(scratch, "tool_tiff2pdf_bigstrips", image, {});
    ASSERT_EQ(out.result.exitCode, 0) << out.result.errors;
    EXPECT_TRUE(tifftest::contains(
        out.result.errors,
        "the restart interval or image height is not representable, "
        "re-encoding it"))
        << out.result.errors;
    EXPECT_FALSE(tifftest::contains(out.pdf, "/Filter"));
    ASSERT_EQ(imageData(out.pdf).size(), 1u);
    EXPECT_EQ(imageData(out.pdf)[0].size(), 4096u * 1040u);
}

/* ------------------------- limits and bad input ---------------------- */

/* The page image needs 1100000 bytes, the tile 1081600. */
TEST(Tiff2PdfLimits, ImageOverTheMemoryLimitFails)
{
    for (const bool tiled : {false, true})
    {
        SCOPED_TRACE(tiled);
        tifftest::ScratchFiles scratch;
        Img image;
        image.width = 1100;
        image.length = 1000;
        if (tiled)
        {
            image.width = image.length = 1040;
            image.tileWidth = image.tileLength = 1040;
        }
        const std::string size = tiled ? "1081600" : "1100000";
        const std::string in = scratch.add("tool_tiff2pdf_limit.tiff");
        ASSERT_TRUE(writeImage(in, image));
        const Conversion out =
            convert(scratch, "tool_tiff2pdf_limit", {"-m", "1"}, in);
        EXPECT_EQ(out.result.exitCode, 1);
        EXPECT_TRUE(tifftest::contains(
            out.result.errors,
            "Allocation of " + size +
                " bytes is forbidden. Limit is 1048576. Use -m option to "
                "change limit"))
            << out.result.errors;
        for (const char *limit : {"0", "2"})
        {
            SCOPED_TRACE(limit);
            const Conversion ok =
                convert(scratch, "tool_tiff2pdf_limit", {"-m", limit}, in);
            EXPECT_EQ(ok.result.exitCode, 0) << ok.result.errors;
        }
    }
}

} // namespace
