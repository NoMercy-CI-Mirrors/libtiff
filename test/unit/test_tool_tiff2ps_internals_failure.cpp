/*
 * In-process tests of the failures of tiff2ps which the command line cannot
 * cause: a refused allocation and a stream on which every write fails.  See
 * test_tool_tiff2ps_internals.cpp.
 *
 * No writer of the tool checks its writes; main() does, with ferror(), once
 * all is written.  So each writer is required to run to its end on such a
 * stream and to leave the error set.
 */

#include <cstdio>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <gtest/gtest.h>

#include "tiff2ps_internals.h"
#include "tool_allocation_refusal.h"

using namespace tiff2psinternals;

namespace
{

using Tiff2PsInternalsFailure = Tiff2psState;

struct Writer
{
    const char *name;
    std::function<void(std::FILE *)> write;
};

TEST_F(Tiff2PsInternalsFailure, AStreamWhichCannotBeWritten)
{
    static char name[] = "in.tif";
    tiff2ps_filename = name;
    const Image grey = counted(4, 2);
    const toolinputs::MemoryInput input("in.tif", {grey});
    ASSERT_NE(input.get(), nullptr);
    TIFF *tif = input.get();

    /* One page of level 1 or 2 of the grey image, as the image of another
     * photometric and number of samples. */
    const auto page = [&](std::FILE *fd, int level, uint16_t photometric,
                          uint16_t planar = PLANARCONFIG_CONTIG)
    {
        const uint16_t samples = photometric == PHOTOMETRIC_RGB         ? 3
                                 : photometric == PHOTOMETRIC_SEPARATED ? 4
                                                                        : 1;
        const Image image = counted(4, 2, samples, photometric);
        const toolinputs::MemoryInput own("in.tif", {image});
        ASSERT_NE(own.get(), nullptr);
        adopt(own.get(), image);
        tiff2ps_planarconfiguration = planar;
        tiff2ps_level2 = level == 2;
        tiff2ps_PSpage(fd, own.get(), 4, 2);
    };

    const std::vector<Writer> writers = {
        {"header", [](std::FILE *fd) { tiff2ps_PSHead(fd, 72, 72, 0, 0); }},
        {"trailer", [](std::FILE *fd) { tiff2ps_PSTail(fd, 1); }},
        {"hexadecimal", [](std::FILE *fd) { tiff2ps_puthex(1, fd); }},
        {"ASCII85 group",
         [](std::FILE *fd)
         {
             tiff2ps_Ascii85Init();
             for (int i = 0; i < 4; i++)
             {
                 tiff2ps_Ascii85Put('a', fd);
             }
         }},
        {"ASCII85 end",
         [](std::FILE *fd)
         {
             tiff2ps_Ascii85Init();
             tiff2ps_Ascii85Flush(fd);
         }},
        {"rotation", [](std::FILE *fd)
         { EXPECT_EQ(tiff2ps_psRotateImage(fd, 0, 144, 72, 0, 0), 0); }},
        {"scaling",
         [](std::FILE *fd)
         {
             EXPECT_EQ(
                 tiff2ps_psScaleImage(fd, 1, 0, 1, 144, 72, 144, 72, 0, 0), 0);
         }},
        {"page size", [](std::FILE *fd)
         { EXPECT_EQ(tiff2ps_psPageSize(fd, 0, 0, 0, 144, 72, 144, 72), 0); }},
        {"level 1 grey",
         [&](std::FILE *fd) { page(fd, 1, PHOTOMETRIC_MINISBLACK); }},
        {"level 1 RGB", [&](std::FILE *fd) { page(fd, 1, PHOTOMETRIC_RGB); }},
        {"level 1 planes", [&](std::FILE *fd)
         { page(fd, 1, PHOTOMETRIC_SEPARATED, PLANARCONFIG_SEPARATE); }},
        {"level 2",
         [&](std::FILE *fd) { page(fd, 2, PHOTOMETRIC_MINISBLACK); }},
        {"directories",
         [&](std::FILE *fd)
         {
             tiff2ps_level2 = FALSE;
             EXPECT_GT(tiff2ps_TIFF2PS(fd, tif, 0, 0, 0, 0, 0), 0);
         }},
    };
    for (const Writer &writer : writers)
    {
        reset();
        tiff2ps_filename = name;
        const ReadOnlyStream stream;
        ASSERT_NE(stream.get(), nullptr);
        writer.write(stream.get());
        EXPECT_NE(std::ferror(stream.get()), 0) << writer.name;
    }
}

#ifdef TIFFTEST_CAN_REFUSE_ALLOCATION

/* What the writer of @p image writes: that of level 1 (PSpage()) or of level
 * 2 (PS_Lvl2page()), with ASCII85 if @p ascii85. */
std::string writeImage(const Image &image, int level, bool ascii85)
{
    const toolinputs::MemoryInput input("in.tif", {image});
    if (input.get() == nullptr)
    {
        return std::string();
    }
    adopt(input.get(), image);
    tiff2ps_level2 = level == 2;
    tiff2ps_ascii85_g = ascii85;
    return writtenBy(
        [&](std::FILE *fd)
        {
            if (level == 1)
            {
                tiff2ps_PSpage(fd, input.get(), image.width, image.length);
            }
            else
            {
                (void)tiff2ps_PS_Lvl2page(fd, input.get(), image.width,
                                          image.length);
            }
        });
}

/* A writer whose allocation of @p size bytes is refused reports @p message and
 * writes nothing after the line @p last.  The images are 1001 wide, so that
 * the library makes no allocation of these sizes. */
#define EXPECT_REFUSED(image, level, ascii85, size, message, last)             \
    do                                                                         \
    {                                                                          \
        const auto write = [&]                                                 \
        { (void)writeImage((image), (level), (ascii85)); };                    \
        const int requests = toolalloc::requestsIn(size, write);               \
        SKIP_UNLESS_REFUSABLE(requests, 1);                                    \
        tifftest::GlobalDiagnostics::errors().clear();                         \
        toolalloc::refuse(size);                                               \
        const std::string text = writeImage((image), (level), (ascii85));      \
        toolalloc::allowAll();                                                 \
        EXPECT_TRUE(tifftest::GlobalDiagnostics::errorsContain((message)))     \
            << (message);                                                      \
        const std::optional<std::string_view> rest =                           \
            pstool::after(text, (last));                                       \
        ASSERT_TRUE(rest) << text;                                             \
        EXPECT_EQ(rest->find_first_not_of("\r\n"), std::string_view::npos)     \
            << text;                                                           \
    } while (0)

TEST_F(Tiff2PsInternalsFailure, ARowBufferWhichCannotBeAllocated)
{
    static char name[] = "in.tif";
    tiff2ps_filename = name;
    const Image colour = counted(1001, 2, 3, PHOTOMETRIC_RGB);
    EXPECT_REFUSED(colour, 1, false, 3003, "No space for scanline buffer",
                   "false 3 colorimage");
    Image planes = counted(1001, 2, 4, PHOTOMETRIC_SEPARATED);
    planes.planar = PLANARCONFIG_SEPARATE;
    EXPECT_REFUSED(planes, 1, false, 1001, "No space for scanline buffer",
                   "true 4 colorimage");
    Image map = counted(1001, 2, 1, PHOTOMETRIC_PALETTE);
    map.entries = {toolinputs::arrayEntry(TIFFTAG_COLORMAP, TIFF_SHORT,
                                          std::vector<uint32_t>(3 * 256, 0))};
    EXPECT_REFUSED(map, 1, false, 1001, "No space for scanline buffer",
                   "false 3 colorimage");
}

TEST_F(Tiff2PsInternalsFailure, AStripBufferWhichCannotBeAllocated)
{
    static char name[] = "in.tif";
    tiff2ps_filename = name;
    const Image grey = counted(1001, 3);
    EXPECT_REFUSED(grey, 1, false, 3003, "No space for scanline buffer",
                   "image");
    EXPECT_REFUSED(grey, 2, false, 3003, "Can't alloc 3003 bytes for strips.",
                   "exec");
}

/* The buffer of the ASCII85 text is half as large again as the data, and 8;
 * the strip's buffer is freed when it cannot be had.  Level 1 has ASCII85 data
 * only when level 2 has failed. */
TEST_F(Tiff2PsInternalsFailure, AnAscii85BufferWhichCannotBeAllocated)
{
    static char name[] = "in.tif";
    tiff2ps_filename = name;
    const Image grey = counted(1001, 3);
    constexpr tmsize_t size = 3003 + 3003 / 2 + 8;
    const char *message = "Cannot allocate ASCII85 encoding buffer.";
    EXPECT_REFUSED(grey, 1, true, size, message, "image");
    EXPECT_REFUSED(grey, 2, true, size, message, "exec");
}

#endif /* TIFFTEST_CAN_REFUSE_ALLOCATION */

} // namespace
