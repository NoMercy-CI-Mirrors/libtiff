/*
 * Shared fixture for the in-process tests of the fax2tiff modules
 * (test_tool_fax2tiff_internals*.cpp), which link the tool_fax2tiff library.
 *
 * The tool keeps its options, the handle of the raw input, the row buffers and
 * the counts of bad rows in file-scope variables.  Every test uses a fixture
 * derived from Fax2tiffState, which gives every variable its start-up value
 * before and after the test.  The variables and their start-up values are
 * listed once, in FAX2TIFF_STATE; Fax2TiffInternalsState (in
 * test_tool_fax2tiff_internals.cpp) checks the list against the tool.
 *
 * Fax2tiffInput, derived from it, presents an input to the decoder as main()
 * does, and closes what it made.
 */

#ifndef FAX2TIFF_INTERNALS_H
#define FAX2TIFF_INTERNALS_H

#ifdef _WIN32
/* tif_config.h lets tiffio.h include windows.h, which is to define no min or
 * max macro. */
#ifndef NOMINMAX
#define NOMINMAX
#endif
#endif

#include "tif_config.h"

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>

#include <fcntl.h>
#ifdef _WIN32
#include <io.h>
#endif

#include <gtest/gtest.h>

#include "fax2tiff.h"
#include "fax2tiff_inputs.h"
#include "tiff_test_support.h"
#include "tiff_tools.h"
#include "tiffio.h"
#include "tool_scratch_file.h"
#include "tool_state_scan.h"

/* X(name, start-up value) for every variable which fax2tiff.h declares. */
#define FAX2TIFF_STATE(X)                                                      \
    X(fax2tiff_faxTIFF, static_cast<TIFF *>(nullptr))                          \
    X(fax2tiff_rowbuf, static_cast<char *>(nullptr))                           \
    X(fax2tiff_refbuf, static_cast<char *>(nullptr))                           \
    X(fax2tiff_xsize, static_cast<uint32_t>(1728))                             \
    X(fax2tiff_verbose, 0)                                                     \
    X(fax2tiff_stretch, 0)                                                     \
    X(fax2tiff_badfaxrun, static_cast<uint16_t>(0))                            \
    X(fax2tiff_badfaxlines, static_cast<uint32_t>(0))                          \
    X(fax2tiff_compression_in, 0)

namespace fax2tiffinternals
{

/* The tool's start-up state. */
class Fax2tiffState : public ::testing::Test
{
  protected:
    void SetUp() override { reset(); }
    void TearDown() override { reset(); }

    static void reset()
    {
#define FAX2TIFF_RESET(name, value) toolstate::restore(name, value);
        FAX2TIFF_STATE(FAX2TIFF_RESET)
#undef FAX2TIFF_RESET
    }
};

/* What main() sets on the input handle from the command line, with the
 * values which it has without options, but for the width. */
struct InputSettings
{
    uint16_t compression = COMPRESSION_CCITTFAX3; /* -3, -4 */
    uint32_t options = 0;                         /* -2, -A, -U */
    uint16_t fillOrder = FILLORDER_LSB2MSB;       /* -L, -M */
    uint32_t width = 16;                          /* -X */
};

/* The settings of a stream whose first bit is the most significant of its
 * first byte, which fax2tiff reads with "-M". */
inline InputSettings msbFirst()
{
    InputSettings settings;
    settings.fillOrder = FILLORDER_MSB2LSB;
    return settings;
}

/*
 * The input handle of the tool, in fax2tiff_faxTIFF, and the row buffers,
 * made step by step as main() makes them.  attach() may be called again for
 * each further input, as main() keeps the one handle for them all; openInput()
 * only again after closeInput().
 */
class Fax2tiffInput : public Fax2tiffState
{
  protected:
    void TearDown() override
    {
        closeInput();
        Fax2tiffState::TearDown();
    }

