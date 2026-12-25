/*
 * Command-line tests of tiff2pdf: the image classes, their color spaces
 * and samples.
 */

#include "tool_tiff2pdf_jpeg.h"

using namespace tiff2pdftool;

namespace
{

/* The /ColorSpace of the first image XObject, with runs of white space
 * collapsed to one space. */
std::string colorSpaceOf(const std::string &pdf)
{
    const size_t at = pdf.find("/ColorSpace ");
    if (at == std::string::npos)
    {
        return "(absent)";
    }
    size_t end = pdf.find(" >>\nstream", at);
    for (const char *next : {"/Interpolate", "/Decode [", "/Filter"})
    {
        end = std::min(end, pdf.find(next, at));
    }
    std::string text;
    for (size_t i = at + 12; i < end && i < pdf.size(); i++)
    {
        if (std::isspace(static_cast<unsigned char>(pdf[i])))
        {
            if (!text.empty() && text.back() != ' ')
            {
                text += ' ';
            }
        }
        else
        {
            text += pdf[i];
        }
    }
    while (!text.empty() && text.back() == ' ')
    {
        text.pop_back();
    }
    return text;
}

/* One row of the image-class matrix. */
struct ImageClass
{
    std::string name;
    Img image;
    uint16_t extraSample; /* 0xffff for no ExtraSamples tag */
    const char *colorSpace;
    Convert conversion;
    const char *decode;    /* "" for no /Decode array */
    const char *warning;   /* "" for a quiet run */
    const char *jpegError; /* "" if -j succeeds */
    int colorTransform;    /* of the -j output */
    int bitsPerComponent;
};

void PrintTo(const ImageClass &image, std::ostream *os) { *os << image.name; }

constexpr uint16_t kNoExtra = 0xffff;

ImageClass imageClass(const std::string &name, uint16_t photometric,
                      uint16_t bps, uint16_t spp, const char *colorSpace)
{
    Img image;
    image.photometric = photometric;
    image.bps = bps;
    image.spp = spp;
    return {name, image, kNoExtra, colorSpace, Convert::None,
            "",   "",    "",       1,          bps};
}

const char *const kD50Lab127 =
    "[/Lab << /WhitePoint [0.9643 1.0000 0.8251] /Range [-127 127 -127 127] "
    ">>]";

const char *const kD50LabIcc =
    "[/Lab << /WhitePoint [0.9643 1.0000 0.8251] /Range [0 255 0 255] >>]";

const char *const kD50LabItu =
    "[/Lab << /WhitePoint [0.9643 1.0000 0.8251] /Range [-85 85 -75 124] >>]";

std::vector<ImageClass> imageClasses()
{
    std::vector<ImageClass> classes;
    auto add = [&classes](const ImageClass &c) { classes.push_back(c); };

    ImageClass c = imageClass("BilevelMinIsWhite", PHOTOMETRIC_MINISWHITE, 1, 1,
                              "/DeviceGray");
    add(c);
    c = imageClass("BilevelMinIsBlack", PHOTOMETRIC_MINISBLACK, 1, 1,
                   "/DeviceGray");
    add(c);
    c = imageClass("Grey2", PHOTOMETRIC_MINISBLACK, 2, 1, "/DeviceGray");
    c.jpegError = "BitsPerSample 2 not allowed for JPEG";
    add(c);
    c = imageClass("Grey4", PHOTOMETRIC_MINISBLACK, 4, 1, "/DeviceGray");
    c.jpegError = "BitsPerSample 4 not allowed for JPEG";
    add(c);
    c = imageClass("Grey8", PHOTOMETRIC_MINISBLACK, 8, 1, "/DeviceGray");
    add(c);
    c = imageClass("Grey8MinIsWhite", PHOTOMETRIC_MINISWHITE, 8, 1,
                   "/DeviceGray");
    c.decode = "/Decode [ 1 0 ]";
    add(c);
    c = imageClass("Palette4", PHOTOMETRIC_PALETTE, 4, 1,
                   "[ /Indexed /DeviceRGB 15 7 0 R ]");
    /* See issue #1319.  A 4-bit palette
     * is not expanded to RGB for -j, which then fails. */
    c.jpegError = "sample_count * component_count > t2p->tiff_datasize";
    add(c);
    c = imageClass("Palette8", PHOTOMETRIC_PALETTE, 8, 1,
                   "[ /Indexed /DeviceRGB 255 7 0 R ]");
    add(c);
    c = imageClass("Rgb", PHOTOMETRIC_RGB, 8, 3, "/DeviceRGB");
    add(c);
    /* See issue #1319.  Premultiplied
     * (associated) colours should be composited over white by adding
     * 255 - alpha, but the alpha is dropped instead, and the addition is
     * applied to unassociated colours, where it overflows. */
    c = imageClass("RgbaAssociated", PHOTOMETRIC_RGB, 8, 4, "/DeviceRGB");
    c.extraSample = EXTRASAMPLE_ASSOCALPHA;
    c.conversion = Convert::DropAlpha;
    /* See issue #1319.  The converted
     * data is encoded as four samples, which libjpeg refuses. */
    c.jpegError = "Bogus input colorspace";
    add(c);
    c = imageClass("RgbaUnassociated", PHOTOMETRIC_RGB, 8, 4, "/DeviceRGB");
    c.extraSample = EXTRASAMPLE_UNASSALPHA;
    c.conversion = Convert::AddInverseAlpha;
    c.jpegError = "Bogus input colorspace";
    add(c);
    /* See issue #1319.  All four samples
     * are written as the data of a three-component DeviceRGB image. */
    c = imageClass("RgbaUnspecified", PHOTOMETRIC_RGB, 8, 4, "/DeviceRGB");
    c.extraSample = EXTRASAMPLE_UNSPECIFIED;
    c.warning = "assuming RGBA";
    c.jpegError = "Error writing encoded strip";
    add(c);
    c = imageClass("RgbFourSamples", PHOTOMETRIC_RGB, 8, 4, "/DeviceCMYK");
    c.decode = "/Decode [ 1 0 1 0 1 0 1 0 ]";
    c.warning = "assuming inverse CMYK";
    c.colorTransform = 0;
    add(c);
    c = imageClass("Cmyk", PHOTOMETRIC_SEPARATED, 8, 4, "/DeviceCMYK");
    c.colorTransform = 0;
    add(c);
    c = imageClass("CieLab", PHOTOMETRIC_CIELAB, 8, 3, kD50Lab127);
    c.conversion = Convert::FlipLabSigns;
    add(c);
    c = imageClass("IccLab", PHOTOMETRIC_ICCLAB, 8, 3, kD50LabIcc);
    add(c);
    c = imageClass("ItuLab", PHOTOMETRIC_ITULAB, 8, 3, kD50LabItu);
    c.conversion = Convert::FlipLabSigns;
    add(c);
    c = imageClass("RgbSeparate", PHOTOMETRIC_RGB, 8, 3, "/DeviceRGB");
    c.image.planar = PLANARCONFIG_SEPARATE;
    add(c);
    c = imageClass("CmykSeparate", PHOTOMETRIC_SEPARATED, 8, 4, "/DeviceCMYK");
    c.image.planar = PLANARCONFIG_SEPARATE;
    c.colorTransform = 0;
    add(c);
    /* See issue #1319.  Separate planes
     * are only interleaved: the Lab sign conversion and the alpha removal
     * are replaced rather than combined with the interleaving. */
    c = imageClass("CieLabSeparate", PHOTOMETRIC_CIELAB, 8, 3, kD50Lab127);
    c.image.planar = PLANARCONFIG_SEPARATE;
    add(c);
    c = imageClass("RgbaSeparate", PHOTOMETRIC_RGB, 8, 4, "/DeviceRGB");
    c.image.planar = PLANARCONFIG_SEPARATE;
    c.extraSample = EXTRASAMPLE_ASSOCALPHA;
    add(c);
    return classes;
}

enum class Mode
{
    Plain,
    Uncompressed, /* -d -n */
    Jpeg,         /* -j */
    Zip           /* -z */
};

class Tiff2PdfImageClass
    : public testing::TestWithParam<std::tuple<ImageClass, Mode>>
{
};

/* The frame header of a JPEG stream. */
struct JpegFrame
{
    uint32_t width;
    uint32_t height;
    uint16_t precision;
    uint16_t components;
    uint16_t horizontal; /* sampling factors of the first component */
    uint16_t vertical;
};

std::optional<JpegFrame> jpegFrame(const std::string &stream)
{
    const auto byte = [&stream](size_t i)
    { return static_cast<unsigned>(static_cast<unsigned char>(stream[i])); };
    for (size_t i = 2; i + 11 < stream.size() && byte(i) == 0xff;)
    {
        const unsigned marker = byte(i + 1);
        if (marker == 0xc0 || marker == 0xc1)
        {
            return JpegFrame{byte(i + 7) << 8 | byte(i + 8),
                             byte(i + 5) << 8 | byte(i + 6),
                             static_cast<uint16_t>(byte(i + 4)),
                             static_cast<uint16_t>(byte(i + 9)),
                             static_cast<uint16_t>(byte(i + 11) >> 4),
                             static_cast<uint16_t>(byte(i + 11) & 0x0f)};
        }
        if (marker == 0xda)
        {
            break;
        }
        i += 2 + (byte(i + 2) << 8 | byte(i + 3));
    }
    return std::nullopt;
}

/* The samples of the JPEG stream @p stream, with frame header @p frame, as
 * a DCTDecode filter gives them: three components are converted from YCbCr,
 * the others are not transformed.  The stream is read back as the one strip
 * of a TIFF written to @p path. */
std::optional<std::string> decodeJpegStream(const std::string &path,
                                            const std::string &stream,
                                            const JpegFrame &frame)
{
    TIFF *tif = TIFFOpen(path.c_str(), "w");
    if (tif == nullptr)
    {
        return std::nullopt;
    }
    const bool ycbcr = frame.components == 3;
    TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, frame.width);
    TIFFSetField(tif, TIFFTAG_IMAGELENGTH, frame.height);
    TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, 8);
    TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, frame.components);
    TIFFSetField(tif, TIFFTAG_PHOTOMETRIC,
                 ycbcr                   ? PHOTOMETRIC_YCBCR
                 : frame.components == 4 ? PHOTOMETRIC_SEPARATED
                                         : PHOTOMETRIC_MINISBLACK);
    TIFFSetField(tif, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG);
    TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, frame.height);
    TIFFSetField(tif, TIFFTAG_COMPRESSION, COMPRESSION_JPEG);
    if (ycbcr)
    {
        TIFFSetField(tif, TIFFTAG_YCBCRSUBSAMPLING, frame.horizontal,
                     frame.vertical);
    }
    std::string raw = stream;
    const bool written =
        TIFFWriteRawStrip(tif, 0, raw.data(),
                          static_cast<tmsize_t>(raw.size())) >= 0;
    TIFFClose(tif);
    tif = written ? TIFFOpen(path.c_str(), "r") : nullptr;
    if (tif == nullptr)
    {
        return std::nullopt;
    }
    if (ycbcr)
    {
        TIFFSetField(tif, TIFFTAG_JPEGCOLORMODE, JPEGCOLORMODE_RGB);
    }
    std::string samples(static_cast<size_t>(frame.width) * frame.height *
                            frame.components,
                        '\0');
    const tmsize_t read = TIFFReadEncodedStrip(
        tif, 0, samples.data(), static_cast<tmsize_t>(samples.size()));
    TIFFClose(tif);
    if (read != static_cast<tmsize_t>(samples.size()))
    {
        return std::nullopt;
    }
    return samples;
}

