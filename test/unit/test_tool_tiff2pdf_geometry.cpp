/*
 * Command-line tests of tiff2pdf: page geometry, from the orientation and
 * resolution of the input.
 */

#include "tool_tiff2pdf_jpeg.h"

using namespace tiff2pdftool;

namespace
{

/* -------------------------- page geometry --------------------------- */

/* A 40x20 image at 100 dpi, which is 28.8 x 14.4 points, on letter paper,
 * with every Orientation. */
struct Placement
{
    uint16_t orientation;
    const char *mediaBox;
    const char *cm;     /* without -F */
    const char *fillCm; /* with -F */
};

void PrintTo(const Placement &placement, std::ostream *os)
{
    *os << placement.orientation;
}

/* See issue #1319.  With Orientation 5
 * to 8 the page is turned but the image is centred on the unturned page: it
 * is off centre, and with -F partly off the page. */
const Placement kPlacements[] = {
    {1, "[0.0000 0.0000 612.0000 792.0000] ",
     "28.8000 0.0000 0.0000 14.4000 291.6000 388.8000",
     "612.0000 0.0000 0.0000 306.0000 0.0000 243.0000"},
    {2, "[0.0000 0.0000 612.0000 792.0000] ",
     "-28.8000 0.0000 0.0000 14.4000 320.4000 388.8000",
     "-612.0000 0.0000 0.0000 306.0000 612.0000 243.0000"},
    {3, "[0.0000 0.0000 612.0000 792.0000] ",
     "-28.8000 0.0000 0.0000 -14.4000 320.4000 403.2000",
     "-612.0000 0.0000 0.0000 -306.0000 612.0000 549.0000"},
    {4, "[0.0000 0.0000 612.0000 792.0000] ",
     "28.8000 0.0000 0.0000 -14.4000 291.6000 403.2000",
     "612.0000 0.0000 0.0000 -306.0000 0.0000 549.0000"},
    {5, "[0.0000 0.0000 792.0000 612.0000] ",
     "0.0000 -28.8000 -14.4000 0.0000 306.0000 417.6000",
     "0.0000 -612.0000 -306.0000 0.0000 306.0000 855.0000"},
    {6, "[0.0000 0.0000 792.0000 612.0000] ",
     "0.0000 -28.8000 14.4000 0.0000 291.6000 417.6000",
     "0.0000 -612.0000 306.0000 0.0000 0.0000 855.0000"},
    {7, "[0.0000 0.0000 792.0000 612.0000] ",
     "0.0000 28.8000 14.4000 0.0000 291.6000 388.8000",
     "0.0000 612.0000 306.0000 0.0000 0.0000 243.0000"},
    {8, "[0.0000 0.0000 792.0000 612.0000] ",
     "0.0000 28.8000 -14.4000 0.0000 306.0000 388.8000",
     "0.0000 612.0000 -306.0000 0.0000 306.0000 243.0000"},
};

class Tiff2PdfOrientationGeometry : public testing::TestWithParam<Placement>
{
};

std::vector<std::string> orientedOutput(tifftest::ScratchFiles &scratch,
                                        const std::string &prefix,
                                        const Img &image, uint16_t orientation,
                                        const std::vector<std::string> &options)
{
    const Conversion out =
        convertImage(scratch, prefix, image, options,
                     [orientation](TIFF *tif)
                     {
                         TIFFSetField(tif, TIFFTAG_ORIENTATION, orientation);
                         TIFFSetField(tif, TIFFTAG_XRESOLUTION, 100.0);
                         TIFFSetField(tif, TIFFTAG_YRESOLUTION, 100.0);
                     });
    EXPECT_EQ(out.result.exitCode, 0) << out.result.errors;
    std::vector<std::string> lines = mediaBoxes(out.pdf);
    for (const std::string &line : pagePlacements(out.pdf))
    {
        lines.push_back(line);
    }
    return lines;
}

TEST_P(Tiff2PdfOrientationGeometry, MatrixOfAnUntiledImage)
{
    const Placement &p = GetParam();
    tifftest::ScratchFiles scratch;
    Img image;
    image.width = 40;
    image.length = 20;
    const std::string prefix =
        "tool_tiff2pdf_geo_" + std::to_string(p.orientation);
    for (const bool fill : {false, true})
    {
        std::vector<std::string> options = {"-p", "letter"};
        if (fill)
        {
            options.emplace_back("-F");
        }
        const std::vector<std::string> lines =
            orientedOutput(scratch, prefix, image, p.orientation, options);
        const std::vector<std::string> expected = {
            p.mediaBox,
            std::string("q  ") + (fill ? p.fillCm : p.cm) + " cm /Im1 Do Q"};
        EXPECT_EQ(lines, expected) << (fill ? "-F" : "");
    }
}

INSTANTIATE_TEST_SUITE_P(
    Orientations, Tiff2PdfOrientationGeometry, testing::ValuesIn(kPlacements),
    [](const testing::TestParamInfo<Placement> &info)
    { return "Orientation" + std::to_string(info.param.orientation); });

/* A 40x24 image in 32x16 tiles, on its own page: two columns of which the
 * right one is 8 wide, two rows of which the bottom one is 8 long. */
struct TiledPlacement
{
    uint16_t orientation;
    const char *lines[5]; /* the MediaBox and the four tiles */
};

void PrintTo(const TiledPlacement &placement, std::ostream *os)
{
    *os << placement.orientation;
}

const TiledPlacement kTiledPlacements[] = {
    {1,
     {"[0.0000 0.0000 28.8000 17.2800] ",
      "q  23.0400 0.0000 0.0000 11.5200 0.0000 5.7600 cm /Im1_1 Do Q",
      "q  5.7600 0.0000 0.0000 11.5200 23.0400 5.7600 cm /Im1_2 Do Q",
      "q  23.0400 0.0000 0.0000 5.7600 0.0000 0.0000 cm /Im1_3 Do Q",
      "q  5.7600 0.0000 0.0000 5.7600 23.0400 0.0000 cm /Im1_4 Do Q"}},
    {2,
     {"[0.0000 0.0000 28.8000 17.2800] ",
      "q  -23.0400 0.0000 0.0000 11.5200 28.8000 5.7600 cm /Im1_1 Do Q",
      "q  -5.7600 0.0000 0.0000 11.5200 5.7600 5.7600 cm /Im1_2 Do Q",
      "q  -23.0400 0.0000 0.0000 5.7600 28.8000 0.0000 cm /Im1_3 Do Q",
      "q  -5.7600 0.0000 0.0000 5.7600 5.7600 0.0000 cm /Im1_4 Do Q"}},
    {3,
     {"[0.0000 0.0000 28.8000 17.2800] ",
      "q  -23.0400 0.0000 0.0000 -11.5200 28.8000 11.5200 cm /Im1_1 Do Q",
      "q  -5.7600 0.0000 0.0000 -11.5200 5.7600 11.5200 cm /Im1_2 Do Q",
      "q  -23.0400 0.0000 0.0000 -5.7600 28.8000 17.2800 cm /Im1_3 Do Q",
      "q  -5.7600 0.0000 0.0000 -5.7600 5.7600 17.2800 cm /Im1_4 Do Q"}},
    {4,
     {"[0.0000 0.0000 28.8000 17.2800] ",
      "q  23.0400 0.0000 0.0000 -11.5200 0.0000 11.5200 cm /Im1_1 Do Q",
      "q  5.7600 0.0000 0.0000 -11.5200 23.0400 11.5200 cm /Im1_2 Do Q",
      "q  23.0400 0.0000 0.0000 -5.7600 0.0000 17.2800 cm /Im1_3 Do Q",
      "q  5.7600 0.0000 0.0000 -5.7600 23.0400 17.2800 cm /Im1_4 Do Q"}},
    {5,
     {"[0.0000 0.0000 17.2800 28.8000] ",
      "q  0.0000 -23.0400 -11.5200 0.0000 11.5200 28.8000 cm /Im1_1 Do Q",
      "q  0.0000 -5.7600 -11.5200 0.0000 11.5200 5.7600 cm /Im1_2 Do Q",
      "q  0.0000 -23.0400 -5.7600 0.0000 17.2800 28.8000 cm /Im1_3 Do Q",
      "q  0.0000 -5.7600 -5.7600 0.0000 17.2800 5.7600 cm /Im1_4 Do Q"}},
    {6,
     {"[0.0000 0.0000 17.2800 28.8000] ",
      "q  0.0000 -23.0400 11.5200 0.0000 5.7600 28.8000 cm /Im1_1 Do Q",
      "q  0.0000 -5.7600 11.5200 0.0000 5.7600 5.7600 cm /Im1_2 Do Q",
      "q  0.0000 -23.0400 5.7600 0.0000 0.0000 28.8000 cm /Im1_3 Do Q",
      "q  0.0000 -5.7600 5.7600 0.0000 0.0000 5.7600 cm /Im1_4 Do Q"}},
    {7,
     {"[0.0000 0.0000 17.2800 28.8000] ",
      "q  0.0000 23.0400 11.5200 0.0000 5.7600 0.0000 cm /Im1_1 Do Q",
      "q  0.0000 5.7600 11.5200 0.0000 5.7600 23.0400 cm /Im1_2 Do Q",
      "q  0.0000 23.0400 5.7600 0.0000 0.0000 0.0000 cm /Im1_3 Do Q",
      "q  0.0000 5.7600 5.7600 0.0000 0.0000 23.0400 cm /Im1_4 Do Q"}},
    {8,
     {"[0.0000 0.0000 17.2800 28.8000] ",
      "q  0.0000 23.0400 -11.5200 0.0000 11.5200 0.0000 cm /Im1_1 Do Q",
      "q  0.0000 5.7600 -11.5200 0.0000 11.5200 23.0400 cm /Im1_2 Do Q",
      "q  0.0000 23.0400 -5.7600 0.0000 17.2800 0.0000 cm /Im1_3 Do Q",
      "q  0.0000 5.7600 -5.7600 0.0000 17.2800 23.0400 cm /Im1_4 Do Q"}},
};

class Tiff2PdfOrientationTiles : public testing::TestWithParam<TiledPlacement>
{
};

TEST_P(Tiff2PdfOrientationTiles, MatrixOfEveryTile)
{
    tifftest::ScratchFiles scratch;
    Img image;
    image.width = 40;
    image.length = 24;
    image.tileWidth = 32;
    image.tileLength = 16;
    EXPECT_EQ(orientedOutput(scratch,
                             "tool_tiff2pdf_geot_" +
                                 std::to_string(GetParam().orientation),
                             image, GetParam().orientation, {}),
              std::vector<std::string>(std::begin(GetParam().lines),
                                       std::end(GetParam().lines)));
}

INSTANTIATE_TEST_SUITE_P(
    Orientations, Tiff2PdfOrientationTiles, testing::ValuesIn(kTiledPlacements),
    [](const testing::TestParamInfo<TiledPlacement> &info)
    { return "Orientation" + std::to_string(info.param.orientation); });

/* The resolution tags of a 100x50 image (no tag for a zero), the options,
 * and the page size they give. */
struct Resolution
{
    const char *name;
    uint16_t unit; /* 0 for no ResolutionUnit tag */
    float xres;
    float yres;
    std::array<const char *, 6> options; /* unused elements are null */
    const char *mediaBox;
};

void PrintTo(const Resolution &r, std::ostream *os) { *os << r.name; }

const Resolution kResolutions[] = {
    {"Inch", RESUNIT_INCH, 100, 50, {}, "[0.0000 0.0000 72.0000 72.0000] "},
    /* ResolutionUnit defaults to inches */
    {"NoUnitTag", 0, 100, 50, {}, "[0.0000 0.0000 72.0000 72.0000] "},
    {"Centimetre",
     RESUNIT_CENTIMETER,
     100,
     100,
     {},
     "[0.0000 0.0000 28.3465 14.1732] "},
    /* See issue #1319.  Without a unit
     * the resolution gives the page size in points, not in inches, so 100
     * pixels at a resolution of 100 are 1 point wide. */
    {"None", RESUNIT_NONE, 100, 50, {}, "[0.0000 0.0000 1.0000 1.0000] "},
    {"NoneCentimetres",
     RESUNIT_NONE,
     100,
     50,
     {"-u", "m"},
     "[0.0000 0.0000 0.3937 0.3937] "},
    {"InchCentimetres",
     RESUNIT_INCH,
     100,
     50,
     {"-u", "m"},
     "[0.0000 0.0000 72.0000 72.0000] "},
    {"NoResolution",
     RESUNIT_INCH,
     0,
     0,
     {},
     "[0.0000 0.0000 24.0000 12.0000] "},
    {"XAndYDefault",
     RESUNIT_INCH,
     0,
     0,
     {"-x", "200", "-y", "100"},
     "[0.0000 0.0000 36.0000 36.0000] "},
    {"DefaultsDoNotOverrideTags",
     RESUNIT_INCH,
     100,
     50,
     {"-x", "200", "-y", "200"},
     "[0.0000 0.0000 72.0000 72.0000] "},
    {"OverrideWithRo",
     RESUNIT_INCH,
     100,
     50,
     {"-r", "o", "-x", "200", "-y", "100"},
     "[0.0000 0.0000 36.0000 36.0000] "},
    {"ResolutionDefaultWithRd",
     RESUNIT_INCH,
     100,
     50,
     {"-r", "d", "-x", "200", "-y", "100"},
     "[0.0000 0.0000 72.0000 72.0000] "},
    {"NoneNoResolution",
     RESUNIT_NONE,
     0,
     0,
     {},
     "[0.0000 0.0000 0.3333 0.1667] "},
    {"NoneDefaults",
     RESUNIT_NONE,
     0,
     0,
     {"-x", "2", "-y", "1"},
     "[0.0000 0.0000 50.0000 50.0000] "},
    {"InchDefaults",
     RESUNIT_INCH,
     0,
     0,
     {"-u", "i", "-x", "100", "-y", "50"},
     "[0.0000 0.0000 72.0000 72.0000] "},
    /* See issue #1319.  -u i does not
     * undo an earlier -u m. */
    {"InchAfterCentimetres",
     RESUNIT_NONE,
     100,
     50,
     {"-u", "m", "-u", "i"},
     "[0.0000 0.0000 0.3937 0.3937] "},
    /* -x and -y are converted from the unit of an earlier -u only */
    {"CentimetreDefaults",
     RESUNIT_INCH,
     0,
     0,
     {"-u", "m", "-x", "100", "-y", "50"},
     "[0.0000 0.0000 182.8800 182.8800] "},
    /* See issue #1319.  -u applies only
     * to the numbers given after it. */
    {"CentimetresAfterDefaults",
     RESUNIT_INCH,
     0,
     0,
     {"-x", "100", "-y", "50", "-u", "m"},
     "[0.0000 0.0000 72.0000 72.0000] "},
    {"Width",
     RESUNIT_INCH,
     100,
     50,
     {"-w", "2"},
     "[0.0000 0.0000 144.0000 792.0000] "},
    {"Length",
     RESUNIT_INCH,
     100,
     50,
     {"-l", "3"},
     "[0.0000 0.0000 612.0000 216.0000] "},
    {"WidthAndLengthCentimetres",
     RESUNIT_INCH,
     100,
     50,
     {"-u", "m", "-w", "2.54", "-l", "5.08"},
     "[0.0000 0.0000 72.0000 144.0000] "},
    {"WidthBeforeCentimetres",
     RESUNIT_INCH,
     100,
     50,
     {"-w", "2", "-u", "m"},
     "[0.0000 0.0000 144.0000 792.0000] "},
    {"PaperAfterWidth",
     RESUNIT_INCH,
     100,
     50,
     {"-w", "2", "-p", "a4"},
     "[0.0000 0.0000 595.0000 842.0000] "},
    {"WidthAfterPaper",
     RESUNIT_INCH,
     100,
     50,
     {"-p", "a4", "-w", "2"},
     "[0.0000 0.0000 144.0000 842.0000] "},
    /* See issue #1319.  A width of zero
     * is accepted, and gives a page of no width. */
    {"ZeroWidth",
     RESUNIT_INCH,
     100,
     50,
     {"-w", "0"},
     "[0.0000 0.0000 0.0000 792.0000] "},
    /* See issue #1319.  Negative sizes
     * are accepted. */
    {"NegativeWidth",
     RESUNIT_INCH,
     100,
     50,
     {"-w", "-1"},
     "[0.0000 0.0000 -72.0000 792.0000] "},
    {"FillPage",
     RESUNIT_INCH,
     100,
     50,
     {"-F"},
     "[0.0000 0.0000 612.0000 306.0000] "},
    {"FillTallerPage",
     RESUNIT_INCH,
     100,
     50,
     {"-F", "-w", "20", "-l", "1"},
     "[0.0000 0.0000 1440.0000 72.0000] "},
};

std::vector<std::string> optionList(const std::array<const char *, 6> &options)
{
    std::vector<std::string> list;
    for (const char *option : options)
    {
        if (option != nullptr)
        {
            list.emplace_back(option);
        }
    }
    return list;
}

class Tiff2PdfResolution : public testing::TestWithParam<Resolution>
{
};

TEST_P(Tiff2PdfResolution, PageSize)
{
    const Resolution &r = GetParam();
    tifftest::ScratchFiles scratch;
    Img image;
    image.width = 100;
    image.length = 50;
    const Conversion out =
        convertImage(scratch, std::string("tool_tiff2pdf_res_") + r.name, image,
                     optionList(r.options),
                     [&r](TIFF *tif)
                     {
                         if (r.unit != 0)
                         {
                             TIFFSetField(tif, TIFFTAG_RESOLUTIONUNIT, r.unit);
                         }
                         if (r.xres > 0)
                         {
                             TIFFSetField(tif, TIFFTAG_XRESOLUTION,
                                          static_cast<double>(r.xres));
                             TIFFSetField(tif, TIFFTAG_YRESOLUTION,
                                          static_cast<double>(r.yres));
                         }
                     });
    ASSERT_EQ(out.result.exitCode, 0) << out.result.errors;
    EXPECT_EQ(mediaBoxes(out.pdf), std::vector<std::string>{r.mediaBox});
}

INSTANTIATE_TEST_SUITE_P(Cases, Tiff2PdfResolution,
                         testing::ValuesIn(kResolutions),
                         [](const testing::TestParamInfo<Resolution> &info)
                         { return std::string(info.param.name); });

} // namespace
