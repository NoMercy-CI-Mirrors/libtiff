@page lerc LERC frame codec

Stage scalar samples validity masks and secondary compression.

The @ref libtiff_private_lerc group covers complete frame preparation, staging,
scalar-type mapping, dependency transfers, variadic tags and state ownership.
Buffers use Ext allocation; optional libdeflate objects use dependency frees.
Supported input includes signed/unsigned 8/16/32-bit integers and IEEE
32/64-bit floating samples. Pixel, mask and multiband byte-count products are
checked and diagnosed on overflow. Other geometry products and dependency size
conversions must remain representable; a final allocation check alone does not
establish every intermediate arithmetic precondition.

Predecode decompresses the full strile into owned staging before byte-copy
callbacks serve the caller. Masks reconstruct binary alpha or invalid
samples, as described below. Encoding stages all input,
checks the exact count at postencode, builds masks and optionally wraps the
LERC blob in Deflate or ZSTD. Staging can be compacted or overwritten.

Flush temporarily substitutes codec storage and its size for tif_rawdata and
tif_rawdatasize and restores both, but rawcp can still refer into staging. Failure is not transactional.
Scalar controls and custom LERC_PARAMETERS have different variadic contracts,
with some attempted values retained after rejection and some default setter
statuses ignored. Cleanup frees staging/dependency objects without encoding
or flushing pending input. No finite compression-ratio heuristic is installed.

## Blobs from other LERC writers

The decoder takes the layout from the blob header. Besides the blobs libtiff
writes, it reads blobs that hold one band per sample (with liblerc 3.0 or
later), and blobs with validity masks, whose invalid samples read as NaN for
floating-point data and as 0 for integer data. With liblerc 4.0 or later it
also reads blobs that use a noData value, for pixels valid in some samples
only: floating-point noData samples read as NaN, while integer ones keep the
noData value, the writer's own marker, since 0 may be a valid value.

## Validity masks, alpha and lossless storage

A LERC blob is a numeric array with optional validity masks of one byte per
pixel; it has no notion of alpha or of photometric interpretation. With the
default LercMaximumError of 0, the values are stored exactly as numbers, but
not always bit for bit: the sign of a zero may be lost (liblerc stores a
block whose values are all zero as one value, for example). The codec uses
the masks in two ways:

- Floating-point samples that are NaN are marked invalid. On decode they
  read back as a quiet NaN, whose sign and payload are not kept. A pixel
  with NaN in some samples only is stored as one band per sample, with one
  mask per band, which needs liblerc 3.0 or later.
- Contiguous 8-bit unsigned data with more than one sample per pixel, whose
  last extra sample is unassociated alpha, is stored with the alpha as the
  mask when every alpha value is 0 or 255 and every other sample of each
  pixel with alpha 0 is 0. The blob then holds SamplesPerPixel - 1 values
  per pixel, which other readers of these files need to know; the decoder
  recognises it by that depth, rebuilds the alpha from the mask, and sets
  the other samples of transparent pixels to 0. Since only such images
  use the mask, storing them at the default LercMaximumError of 0 keeps
  every sample. Files written by earlier versions of libtiff may use the
  mask for transparent pixels whose other samples were not 0; those
  samples read back as 0. With LercParameters version 2 or 3, which store
  one value per pixel, an image of two such samples (grey or a palette
  index, and alpha) that cannot use the mask is stored as one band per
  sample, without a mask, so that its samples are kept. This needs liblerc
  3.0 or later, without which such a strip or tile cannot be written with
  those versions, and earlier versions of libtiff cannot read such blobs.

## Format versions

TIFFTAG_LERC_VERSION selects the Lerc2 codec version the encoder writes, from 2
(Lerc2 v2.2) to 6 (v2.6), where the liblerc in use can write it; the default is
LERC_VERSION_2_4. Versions 2 and 3 store one value per pixel, so a strip or
tile that needs several is refused: a contiguous image of several samples can
use them only for two unsigned 8-bit samples whose second is unassociated alpha,
such as grey or a palette index and alpha, whose alpha is stored as the mask
or, with liblerc 3.0 or later, as a band of its own, or for floating-point data
with NaN in some samples of a pixel, stored as one band per sample. A reader
needs a liblerc that decodes the version: v2.5 arrived in liblerc 2.1, and v2.6
in liblerc 4.0. Up to v2.5, lossless floating-point data is stored at about its
raw size, or slightly more; v2.6 compresses it, for example to about 54%
(float) or 67% (double) of the raw size of a smooth 256x256 field with liblerc
4.3.1, but does not keep the sign of a negative zero. Additional Deflate or
ZSTD compression recovers part of the difference for older versions. The
decoder reads every version liblerc decodes.