/* The largest difference between two bytes of @p a and @p b, or 256 if their
 * sizes differ. */
int largestDifference(const std::string &a, const std::string &b)
{
    if (a.size() != b.size())
    {
        return 256;
    }
    int largest = 0;
    for (size_t i = 0; i < a.size(); i++)
    {
        const int difference =
            static_cast<int>(static_cast<unsigned char>(a[i])) -
            static_cast<int>(static_cast<unsigned char>(b[i]));
        largest = std::max(largest, std::abs(difference));
    }
    return largest;
}

TEST_P(Tiff2PdfImageClass, ConvertsWithItsColorSpaceAndSamples)
{
    const ImageClass &c = std::get<0>(GetParam());
    const Mode mode = std::get<1>(GetParam());
    if (c.image.bps == 1)
    {
        SKIP_WITHOUT_CODEC(COMPRESSION_CCITTFAX4, "CCITT");
    }
    if (mode == Mode::Jpeg)
    {
        SKIP_WITHOUT_CODEC(COMPRESSION_JPEG, "JPEG");
    }
    if (mode == Mode::Zip)
    {
        SKIP_WITHOUT_CODEC(COMPRESSION_ADOBE_DEFLATE, "Deflate");
    }
    const bool bilevel = c.image.bps == 1;
    std::vector<std::string> options;
    if (mode == Mode::Uncompressed)
    {
        options = {"-d", "-n"};
    }
    else if (mode == Mode::Jpeg)
    {
        options = {"-j"};
        if (c.image.planar == PLANARCONFIG_SEPARATE)
        {
            /* Separate planes give one grey stream of interleaved samples
             * (below), which only the best quality keeps close enough to
             * tell their order. */
            options.insert(options.end(), {"-q", "100"});
        }
    }
    else if (mode == Mode::Zip)
    {
        options = {"-z"};
    }

    tifftest::ScratchFiles scratch;
    Img image = c.image;
    /* JPEG is lossy, so its input is smooth; -j refuses the other depths. */
    image.smooth = mode == Mode::Jpeg && image.bps == 8;
    const TagSetup setup = [&c](TIFF *tif)
    {
        if (c.image.photometric == PHOTOMETRIC_PALETTE)
        {
            setColorMap(tif, c.image.bps, 257);
        }
        if (c.extraSample != kNoExtra)
        {
            const uint16_t extra = c.extraSample;
            TIFFSetField(tif, TIFFTAG_EXTRASAMPLES, 1, &extra);
        }
    };
    const Conversion out = convertImage(
        scratch, "tool_tiff2pdf_class_" + c.name, image, options, setup);

    if (mode == Mode::Jpeg && !bilevel && c.jpegError[0] != '\0')
    {
        EXPECT_EQ(out.result.exitCode, 1) << out.result.errors;
        EXPECT_TRUE(tifftest::contains(out.result.errors, c.jpegError))
            << out.result.errors;
        return;
    }
    ASSERT_EQ(out.result.exitCode, 0) << out.result.errors;
    if (c.warning[0] == '\0')
    {
        EXPECT_EQ(out.result.errors, "");
    }
    else
    {
        EXPECT_TRUE(tifftest::contains(out.result.errors, c.warning))
            << out.result.errors;
    }
    if (mode == Mode::Jpeg && c.image.photometric == PHOTOMETRIC_PALETTE)
    {
        /* The palette is expanded to RGB. */
        EXPECT_EQ(colorSpaceOf(out.pdf), "/DeviceRGB");
    }
    else
    {
        EXPECT_EQ(colorSpaceOf(out.pdf), c.colorSpace);
    }
    if (c.decode[0] == '\0')
    {
        EXPECT_FALSE(tifftest::contains(out.pdf, "/Decode ["));
    }
    else
    {
        EXPECT_TRUE(tifftest::contains(out.pdf, c.decode));
    }

    EXPECT_EQ(pdfValue(out.pdf, "\n/Width "), std::to_string(image.width));
    EXPECT_EQ(pdfValue(out.pdf, "\n/Height "), std::to_string(image.length));
    EXPECT_EQ(pdfValue(out.pdf, "\n/BitsPerComponent "),
              std::to_string(c.bitsPerComponent));

    const std::vector<std::string> streams = imageData(out.pdf);
    ASSERT_EQ(streams.size(), 1u);
    const std::string expected =
        asString(converted(patternSamples(image), c.conversion));
    if (bilevel)
    {
        /* Bilevel images are always written as Group 4, whatever the
         * compression options say. */
        EXPECT_TRUE(tifftest::contains(out.pdf, "/Filter /CCITTFaxDecode "));
        EXPECT_EQ(tifftest::contains(out.pdf, "/BlackIs1 true"),
                  c.image.photometric == PHOTOMETRIC_MINISBLACK);
        EXPECT_TRUE(g4Holds(scratch, "tool_tiff2pdf_class_" + c.name,
                            streams[0], c.image, patternSamples(c.image)));
    }
    else if (mode == Mode::Jpeg)
    {
        EXPECT_TRUE(tifftest::contains(out.pdf, "/Filter /DCTDecode "));
        EXPECT_EQ(pdfValue(out.pdf, "/DecodeParms << /ColorTransform "),
                  std::to_string(c.colorTransform) + " >>");
        std::string samples = expected;
        if (image.photometric == PHOTOMETRIC_PALETTE)
        {
            const std::string table = paletteTable(image.bps);
            samples.clear();
            for (const char index : expected)
            {
                samples += table.substr(
                    size_t{3} * static_cast<unsigned char>(index), 3);
            }
        }
        /* See issue #1319.  With separate
         * planes the JPEG stream has one component, and holds as many of
         * the interleaved samples as one plane does.  The rest are lost,
         * the colour space still has three or four components, and the run
         * succeeds. */
        if (image.planar == PLANARCONFIG_SEPARATE)
        {
            samples.resize(static_cast<size_t>(image.width) * image.length);
        }
        const std::optional<JpegFrame> frame = jpegFrame(streams[0]);
        ASSERT_TRUE(frame.has_value());
        EXPECT_EQ(frame->width, image.width);
        EXPECT_EQ(frame->height, image.length);
        EXPECT_EQ(frame->precision, c.bitsPerComponent);
        EXPECT_EQ(frame->components,
                  samples.size() / image.width / image.length);
        const std::optional<std::string> decoded = decodeJpegStream(
            scratch.add("tool_tiff2pdf_class_" + c.name + "-j.tiff"),
            streams[0], *frame);
        ASSERT_TRUE(decoded.has_value());
        /* The default quality, with the chroma of YCbCr halved in both
         * directions (and the best quality for separate planes), moves a sample
         * of these gradients by at most 6 here, and JPEG libraries differ.  A
         * swapped channel is 20 steps out, and an unconverted sign 128. */
        EXPECT_LE(largestDifference(*decoded, samples), 10);
    }
    else if (mode == Mode::Zip)
    {
        EXPECT_EQ(out.pdf.rfind("%PDF-1.2", 0), 0u);
        EXPECT_TRUE(tifftest::contains(out.pdf, "/Filter /FlateDecode "));
        const std::string wrapper =
            scratch.add("tool_tiff2pdf_class_" + c.name + "-w.tiff");
        const std::optional<std::string> inflated = inflatePdfStream(
            wrapper, streams[0], static_cast<uint32_t>(expected.size()));
        ASSERT_TRUE(inflated.has_value());
        EXPECT_EQ(*inflated, expected);
    }
    else
    {
        EXPECT_FALSE(tifftest::contains(out.pdf, "/Filter"));
        EXPECT_EQ(streams[0], expected);
    }
    if (c.image.photometric == PHOTOMETRIC_PALETTE && mode != Mode::Jpeg)
    {
        EXPECT_EQ(streamAfter(out.pdf, "7 0 obj"), paletteTable(c.image.bps));
    }
}

