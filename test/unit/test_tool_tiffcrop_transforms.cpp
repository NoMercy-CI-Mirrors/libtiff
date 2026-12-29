/*
 * Black-box tests of the sample data which tiffcrop transforms: for each
 * depth, with 1, 3 and 4 samples a pixel, each rotation (-R) and mirror (-F)
 * of a whole image, and a rotation with a mirror of a composite of regions and
 * of regions written as images of their own.  Inversion (-I) is for one sample
 * of 1, 2, 4, 8, 16 or 32 bits; the other depths are refused.  The expected
 * images are made from the input with tool_samples.h, in the documented order:
 * cropping, inversion, mirroring, rotation.
 */

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "tiffio.h"
#include "tool_tiffcrop.h"

using tiffcropinputs::noise;
using tiffcroptool::converted;
using tiffcroptool::Depth;
using tiffcroptool::Files;
using tiffcroptool::imagesOf;
using tiffcroptool::joined;
using tiffcroptool::said;
using tiffcroptool::tiffcrop;
using toolsamples::ByteOrder;
using toolsamples::crop;
using toolsamples::invert;
using toolsamples::mirrorHorizontally;
using toolsamples::mirrorVertically;
using toolsamples::Raster;
using toolsamples::rotate;

namespace
{

class TransformFiles : public testing::TestWithParam<Depth>
{
  protected:
    Files files;
    const std::string out = files.other("out.tif");

    Raster source() const
    {
        return noise(35, 19, GetParam().samples, GetParam().bits);
    }

    /* @p image as tiffcrop leaves it after a rotation, or a mirroring from
     * left to right.  Of 7 bits and one sample it uses the routines which have
     * 16 bits at hand and lose the last byte of a row; the widths here, 35,
     * 19, 13, 11 and 7 pixels, all end rows with more than 8 bits.
     * TODO(maintainer): cite the issue number once filed. */
    Raster turned(const Raster &image) const
    {
        return GetParam().bits == 7 && GetParam().samples == 1
                   ? tiffcroptool::lastByteLost(image)
                   : image;
    }

    /* A file of @p image of the byte order @p order and the photometric
     * interpretation @p photometric. */
    std::string input(const Raster &image, ByteOrder order,
                      uint16_t photometric = 0xFFFF)
    {
        toolsamples::Layout layout;
        layout.order = order;
        layout.rowsPerStrip = 5;
        layout.photometric = photometric;
        return files.image(image, layout);
    }

    /* The images which @p options make of @p image are @p expected. */
    void makes(const Raster &image, const std::vector<std::string> &options,
               const std::vector<Raster> &expected)
    {
        for (const ByteOrder order : tiffcroptool::ordersFor(image.bits))
        {
            std::string trace;
            for (const std::string &option : options)
            {
                trace += option + " ";
            }
            SCOPED_TRACE(trace + (order == ByteOrder::big ? "big-endian" : ""));
            EXPECT_EQ(converted(options, input(image, order), out), "");
            EXPECT_EQ(imagesOf(out), expected);
        }
    }
};

using TiffcropTransforms = TransformFiles;

TEST_P(TiffcropTransforms, RotatesTheImage)
{
    const Raster image = source();
    for (const int degrees : {90, 180, 270})
    {
        makes(image, {"-R", std::to_string(degrees)},
              {turned(rotate(image, degrees))});
    }
}

TEST_P(TiffcropTransforms, MirrorsTheImage)
{
    const Raster image = source();
    makes(image, {"-F", "horiz"}, {turned(mirrorHorizontally(image))});
    makes(image, {"-F", "vert"}, {mirrorVertically(image)});
    makes(image, {"-F", "both"},
          {turned(mirrorHorizontally(mirrorVertically(image)))});
}

/* The selections have their own calls of the mirror and of the rotation. */
TEST_P(TiffcropTransforms, MirrorsAndRotatesAComposite)
{
    const Raster image = source();
    const Raster composite = toolsamples::oneAboveAnother(
        {crop(image, 3, 1, 13, 7), crop(image, 8, 8, 13, 4)});
    makes(image, {"-z", "4,2,16,8:9,9,21,12", "-F", "horiz", "-R", "90"},
          {turned(rotate(turned(mirrorHorizontally(composite)), 90))});
}

TEST_P(TiffcropTransforms, MirrorsAndRotatesDividedRegions)
{
    const Raster image = source();
    makes(image,
          {"-e", "divided", "-z", "4,2,16,8:9,9,21,15", "-F", "vert", "-R",
           "270"},
          {turned(rotate(mirrorVertically(crop(image, 3, 1, 13, 7)), 270)),
           turned(rotate(mirrorVertically(crop(image, 8, 8, 13, 7)), 270))});
}

INSTANTIATE_TEST_SUITE_P(Depths, TiffcropTransforms,
                         testing::ValuesIn(tiffcroptool::allDepths()),
                         tiffcroptool::depthName);

/* The depths which invertImage() takes. */
class TiffcropInversion : public TransformFiles
{
  protected:
    /* The photometric interpretation of each image of the output. */
    std::vector<uint16_t> interpretations() const
    {
        /* No file can carry 0xFFFF here: it stays where no tag is read. */
        std::vector<uint16_t> all(tiffcroptool::images(out), 0xFFFF);
        for (size_t i = 0; i < all.size(); i++)
        {
            const convertertool::Output file(out);
            if (file.tif != nullptr &&
                TIFFSetDirectory(file.tif, static_cast<tdir_t>(i)) == 1)
            {
                TIFFGetField(file.tif, TIFFTAG_PHOTOMETRIC, &all[i]);
            }
        }
        return all;
    }