    /* Give up what openInput() and attach() made. */
    void closeInput()
    {
        /* As main() ends: the handle shares the file handle's procedures, so
         * it is not closed with TIFFClose(). */
        if (fax2tiff_faxTIFF != nullptr)
        {
            TIFFCleanup(fax2tiff_faxTIFF);
        }
        _TIFFfree(fax2tiff_rowbuf);
        _TIFFfree(fax2tiff_refbuf);
        fax2tiff_faxTIFF = nullptr;
        fax2tiff_rowbuf = nullptr;
        fax2tiff_refbuf = nullptr;
        if (file_ != nullptr)
        {
            std::fclose(file_);
            file_ = nullptr;
        }
        if (donor_ != nullptr)
        {
            TIFFClose(donor_);
            donor_ = nullptr;
            (void)std::remove(donorName_.path().c_str());
        }
    }

    /* The row buffers, the file handle whose I/O procedures the input handle
     * borrows (in main(), the output's) and the input handle with the fields
     * of @p settings. */
    ::testing::AssertionResult openInput(const InputSettings &settings)
    {
        fax2tiff_xsize = settings.width;
        fax2tiff_compression_in = settings.compression;
        const tmsize_t linesize =
            static_cast<tmsize_t>((settings.width + 7) / 8);
        fax2tiff_rowbuf = static_cast<char *>(_TIFFmalloc(linesize));
        fax2tiff_refbuf = static_cast<char *>(_TIFFmalloc(linesize));
        if (fax2tiff_rowbuf == nullptr || fax2tiff_refbuf == nullptr)
        {
            return ::testing::AssertionFailure() << "no row buffers";
        }
        int removable = 0;
        donor_ = TIFFToolsOpenOutput(donorName_.path().c_str(), "w", nullptr,
                                     &removable);
        if (donor_ == nullptr)
        {
            return ::testing::AssertionFailure() << "no donor handle";
        }
        TIFF *tif = TIFFClientOpen(
            "(FakeInput)", "w", TIFFClientdata(donor_), TIFFGetReadProc(donor_),
            TIFFGetWriteProc(donor_), TIFFGetSeekProc(donor_),
            TIFFGetCloseProc(donor_), TIFFGetSizeProc(donor_),
            TIFFGetMapFileProc(donor_), TIFFGetUnmapFileProc(donor_));
        if (tif == nullptr)
        {
            return ::testing::AssertionFailure() << "no input handle";
        }
        fax2tiff_faxTIFF = tif;
        TIFFSetMode(tif, O_RDONLY);
        bool ok =
            TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, settings.width) == 1 &&
            TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, 1) == 1 &&
            TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, 1) == 1 &&
            TIFFSetField(tif, TIFFTAG_FILLORDER, settings.fillOrder) == 1 &&
            TIFFSetField(tif, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG) == 1 &&
            TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_MINISWHITE) ==
                1 &&
            TIFFSetField(tif, TIFFTAG_YRESOLUTION, 196.0) == 1 &&
            TIFFSetField(tif, TIFFTAG_RESOLUTIONUNIT, RESUNIT_INCH) == 1 &&
            TIFFSetField(tif, TIFFTAG_COMPRESSION, settings.compression) == 1;
        if (ok && settings.compression == COMPRESSION_CCITTFAX3)
        {
            ok =
                TIFFSetField(tif, TIFFTAG_GROUP3OPTIONS, settings.options) == 1;
        }
        else if (ok && settings.compression == COMPRESSION_CCITTFAX4)
        {
            ok =
                TIFFSetField(tif, TIFFTAG_GROUP4OPTIONS, settings.options) == 1;
        }
        return ok ? ::testing::AssertionSuccess()
                  : ::testing::AssertionFailure() << "a field was refused";
    }

    /* Make @p bytes the input of the handle. */
    ::testing::AssertionResult attach(const fax2tifftool::Bytes &bytes)
    {
        if (!inputName_.write(std::string(bytes.begin(), bytes.end())))
        {
            return ::testing::AssertionFailure() << "the input is not written";
        }
        return attachFile(inputName_.path());
    }

    /* Make the file @p path, opened as main() opens an input, the input of
     * the handle. */
    ::testing::AssertionResult attachFile(const std::string &path)
    {
        if (file_ != nullptr)
        {
            std::fclose(file_);
        }
        file_ = std::fopen(path.c_str(), "rb");
        if (file_ == nullptr)
        {
            return ::testing::AssertionFailure() << "cannot open " << path;
        }
        union
        {
            thandle_t fh;
            int fd;
        } clientData;
#if defined(_WIN32) && defined(USE_WIN32_FILEIO)
        clientData.fh = (thandle_t)_get_osfhandle(_fileno(file_));
#else
        clientData.fh = nullptr;
#ifdef _WIN32
        clientData.fd = _fileno(file_);
#else
        clientData.fd = fileno(file_);
#endif
#endif
        TIFFSetClientdata(fax2tiff_faxTIFF, clientData.fh);
        /* The handle keeps the pointer, so the name is the fixture's. */
        fileName_ = path;
        TIFFSetFileName(fax2tiff_faxTIFF, fileName_.c_str());
        return ::testing::AssertionSuccess();
    }

  private:
    toolscratch::ScratchFile donorName_{"tool_fax2tiff_donor-"};
    toolscratch::ScratchFile inputName_{"tool_fax2tiff_input-"};
    TIFF *donor_ = nullptr;
    std::FILE *file_ = nullptr;
    std::string fileName_;
};