std::string imageClassTestName(
    const testing::TestParamInfo<std::tuple<ImageClass, Mode>> &info)
{
    static const char *const modes[] = {"Plain", "Uncompressed", "Jpeg", "Zip"};
    return std::get<0>(info.param).name + "_" +
           modes[static_cast<int>(std::get<1>(info.param))];
}

INSTANTIATE_TEST_SUITE_P(
    Classes, Tiff2PdfImageClass,
    testing::Combine(testing::ValuesIn(imageClasses()),
                     testing::Values(Mode::Plain, Mode::Uncompressed,
                                     Mode::Jpeg, Mode::Zip)),
    imageClassTestName);

/* A palette with 8-bit values is used unscaled, with a warning naming the
 * input file. */
TEST(Tiff2PdfImageKind, EightBitColorMapIsAssumed)
{
    tifftest::ScratchFiles scratch;
    Img image;
    image.photometric = PHOTOMETRIC_PALETTE;
    const Conversion out =
        convertImage(scratch, "tool_tiff2pdf_cm8", image, {},
                     [](TIFF *tif) { setColorMap(tif, 8, 1); });
    ASSERT_EQ(out.result.exitCode, 0) << out.result.errors;
    EXPECT_TRUE(tifftest::contains(
        out.result.errors,
        "tool_tiff2pdf_cm8.tiff: Warning, Assuming 8-bit colormap"))
        << out.result.errors;
    EXPECT_EQ(streamAfter(out.pdf, "7 0 obj"), paletteTable(8));
}