    /* @p options make @p expected of @p image, whose photometric
     * interpretation is @p from, with the interpretations @p to. */
    void inverts(const Raster &image, uint16_t from,
                 const std::vector<std::string> &options,
                 const std::vector<Raster> &expected,
                 const std::vector<uint16_t> &to)
    {
        for (const ByteOrder order : tiffcroptool::ordersFor(image.bits))
        {
            std::string trace = "from " + std::to_string(from) + ": ";
            for (const std::string &option : options)
            {
                trace += option + " ";
            }
            SCOPED_TRACE(trace + (order == ByteOrder::big ? "big-endian" : ""));
            EXPECT_EQ(converted(options, input(image, order, from), out), "");
            EXPECT_EQ(imagesOf(out), expected);
            EXPECT_EQ(interpretations(), to);
        }
    }
};

constexpr uint16_t kBlack = PHOTOMETRIC_MINISBLACK;
constexpr uint16_t kWhite = PHOTOMETRIC_MINISWHITE;

TEST_P(TiffcropInversion, InvertsTheImage)
{
    const Raster image = source();
    for (const uint16_t from : {kBlack, kWhite})
    {
        const uint16_t other = from == kBlack ? kWhite : kBlack;
        inverts(image, from, {"-I", "data"}, {invert(image)}, {from});
        inverts(image, from, {"-I", "both"}, {invert(image)}, {other});
        inverts(image, from, {"-I", "black"}, {image}, {kBlack});
        inverts(image, from, {"-I", "white"}, {image}, {kWhite});
    }
    inverts(image, kBlack, {"-I", "data", "-F", "horiz", "-R", "90"},
            {rotate(mirrorHorizontally(invert(image)), 90)}, {kBlack});
}

TEST_P(TiffcropInversion, InvertsAComposite)
{
    const Raster image = source();
    const Raster composite = toolsamples::sideBySide({crop(image, 3, 1, 5, 8),
                                                      crop(image, 8, 1, 9, 8),
                                                      crop(image, 0, 1, 3, 8)});
    const std::vector<std::string> regions = {"-E", "left", "-z",
                                              "4,2,8,9:9,2,17,9:1,2,3,9"};
    inverts(image, kBlack, joined(regions, {"-I", "data"}), {invert(composite)},
            {kBlack});
    inverts(image, kBlack, joined(regions, {"-I", "both"}), {invert(composite)},
            {kWhite});
    inverts(image, kBlack, joined(regions, {"-I", "white"}), {composite},
            {kWhite});
}

/* The data of each region is inverted. */
TEST_P(TiffcropInversion, InvertsDividedRegions)
{
    const Raster image = source();
    const std::vector<Raster> pieces = {crop(image, 3, 1, 13, 7),
                                        crop(image, 8, 8, 13, 7)};
    const std::vector<std::string> regions = {"-e", "divided", "-z",
                                              "4,2,16,8:9,9,21,15"};
    inverts(image, kBlack, joined(regions, {"-I", "data"}),
            {invert(pieces[0]), invert(pieces[1])}, {kBlack, kBlack});
    inverts(image, kBlack, joined(regions, {"-I", "white"}), pieces,
            {kWhite, kWhite});
}

/* -I both changes the photometric interpretation once for each region which
 * it inverts, and every image is written with what is left at the end: the
 * interpretation of the input again after two regions, the other after one or
 * three.
 * TODO(maintainer): cite the issue number once filed. */
TEST_P(TiffcropInversion, InterpretationOfDividedRegionsFollowsTheirNumber)
{
    const Raster image = source();
    const Raster first = invert(crop(image, 3, 1, 13, 7));
    const Raster second = invert(crop(image, 8, 8, 13, 7));
    const std::vector<std::string> both = {"-e", "divided", "-I", "both", "-z"};
    inverts(image, kBlack, joined(both, {"4,2,16,8"}), {first}, {kWhite});
    inverts(image, kBlack, joined(both, {"4,2,16,8:9,9,21,15"}),
            {first, second}, {kBlack, kBlack});
    inverts(image, kBlack, joined(both, {"4,2,16,8:9,9,21,15:4,2,16,8"}),
            {first, second, first}, {kWhite, kWhite, kWhite});
}

std::vector<Depth> oneSample(bool invertible)
{
    std::vector<Depth> all = tiffcroptool::allDepths();
    all.erase(std::remove_if(all.begin(), all.end(),
                             [invertible](const Depth &depth)
                             {
                                 const uint16_t bits = depth.bits;
                                 const bool taken = bits == 1 || bits == 2 ||
                                                    bits == 4 || bits == 8 ||
                                                    bits == 16 || bits == 32;
                                 return depth.samples != 1 ||
                                        taken != invertible;
                             }),
              all.end());
    return all;
}

INSTANTIATE_TEST_SUITE_P(Depths, TiffcropInversion,
                         testing::ValuesIn(oneSample(true)),
                         tiffcroptool::depthName);

class TiffcropInversionRefused : public TransformFiles
{
};

/* The documentation gives -I for bilevel and grayscale images, of any depth.
 * TODO(maintainer): cite the issue number once filed. */
TEST_P(TiffcropInversionRefused, TakesOnlySomeDepths)
{
    const std::string in = input(source(), ByteOrder::little);
    EXPECT_TRUE(tifftest::ranExactly(
        tiffcrop({"-I", "data"}, {in, out}), 1, "",
        said("invertImage",
             "Unsupported bit depth " + std::to_string(GetParam().bits)) +
            said("createCroppedImage",
                 "Failed to invert colorspace for image or cropped "
                 "selection") +
            said("main", "Unable to create output image")));
    EXPECT_FALSE(tifftest::fileExists(out));
}

INSTANTIATE_TEST_SUITE_P(Depths, TiffcropInversionRefused,
                         testing::ValuesIn(oneSample(false)),
                         tiffcroptool::depthName);

/* -I data and -I both change the samples of images of one sample a pixel
 * only; the documentation gives no support for the colours of colour
 * images. */
TEST(TiffcropInversionOfPixels, IsRefusedForMoreThanOneSample)
{
    for (const uint16_t samples : {uint16_t{3}, uint16_t{4}})
    {
        for (const char *how : {"data", "both"})
        {
            SCOPED_TRACE(std::to_string(samples) + " samples, " + how);
            Files files;
            const std::string in = files.image(noise(8, 6, samples, 8));
            const std::string out = files.other("out.tif");
            EXPECT_TRUE(tifftest::ranExactly(
                tiffcrop({"-I", how}, {in, out}), 1, "",
                said("invertImage", "Image inversion not supported for more "
                                    "than one sample per pixel") +
                    said("createCroppedImage",
                         "Failed to invert colorspace for image or cropped "
                         "selection") +
                    said("main", "Unable to create output image")));
            EXPECT_FALSE(tifftest::fileExists(out));
        }
    }
}

} // namespace