/*
 * An output in memory with one row to a strip, so that a row is written to
 * the file by the call for the next one.
 */
class RowOutput
{
  public:
    explicit RowOutput(uint32_t width = 16) : width_(width)
    {
        tif_ = memory_.open("w", library_.options());
        if (tif_ == nullptr)
        {
            ADD_FAILURE() << "cannot open the output";
            return;
        }
        TIFFSetField(tif_, TIFFTAG_IMAGEWIDTH, width);
        TIFFSetField(tif_, TIFFTAG_BITSPERSAMPLE, 1);
        TIFFSetField(tif_, TIFFTAG_SAMPLESPERPIXEL, 1);
        TIFFSetField(tif_, TIFFTAG_COMPRESSION, COMPRESSION_NONE);
        TIFFSetField(tif_, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_MINISWHITE);
        TIFFSetField(tif_, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG);
        TIFFSetField(tif_, TIFFTAG_ROWSPERSTRIP, 1);
    }
    ~RowOutput()
    {
        if (tif_ != nullptr)
        {
            memory_.resetFaults();
            TIFFClose(tif_);
        }
    }
    RowOutput(const RowOutput &) = delete;
    RowOutput &operator=(const RowOutput &) = delete;

    TIFF *get() const { return tif_; }
    tifftest::MemoryTiff &memory() { return memory_; }

    /* The first @p count rows, which were written to the handle: the
     * directory is written and the file read again.  Empty on failure. */
    fax2tifftool::Bytes rows(uint32_t count)
    {
        const size_t linesize = (width_ + 7) / 8;
        if (tif_ == nullptr ||
            TIFFSetField(tif_, TIFFTAG_IMAGELENGTH, count) != 1 ||
            TIFFWriteDirectory(tif_) != 1)
        {
            return {};
        }
        TIFFClose(tif_);
        tif_ = memory_.open("r", library_.options());
        if (tif_ == nullptr)
        {
            return {};
        }
        fax2tifftool::Bytes pixels(linesize * count);
        for (uint32_t row = 0; row < count; row++)
        {
            if (TIFFReadScanline(tif_, pixels.data() + linesize * row, row,
                                 0) != 1)
            {
                return {};
            }
        }
        return pixels;
    }

  private:
    tifftest::MemoryTiff memory_;
    tifftest::ErrorCapture library_;
    TIFF *tif_ = nullptr;
    const uint32_t width_;
};

} // namespace fax2tiffinternals

#endif /* FAX2TIFF_INTERNALS_H */