/* An RGB image with one sample per pixel is palette colour if Indexed is
 * set. */
TEST(Tiff2PdfImageKind, IndexedRgbIsPaletteColor)
{
    tifftest::ScratchFiles scratch;
    Img image;
    image.photometric = PHOTOMETRIC_RGB;
    const Conversion out =
        convertImage(scratch, "tool_tiff2pdf_indexed", image, {},
                     [](TIFF *tif)
                     {
                         TIFFSetField(tif, TIFFTAG_INDEXED, 1);
                         setColorMap(tif, 8, 257);
                     });
    ASSERT_EQ(out.result.exitCode, 0) << out.result.errors;
    EXPECT_EQ(colorSpaceOf(out.pdf), "[ /Indexed /DeviceRGB 255 7 0 R ]");
    EXPECT_EQ(streamAfter(out.pdf, "7 0 obj"), paletteTable(8));
}

/* YCbCr with one sample per pixel is treated as greyscale.  libtiff only
 * opens such a file with separate planes. */
TEST(Tiff2PdfImageKind, OneSampleYcbcrIsGrey)
{
    tifftest::ScratchFiles scratch;
    Img image;
    image.photometric = PHOTOMETRIC_YCBCR;
    image.planar = PLANARCONFIG_SEPARATE;
    const Conversion out =
        convertImage(scratch, "tool_tiff2pdf_ycc1", image, {"-n", "-d"});
    ASSERT_EQ(out.result.exitCode, 0) << out.result.errors;
    EXPECT_EQ(colorSpaceOf(out.pdf), "/DeviceGray");
}

