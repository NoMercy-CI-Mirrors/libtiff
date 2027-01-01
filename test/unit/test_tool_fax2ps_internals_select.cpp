/*
 * In-process tests of select.c of fax2ps: the order of page numbers and the
 * search for a page, which leaves the directory of the handle where it
 * stopped.  The images need no codec.
 */

#include <cstdint>

#include <gtest/gtest.h>

#include "fax2ps_inputs.h"
#include "fax2ps_internals.h"
#include "tool_memory_input.h"

using namespace fax2psinternals;
using fax2psinputs::faxImage;
using fax2psinputs::withPageNumber;
using toolinputs::Image;
using toolinputs::MemoryInput;

namespace
{

using Fax2PsInternalsSelect = Fax2psState;

int compare(uint16_t a, uint16_t b) { return fax2ps_pcompar(&a, &b); }

TEST_F(Fax2PsInternalsSelect, PageNumbersCompareByTheirDifference)
{
    EXPECT_EQ(compare(1, 2), -1);
    EXPECT_EQ(compare(2, 1), 1);
    EXPECT_EQ(compare(7, 7), 0);
    EXPECT_EQ(compare(0, UINT16_MAX), -65535);
    EXPECT_EQ(compare(UINT16_MAX, 0), 65535);
}

Image plainImage() { return faxImage(16, 1, {{0x0F, 0xF0}}, COMPRESSION_NONE); }

/* Page 1 of the command line is PageNumber 0.  The search goes forwards from
 * the current directory. */
TEST_F(Fax2PsInternalsSelect, APageIsFoundByItsPageNumber)
{
    MemoryInput input("numbered.tif", {withPageNumber(plainImage(), 0, 3),
                                       withPageNumber(plainImage(), 1, 3),
                                       withPageNumber(plainImage(), 2, 3)});
    TIFF *tif = input.get();
    ASSERT_NE(tif, nullptr);
    EXPECT_EQ(fax2ps_findPage(tif, 2), 1);
    EXPECT_EQ(TIFFCurrentDirectory(tif), 1U);
    EXPECT_EQ(fax2ps_findPage(tif, 3), 1);
    EXPECT_EQ(TIFFCurrentDirectory(tif), 2U);
    EXPECT_EQ(fax2ps_findPage(tif, 1), 0);
}

/* Without PageNumber the page is the directory of that number, counted from
 * 1, in either direction. */
TEST_F(Fax2PsInternalsSelect, WithoutPageNumbersADirectoryIsCounted)
{
    MemoryInput input("plain.tif", {plainImage(), plainImage()});
    TIFF *tif = input.get();
    ASSERT_NE(tif, nullptr);
    EXPECT_EQ(fax2ps_findPage(tif, 2), 1);
    EXPECT_EQ(TIFFCurrentDirectory(tif), 1U);
    EXPECT_EQ(fax2ps_findPage(tif, 1), 1);
    EXPECT_EQ(TIFFCurrentDirectory(tif), 0U);
    EXPECT_EQ(fax2ps_findPage(tif, 3), 0);
}

} // namespace
