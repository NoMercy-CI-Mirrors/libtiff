/*
 * Copyright (c) 2026, Roger Leigh
 *
 * Permission is hereby granted, free of charge, to any person obtaining a
 * copy of this software and associated documentation files (the "Software"),
 * to deal in the Software without restriction, including without limitation
 * the rights to use, copy, modify, merge, publish, distribute, sublicense,
 * and/or sell copies of the Software, and to permit persons to whom the
 * Software is furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included
 * in all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.  IN NO EVENT SHALL
 * THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
 * FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER
 * DEALINGS IN THE SOFTWARE.
 */

/**
 * @file tif_rational.c
 * @brief Validate, convert, reduce and compare exact rational values.
 * @ingroup libtiff_public_rational
 *
 * Pure functions on TIFFRational and TIFFSRational values. They take no TIFF
 * handle, keep no state, report every outcome through TIFFRationalStatus,
 * and compute in integers so that results do not depend on the host's
 * floating-point evaluation.
 */

#include "tiffiop.h"

#include <math.h>

/** @brief Significand width of an IEEE 754 double, in bits.
 * @ingroup libtiff_private_arithmetic */
#define TIFF_RATIONAL_DOUBLE_BITS 53
/** @brief Significand width of an IEEE 754 float, in bits.
 * @ingroup libtiff_private_arithmetic */
#define TIFF_RATIONAL_FLOAT_BITS 24

int TIFFRationalIsValid(TIFFRational r) { return r.denominator != 0; }

int TIFFSRationalIsValid(TIFFSRational r) { return r.denominator != 0; }

/**
 * @brief Round a positive quotient to a binary significand of a given width.
 * @ingroup libtiff_private_arithmetic
 *
 * Computes n/d by integer long division, rounds it to @p sigbits significant
 * bits (round-to-nearest, ties-to-even), and scales it with ldexp(). No
 * floating-point division is involved, so the result does not depend on the
 * host's evaluation precision. The result is a normal number in both double
 * and float for any 32-bit operands.
 *
 * @param[in] n Numerator magnitude, 1 to 2^32.
 * @param[in] d Denominator magnitude, 1 to 2^32.
 * @param[in] sigbits Significand width: 53 for double or 24 for float.
 * @param[out] out Non-NULL; receives the rounded quotient, exactly
 * representable with @p sigbits significant bits.
 * @return 1 if the quotient was exact, 0 if it was rounded.
 */
static int TIFFRationalQuotientToReal(uint64_t n, uint64_t d, int sigbits,
                                      double *out)
{
    const uint64_t limit = (uint64_t)1 << (sigbits + 1);
    uint64_t w = n / d; /* quotient bits generated so far */
    uint64_t r = n % d; /* remainder; always below d */
    int fracbits = 0;   /* number of fraction bits in w */
    int shift = 0;      /* low bits of w discarded below */
    int sticky;
    uint64_t sig;
    int round;

    /* Generate quotient bits until w has at least sigbits + 2 bits: the
     * significand, one rounding bit, and one more so that a following shift
     * can only discard bits. r < d <= 2^32, so 2r fits in 64 bits. */
    while (w < limit)
    {
        r <<= 1;
        w <<= 1;
        if (r >= d)
        {
            r -= d;
            w |= 1;
        }
        fracbits++;
    }
    sticky = r != 0;

    /* A large integer part (float only) can give w more bits than needed;
     * fold the excess into the sticky bit. */
    while ((w >> shift) >= limit)
    {
        shift++;
    }
    if (shift > 0)
    {
        if ((w & (((uint64_t)1 << shift) - 1)) != 0)
        {
            sticky = 1;
        }
        w >>= shift;
    }

    sig = w >> 1;
    round = (int)(w & 1);
    if (round && (sticky || (sig & 1)))
    {
        sig++; /* may reach 2^sigbits, which is still exact */
    }
    *out = ldexp((double)sig, shift - fracbits + 1);
    return !round && !sticky;
}