testing::AssertionResult near4(const std::vector<double> &actual,
                               const std::vector<double> &expected)
{
    if (actual.size() != expected.size())
    {
        return testing::AssertionFailure()
               << actual.size() << " numbers instead of " << expected.size();
    }
    for (size_t i = 0; i < actual.size(); i++)
    {
        if (std::abs(actual[i] - expected[i]) > 0.0002)
        {
            return testing::AssertionFailure()
                   << "number " << i << " is " << actual[i] << ", not "
                   << expected[i];
        }
    }
    return testing::AssertionSuccess();
}

const float kD65[2] = {0.3127F, 0.3290F};

const float kSrgbPrimaries[6] = {0.64F, 0.33F, 0.30F, 0.60F, 0.15F, 0.06F};

TEST(Tiff2PdfColour, WhitePointMakesGreyCalGray)
{
    tifftest::ScratchFiles scratch;
    const Conversion out =
        convertImage(scratch, "tool_tiff2pdf_calgray", Img(), {}, [](TIFF *tif)
                     { TIFFSetField(tif, TIFFTAG_WHITEPOINT, kD65); });
    ASSERT_EQ(out.result.exitCode, 0) << out.result.errors;
    EXPECT_EQ(out.result.errors, "");
    EXPECT_EQ(colorSpaceOf(out.pdf).rfind("[/CalGray << /WhitePoint [", 0), 0u)
        << colorSpaceOf(out.pdf);
    EXPECT_TRUE(near4(pdfNumbers(pdfValue(out.pdf, "/WhitePoint ")),
                      {0.9505, 1.0, 1.0891}));
    EXPECT_EQ(pdfValue(out.pdf, "/Gamma "), "2.2 ");
}

