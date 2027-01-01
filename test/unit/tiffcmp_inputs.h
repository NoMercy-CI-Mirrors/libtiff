/*
 * What the black-box tests of tiffcmp (through tool_tiffcmp.h) and its
 * in-process tests (through tiffcmp_internals.h) share besides the images of
 * tool_inputs.h.
 */
#ifndef TIFF_TEST_TIFFCMP_INPUTS_H
#define TIFF_TEST_TIFFCMP_INPUTS_H

#include <cstdint>
#include <string>

#include "tool_inputs.h"

namespace tiffcmptool
{

using namespace toolinputs;

/* The line tiffcmp prints for a differing sample, with the values as it
 * formats them. */
inline std::string differs(uint32_t row, uint32_t pixel, unsigned sample,
                           const std::string &first, const std::string &second)
{
    return "Scanline " + std::to_string(row) + ", pixel " +
           std::to_string(pixel) + ", sample " + std::to_string(sample) + ": " +
           first + " " + second + "\n";
}

} // namespace tiffcmptool

#endif /* TIFF_TEST_TIFFCMP_INPUTS_H */