/**
 * @brief Convert a rational magnitude and sign to a correctly rounded real.
 * @ingroup libtiff_private_arithmetic
 *
 * Shared by the four ToDouble and ToFloat functions after they have checked
 * the output pointer and denominator.
 *
 * @param[in] negative Nonzero if the value is negative.
 * @param[in] n Numerator magnitude, 0 to 2^32.
 * @param[in] d Denominator magnitude, 1 to 2^32.
 * @param[in] sigbits Significand width: 53 for double or 24 for float.
 * @param[out] out Non-NULL; receives the result.
 * @return TIFF_RATIONAL_EXACT or TIFF_RATIONAL_ROUNDED.
 */
static TIFFRationalStatus TIFFRationalMagnitudeToReal(int negative, uint64_t n,
                                                      uint64_t d, int sigbits,
                                                      double *out)
{
    double v;
    int exact;

    if (n == 0)
    {
        *out = 0.0;
        return TIFF_RATIONAL_EXACT;
    }
    exact = TIFFRationalQuotientToReal(n, d, sigbits, &v);
    *out = negative ? -v : v;
    return exact ? TIFF_RATIONAL_EXACT : TIFF_RATIONAL_ROUNDED;
}

/**
 * @brief Split a signed rational into a sign and magnitudes.
 * @ingroup libtiff_private_arithmetic
 *
 * Works in 64 bits, so INT32_MIN components are safe.
 *
 * @param[in] r Value to split; a zero denominator gives d = 0.
 * @param[out] n Non-NULL; receives the numerator magnitude.
 * @param[out] d Non-NULL; receives the denominator magnitude.
 * @return 1 if the value is negative, otherwise 0.
 */
static int TIFFSRationalMagnitude(TIFFSRational r, uint64_t *n, uint64_t *d)
{
    const int64_t num = r.numerator;
    const int64_t den = r.denominator;

    *n = (uint64_t)(num < 0 ? -num : num);
    *d = (uint64_t)(den < 0 ? -den : den);
    return num != 0 && ((num < 0) != (den < 0));
}

TIFFRationalStatus TIFFRationalToDouble(TIFFRational r, double *value)
{
    if (value == NULL)
    {
        return TIFF_RATIONAL_INVALID_ARGUMENT;
    }
    if (r.denominator == 0)
    {
        return TIFF_RATIONAL_UNDEFINED;
    }
    return TIFFRationalMagnitudeToReal(0, r.numerator, r.denominator,
                                       TIFF_RATIONAL_DOUBLE_BITS, value);
}

TIFFRationalStatus TIFFSRationalToDouble(TIFFSRational r, double *value)
{
    uint64_t n, d;
    int negative;

    if (value == NULL)
    {
        return TIFF_RATIONAL_INVALID_ARGUMENT;
    }
    negative = TIFFSRationalMagnitude(r, &n, &d);
    if (d == 0)
    {
        return TIFF_RATIONAL_UNDEFINED;
    }
    return TIFFRationalMagnitudeToReal(negative, n, d,
                                       TIFF_RATIONAL_DOUBLE_BITS, value);
}

TIFFRationalStatus TIFFRationalToFloat(TIFFRational r, float *value)
{
    TIFFRationalStatus status;
    double v;

    if (value == NULL)
    {
        return TIFF_RATIONAL_INVALID_ARGUMENT;
    }
    if (r.denominator == 0)
    {
        return TIFF_RATIONAL_UNDEFINED;
    }
    status = TIFFRationalMagnitudeToReal(0, r.numerator, r.denominator,
                                         TIFF_RATIONAL_FLOAT_BITS, &v);
    *value = (float)v; /* exact: v has at most 24 significant bits */
    return status;
}

TIFFRationalStatus TIFFSRationalToFloat(TIFFSRational r, float *value)
{
    TIFFRationalStatus status;
    uint64_t n, d;
    int negative;
    double v;

    if (value == NULL)
    {
        return TIFF_RATIONAL_INVALID_ARGUMENT;
    }
    negative = TIFFSRationalMagnitude(r, &n, &d);
    if (d == 0)
    {
        return TIFF_RATIONAL_UNDEFINED;
    }
    status = TIFFRationalMagnitudeToReal(negative, n, d,
                                         TIFF_RATIONAL_FLOAT_BITS, &v);
    *value = (float)v; /* exact: v has at most 24 significant bits */
    return status;
}