TEST(Tiff2PdfColour, ChromaticitiesMakeRgbCalRgb)
{
    tifftest::ScratchFiles scratch;
    const Conversion out = convertImage(
        scratch, "tool_tiff2pdf_calrgb", rgbImage(), {},
        [](TIFF *tif)
        {
            TIFFSetField(tif, TIFFTAG_WHITEPOINT, kD65);
            TIFFSetField(tif, TIFFTAG_PRIMARYCHROMATICITIES, kSrgbPrimaries);
        });
    ASSERT_EQ(out.result.exitCode, 0) << out.result.errors;
    EXPECT_EQ(out.result.errors, "");
    EXPECT_EQ(colorSpaceOf(out.pdf).rfind("[/CalRGB << /WhitePoint [", 0), 0u)
        << colorSpaceOf(out.pdf);
    EXPECT_TRUE(near4(pdfNumbers(pdfValue(out.pdf, "/WhitePoint ")),
                      {0.9505, 1.0, 1.0891}));
    EXPECT_TRUE(near4(pdfNumbers(pdfValue(out.pdf, "/Matrix ")),
                      {0.4124, 0.2126, 0.0193, 0.3576, 0.7152, 0.1192, 0.1805,
                       0.0722, 0.9505}));
    EXPECT_EQ(pdfValue(out.pdf, "/Gamma "), "[2.2 2.2 2.2] ");
}

/* See issue #1319.  With only one of the
 * WhitePoint and PrimaryChromaticities tags the other is taken as zero, and
 * the CalRGB numbers are divisions by zero.
 *
 * Disabled because such a division by zero in floating point is undefined
 * behaviour, which CI's sanitizer job traps.  To reproduce it, run
 * "tiff2pdf -o out.pdf in.tif" on an RGB file with a WhitePoint tag and no
 * PrimaryChromaticities: without a sanitizer the tool exits 0 and writes
 * "nan" in the CalRGB /Matrix.  Re-enable this test, with the expectation
 * corrected, when the tool is fixed. */
