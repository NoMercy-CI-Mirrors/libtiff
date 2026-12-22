@page codecs Compression registry and codec installation

The @ref libtiff_public_codecs interfaces describe the process-global codec
registry. Built-ins remain known even when their compression dependency was
not enabled. TIFFFindCODEC() can therefore return a descriptor for unavailable
support. TIFFIsCODECConfigured() tests the selected callback against the build
stub; it does not execute that callback or prove that a particular image works.

Registrations take precedence newest first and can shadow built-ins. Registry
access is unsynchronised: serialise lookup, enumeration, registration, and
removal. A registration owns its descriptor and copied name; unregister consumes
its exact token. It does not clean up handles that already installed the codec.
Keep callback code and its context live for those handles as well as for the
registration itself.

TIFFGetConfiguredCODECs() returns an owned name-NULL-terminated array, freed
with _TIFFfree(). Descriptor names and callback pointers are shallow copies.
Unregistering can invalidate names in an earlier snapshot. Enumeration can
include duplicates, shadowed built-ins, and registered records with a NULL
initialiser. Do not treat the result as a unique, validated capability list.

The @ref libtiff_private_codecs group describes default/fallback methods,
installation, built-in descriptors, and registration nodes. Setting a scheme
resets methods and invokes its initialiser; the caller must clean up previous
codec state first. Unknown or build-disabled schemes can be accepted so callers
can inspect metadata. Build-disabled codecs report an error and fail when their
setup callback is invoked, so their pixel transfers fail. Unknown schemes keep
the default transfer methods: decoding fallbacks return zero and their reads
fail, but encoding fallbacks return minus one. Encoded strip and tile writes
test encoder callbacks only for nonzero, so those negative errors are accepted
and the writes can return a success count with no data stored; see
TIFFWriteEncodedStrip().
Method installation and initialiser failure do not provide rollback.

Individual codec and predictor groups describe state, tag-method chaining,
buffer ownership, and their specific transfer contracts. Optional dependencies
and build settings determine executable support; the reference includes source
contracts for all implementations regardless of local availability.

See @ref predictor for the shared predictor prefix, transforms and teardown.

See @ref basic_codecs for uncompressed, PackBits, ThunderScan and NeXT callbacks.

See @ref lzw for standard and compatibility LZW dictionaries and transfers.

See @ref zstd for ZSTD streaming codec state and transfer contracts.

See @ref lzma for LZMA2 streaming codec state and transfer contracts.

See @ref deflate for Deflate codec state and transfer contracts.

The optional JPEG 2000 codec uses one raw J2K codestream per strip or tile under
COMPRESSION_JP2000 (34712). It supports grayscale and RGB TIFF photometrics with
signed or unsigned 8- or 16-bit samples, including separate sample planes, and
YCbCr as described below. Components must match the TIFF signedness, have at
most the TIFF sample precision and, except for YCbCr chroma, be full resolution.
Components with lower precision, such as 12-bit data in 16-bit samples, are read
with their values unscaled; the encoder always writes the full sample precision.
A final strip uses its actual row count and edge tiles use the full tile size.
The encoder writes lossless codestreams with the reversible 5/3 wavelet, unless
TIFFTAG_JPEG2000_PSNR (a target PSNR in dB) or TIFFTAG_JPEG2000_RATIO (a target
compression ratio) is non-zero; then it uses the irreversible 9/7 wavelet with
that target. The PSNR must be from 0.01 to 1000 and the ratio greater than 1 and
at most 1e9. Only one of them may be set when a strile begins, and a strile is
encoded with the targets it began with: a change made while writing by scanline
applies from the next strile. The ratio is relative to the uncompressed strile,
but the codestream headers take about 150 to 200 bytes, so a small strile may
not reach it. The encoder requires every row in the strile before flushing. The
encoder writes raw J2K. The decoder also accepts JP2 files, which some writers
stored in strips and tiles. OpenJPEG does not convert colour, so a JP2 colour
specification must match the TIFF photometric: sRGB for contiguous RGB, sYCC for
YCbCr, and greyscale for MinIsBlack or one plane of a separate-plane image.
Other colour spaces, ICC profiles and greyscale for MinIsWhite are refused. So
is a JP2 file with a palette, which would replace the samples that the TIFF tags
describe. Scanlines can be read in any order on a read-only handle; on a handle
opened for writing they must be read in order, as with the other compressed
codecs. OpenJPEG manages its internal allocations independently of libtiff's
allocation limits.

