@page sgilog SGILog codec

Compress logarithmic luminance and packed LogLuv pixel rows.

The @ref libtiff_private_sgilog group covers row/strile callbacks, format
inference, native unaligned access, translation kernels, state and codec
lifecycle. Public representation formulas are documented separately in
@ref logluv_conversion. Translation storage is Ext-owned and counted in pixels.
Caller buffers remain borrowed; their native wide values can be unaligned.

LogL16 and LogLuv32 encode byte-plane runs; LogLuv24 stores three bytes per
pixel. Low-level row callbacks require complete pixels and sufficient raw
capacity, while strile wrappers require complete decoded rows. Short input
can change raw/staging state; the decoders zero the part of the caller buffer
they did not decode, while earlier decoded rows remain on a later failure.
The encoders check the space left before each write, so a raw buffer that is
too small is rejected with a diagnostic rather than overrun. Encoding flushes
can leave partial file data.

Format controls modify directory depth/sample format and, for raw words,
sample count. A failed nested setter fails the format control. The row sizes
come from those tags, but the callbacks convert pixels of the size of the data
format, so tags changed later can disagree with it. Every strip and tile is
checked before it is encoded or decoded, and refused if they do.

The encoder and the decoder share the conversion callback, so setting up one
disables the row method of the other. An update-mode handle can still both read
and write: the pre-encode and pre-decode hooks run before each strip or tile,
and set the codec up again if it was last used in the other direction. A data
format that was guessed is then guessed again if its tags have changed.

Changing the format repeats a decoder setup at once. After TIFFFlush() or
TIFFForceStrileArrayWriting() in update mode the codec can still be set up for
encoding; that setup is dropped, and the next strip or tile sets the codec up
for the new format.

Each setup replaces the translation storage and frees the old one. Close
normalises encoded directory metadata to signed sixteen-bit LogL or Luv
triples; if that changes the sample count or depth, it first discards ColorMap,
TransferFunction and SMin/SMaxSampleValue, whose sizes depend on them. Cleanup
restores methods and frees storage without normalising metadata or flushing
pending payload.

Random dithering uses an unsynchronised global counter seeded from time.
Out-of-gamut conversion lazily initialises a shared hue table. Serialise
those operations across handles/threads; finite representable conversion
inputs remain preconditions. The no-op converter and raw-copy paths retain
their explicit direction and lifetime contracts.

The historical uvcode.h table has no generator in this checkout. Its maintained
snapshot is annotated without changing initializer values; chromaticity row
units, bin counts and cumulative indices are documented in the header.