TEST(Tiff2PdfColour, DISABLED_WhitePointAloneOnRgbIsNotANumber)
{
    tifftest::ScratchFiles scratch;
    const Conversion out = convertImage(
        scratch, "tool_tiff2pdf_wponly", rgbImage(), {},
        [](TIFF *tif) { TIFFSetField(tif, TIFFTAG_WHITEPOINT, kD65); });
    ASSERT_EQ(out.result.exitCode, 0) << out.result.errors;
    EXPECT_TRUE(tifftest::contains(pdfValue(out.pdf, "/Matrix "), "nan"))
        << pdfValue(out.pdf, "/Matrix ");
}

/* WhitePoint also sets the white point of Lab images. */
TEST(Tiff2PdfColour, WhitePointOfLab)
{
    tifftest::ScratchFiles scratch;
    Img image;
    image.photometric = PHOTOMETRIC_ICCLAB;
    image.spp = 3;
    const Conversion out =
        convertImage(scratch, "tool_tiff2pdf_labwp", image, {}, [](TIFF *tif)
                     { TIFFSetField(tif, TIFFTAG_WHITEPOINT, kD65); });
    ASSERT_EQ(out.result.exitCode, 0) << out.result.errors;
    EXPECT_TRUE(near4(pdfNumbers(pdfValue(out.pdf, "/WhitePoint ")),
                      {0.9505, 1.0, 1.0891}));
}

/* A transfer curve of 1 << bps entries, different for each @p seed. */
std::vector<uint16_t> transferCurve(uint16_t bps, unsigned seed)
{
    std::vector<uint16_t> curve(static_cast<size_t>(1) << bps);
    for (size_t i = 0; i < curve.size(); i++)
    {
        curve[i] = static_cast<uint16_t>(i * 257 + seed);
    }
    return curve;
}

/* The curve as tiff2pdf writes it: in the byte order of the host, although
 * PDF samples of more than 8 bits are big-endian.
 * See issue #1319. */
std::string curveBytes(const std::vector<uint16_t> &curve)
{
    return std::string(reinterpret_cast<const char *>(curve.data()),
                       curve.size() * sizeof(uint16_t));
}

TEST(Tiff2PdfColour, OneTransferCurve)
{
    tifftest::ScratchFiles scratch;
    const std::vector<uint16_t> curve = transferCurve(8, 1);
    const Conversion out = convertImage(
        scratch, "tool_tiff2pdf_tf1", Img(), {}, [&curve](TIFF *tif)
        { TIFFSetField(tif, TIFFTAG_TRANSFERFUNCTION, curve.data()); });
    ASSERT_EQ(out.result.exitCode, 0) << out.result.errors;
    EXPECT_EQ(out.result.errors, "");
    EXPECT_EQ(out.pdf.rfind("%PDF-1.2", 0), 0u);
    EXPECT_EQ(pdfValue(out.pdf, "/TR "), "8 0 R  >> ");
    EXPECT_EQ(pdfValue(out.pdf, "/ExtGState <<"), "/GS1 7 0 R >> ");
    EXPECT_EQ(pdfValue(out.pdf, "/FunctionType "), "0 ");
    EXPECT_EQ(pdfValue(out.pdf, "/Size ["), "256] ");
    EXPECT_EQ(pdfValue(out.pdf, "/BitsPerSample "), "16 ");
    EXPECT_EQ(streamAfter(out.pdf, "8 0 obj"), curveBytes(curve));
    const std::vector<std::string> placements = pagePlacements(out.pdf);
    ASSERT_EQ(placements.size(), 1u);
    EXPECT_EQ(placements[0].rfind("q /GS1 gs  ", 0), 0u) << placements[0];
}

/* The size of the function follows BitsPerSample. */
TEST(Tiff2PdfColour, FourBitTransferCurve)
{
    tifftest::ScratchFiles scratch;
    Img image;
    image.bps = 4;
    const std::vector<uint16_t> curve = transferCurve(4, 2);
    const Conversion out = convertImage(
        scratch, "tool_tiff2pdf_tf4", image, {}, [&curve](TIFF *tif)
        { TIFFSetField(tif, TIFFTAG_TRANSFERFUNCTION, curve.data()); });
    ASSERT_EQ(out.result.exitCode, 0) << out.result.errors;
    EXPECT_EQ(pdfValue(out.pdf, "/Size ["), "16] ");
    EXPECT_EQ(streamAfter(out.pdf, "8 0 obj"), curveBytes(curve));
}

