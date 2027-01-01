/*
 * The skip for a test which needs a codec, shared by the child-process and
 * the in-process tests of the tools.  A file which uses SKIP_WITHOUT_CODEC()
 * includes <gtest/gtest.h>.
 */
#ifndef TIFF_TEST_TOOL_CODECS_H
#define TIFF_TEST_TOOL_CODECS_H

#include "tiffio.h"

/* Skip the test unless the codec @p compression, called @p name, is
 * configured.  GTEST_SKIP() only returns from the function it appears in, so
 * the guard must be a macro used directly in the test body. */
#define SKIP_WITHOUT_CODEC(compression, name)                                  \
    do                                                                         \
    {                                                                          \
        if (!TIFFIsCODECConfigured(compression))                               \
            GTEST_SKIP() << (name) << " support is not configured";            \
    } while (0)

#endif /* TIFF_TEST_TOOL_CODECS_H */