YCbCr under 34712 needs three unsigned contiguous 8- or 16-bit samples and
YCbCrSubSampling factors of 1, 2 or 4. The codestream holds luma at full
resolution and Cb and Cr with `dx` and `dy` equal to the horizontal and
vertical factors, starting at the image origin, without a component transform.
The strile holds the packed TIFF data units, as an uncompressed YCbCr strile
does. The codec does not convert colour. TIFFReadRGBAImage() converts 8-bit
YCbCr with subsampling 1,1, 1,2, 2,1, 2,2, 4,1, 4,2 or 4,4 to RGB; other
layouts decode only to packed YCbCr, and the caller converts them. The decoder
replicates the nearest luma sample into the padding of edge data units.
Scanlines are read and written, as for the other codecs, in TIFFScanlineSize()
shares of a row of data units, and are refused when those shares do not add up
to the row: with 8-bit samples, a vertical factor of 4 and an odd number of
data units across. A scanline read can skip only to the first scanline of a row
of data units. A strip whose row count is not a multiple of the vertical factor
cannot be written by scanline, since its scanlines cannot supply the whole of
its last row of data units; it must be written whole. When RowsPerStrip is not
a multiple, a scanline write is refused as soon as its strip is known to be
full: at the strip's first row when ImageLength already covers the strip, or at
its last row when the writes grow ImageLength. A shorter last strip is not
known to be final while TIFFWriteScanline() may still grow ImageLength, so its
scanlines are accepted and flushing it fails.

The same codec handles the Leica Aperio values, COMPRESSION_APERIO_JP2000_MIL
(33003) and COMPRESSION_APERIO_JP2000_KAKADU (33005). They name the encoder
Aperio used, its type codes 3 and 5, not a colour model, and both are read
alike, with the photometric inferred from the codestream. Aperio's MIL encoder
stores YCbCr components with subsampled chroma, with Photometric RGB and no
YCbCrSubSampling; its Kakadu encoder stores RGB. When Photometric is RGB and the
codestream's chroma is subsampled (luma at full resolution, and Cb and Cr with
the same factors of 1, 2 or 4, not both 1), the decoder replicates each chroma
sample over the luma samples it covers and converts to RGB with the full-range
JFIF formula, in 16-bit fixed point with libjpeg's rounding, so 8-bit results
match libjpeg's. The conversion uses the codestream's precision, which the three
components must share, for its chroma offset and clamp. YCbCrCoefficients and
ReferenceBlackWhite are ignored. Full-resolution components, which Kakadu writes
and Bio-Formats writes under 33003, are decoded as they are, like 34712. With
Photometric YCbCr, either value is read like YCbCr under 34712. 33003 is never
written; 33005 is written only when set explicitly, for 8-bit unsigned RGB with
contiguous samples. COMPRESSION_JP2000_BIOFORMATS (33004) is the value
Bio-Formats, QuPath and libvips write raw J2K codestreams with. It is read like
34712 and is never written. Aperio assigns the same value to JPEG with YCbCr,
but no such files are known, and JPEG data under 33004 is refused.

See @ref webp for WebP frame codec state and transfer contracts.

See @ref jbig for JBIG plane codec state and transfer contracts.

See @ref lerc for LERC frame codec state and transfer contracts.

See @ref fax for CCITT fax codecs state and transfer contracts.

See @ref pixarlog for PixarLog codec state and transfer contracts.

See @ref sgilog for SGILog codec state and transfer contracts.

See @ref jpeg-support for JPEG dependency interface state and transfer contracts.

See @ref jpeg for JPEG-in-TIFF setup, sampled transfer and twelve-bit dispatch.

See @ref ojpeg for Old-style JPEG reconstruction state and transfer contracts.