TEST(Tiff2PdfColour, ThreeTransferCurves)
{
    tifftest::ScratchFiles scratch;
    const std::vector<uint16_t> r = transferCurve(8, 1);
    const std::vector<uint16_t> g = transferCurve(8, 2);
    const std::vector<uint16_t> b = transferCurve(8, 3);
    Img image = rgbImage();
    image.tileWidth = 16;
    image.tileLength = 16;
    const Conversion out =
        convertImage(scratch, "tool_tiff2pdf_tf3", image, {},
                     [&](TIFF *tif)
                     {
                         TIFFSetField(tif, TIFFTAG_TRANSFERFUNCTION, r.data(),
                                      g.data(), b.data());
                     });
    ASSERT_EQ(out.result.exitCode, 0) << out.result.errors;
    EXPECT_EQ(out.pdf.rfind("%PDF-1.2", 0), 0u);
    EXPECT_EQ(pdfValue(out.pdf, "/TR "),
              "[ 8 0 R 9 0 R 10 0 R /Identity ]  >> ");
    EXPECT_EQ(streamAfter(out.pdf, "8 0 obj"), curveBytes(r));
    EXPECT_EQ(streamAfter(out.pdf, "9 0 obj"), curveBytes(g));
    EXPECT_EQ(streamAfter(out.pdf, "10 0 obj"), curveBytes(b));
    const std::vector<std::string> placements = pagePlacements(out.pdf);
    ASSERT_EQ(placements.size(), 1u);
    EXPECT_EQ(placements[0].rfind("q /GS1 gs  ", 0), 0u) << placements[0];
}

/* All pages must have the same number of curves. */
TEST(Tiff2PdfColour, DifferentTransferFunctionsBetweenPagesFail)
{
    tifftest::ScratchFiles scratch;
    const std::string in = scratch.add("tool_tiff2pdf_tfmix.tiff");
    const std::vector<uint16_t> curve = transferCurve(8, 1);
    ASSERT_TRUE(writePages(
        in, {{Img(), [&curve](TIFF *tif)
              { TIFFSetField(tif, TIFFTAG_TRANSFERFUNCTION, curve.data()); }},
             {Img(), TagSetup()}}));
    const Conversion out = convert(scratch, "tool_tiff2pdf_tfmix", {}, in);
    EXPECT_EQ(out.result.exitCode, 1);
    EXPECT_TRUE(tifftest::contains(out.result.errors,
                                   "Different transfer function on page 1"))
        << out.result.errors;
}

/* An ICC profile becomes an ICCBased colour space with the device space as
 * the alternative, in a stream object holding the profile. */
void checkIcc(const std::string &name, const Img &image,
              const std::string &alternate)
{
    tifftest::ScratchFiles scratch;
    std::vector<uint8_t> profile(131);
    for (size_t i = 0; i < profile.size(); i++)
    {
        profile[i] = static_cast<uint8_t>(i * 3 + 1);
    }
    const Conversion out = convertImage(
        scratch, "tool_tiff2pdf_icc_" + name, image, {},
        [&profile](TIFF *tif)
        {
            TIFFSetField(tif, TIFFTAG_ICCPROFILE,
                         static_cast<uint32_t>(profile.size()), profile.data());
        });
    ASSERT_EQ(out.result.exitCode, 0) << out.result.errors;
    EXPECT_EQ(out.pdf.rfind("%PDF-1.3", 0), 0u);
    EXPECT_EQ(colorSpaceOf(out.pdf), "[/ICCBased 7 0 R]");
    EXPECT_EQ(pdfValue(out.pdf, "/N "), std::to_string(image.spp) + " ");
    EXPECT_EQ(pdfValue(out.pdf, "/Alternate "), alternate + " ");
    EXPECT_EQ(streamAfter(out.pdf, "/Alternate "), asString(profile));
}

TEST(Tiff2PdfColour, IccProfileOnGrey)
{
    checkIcc("grey", Img(), "/DeviceGray");
}

TEST(Tiff2PdfColour, IccProfileOnRgb)
{
    checkIcc("rgb", rgbImage(), "/DeviceRGB");
}

TEST(Tiff2PdfColour, IccProfileOnCmyk)
{
    Img image;
    image.photometric = PHOTOMETRIC_SEPARATED;
    image.spp = 4;
    checkIcc("cmyk", image, "/DeviceCMYK");
}

} // namespace
