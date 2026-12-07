#!/usr/bin/env python3
"""Generate bounded TIFF references with tifffile and imagecodecs, independently of libtiff."""

import argparse
import json
from pathlib import Path
import shutil
import tempfile
import zipfile

import imagecodecs
import tifffile

LIMIT = 16 * 1024 * 1024
FNV_OFFSET = 0xCBF29CE484222325
FNV_PRIME = 0x100000001B3
PIXEL_CODECS = {1, 5, 7, 8, 32773, 32946}


def fnv_bytes(data):
    value = FNV_OFFSET
    for byte in data:
        value = ((value ^ byte) * FNV_PRIME) & ((1 << 64) - 1)
    return value


def choose_striles(page, counts, tiled):
    """Select the centre and a likely detailed strile, with bounded reads."""
    if tiled:
        across = (page.imagewidth + page.tilewidth - 1) // page.tilewidth
        centre = (page.imagelength // 2 // page.tilelength) * across
        centre += page.imagewidth // 2 // page.tilewidth
    else:
        centre = page.imagelength // 2 // page.rowsperstrip
    eligible = [i for i, size in enumerate(counts) if 0 < size <= LIMIT]
    if not eligible:
        return ()
    nearest = min(eligible, key=lambda i: abs(i - centre))
    # A centre tile may be blank in a slide with widely separated tissue.
    # For compressed pages, larger encoded tiles tend to contain more detail.
    if int(page.compression) != 1:
        largest = max(eligible, key=counts.__getitem__)
        if largest != nearest:
            return nearest, largest
    return (nearest,)


def pixels(page, index, raw):
    """Return valid-region probes as byte offsets and expected sample values."""
    compression = int(page.compression)
    if (
        compression not in PIXEL_CODECS
        or page.dtype.name != "uint8"
        or int(page.planarconfig) != 1
        or page.samplesperpixel not in (1, 3)
        or page.imagedepth != 1
        or int(page.photometric) not in (0, 1, 2, 6)
    ):
        return []
    if compression == 7 and page.samplesperpixel != 3:
        return []
    if int(page.photometric) == 6 and compression != 7:
        return []
    width = page.tilewidth if page.is_tiled else page.imagewidth
    height = page.tilelength if page.is_tiled else min(page.rowsperstrip, page.imagelength)
    if width * height * page.samplesperpixel > LIMIT:
        return []
    decoded, position, shape = page.decode(raw, index, jpegtables=page.jpegtables)
    samples = page.samplesperpixel
    valid_width = min(shape[2], page.imagewidth - position[3])
    valid_height = min(shape[1], page.imagelength - position[2])
    if valid_width <= 0 or valid_height <= 0 or shape[2] != width:
        return []
    return sample_points(decoded[0], width, valid_width, valid_height, samples,
                         3 if compression == 7 else 0)


def sample_points(decoded, stride, width, height, channels, tolerance):
    probes = []
    for x, y in [
        (width // 4, height // 4),
        (width // 2, height // 2),
        (width * 3 // 4, height * 3 // 4),
    ]:
        for c in range(channels):
            probes.append(((y * stride + x) * channels + c,
                           int(decoded[y, x, c]), tolerance))
    return probes


def ndpi_pixels(page, raw):
    # NDPI's main JPEG may need vendor-specific restart-marker handling.
    # A standalone JPEG in a small physical strip can be compared directly.
    width, height = page.imagewidth, page.imagelength
    if (int(page.compression) != 7 or page.samplesperpixel != 3
            or width * height * 3 > LIMIT):
        return []
    try:
        decoded = imagecodecs.jpeg_decode(raw, outcolorspace="RGB")
    except imagecodecs.JpegError:
        return []
    if decoded.shape != (height, width, 3):
        return []
    return sample_points(decoded, width, width, height, 3, 3)


def records(source, stream, filename):
    # Capture physical TIFF IFDs and strips. The NDPI backend otherwise
    # rewrites large JPEG strips as virtual tiles indexed by restart markers.
    with tifffile.TiffFile(stream, name=filename, is_ndpi=False) as tiff:
        yield ("file", source, tiff.filehandle.size, int(tiff.is_bigtiff),
               int(tiff.byteorder == ">"), len(tiff.pages))
        for page in tiff.pages:
            tiled = 322 in page.tags
            if page.is_ndpi:
                offsets = page.tags.valueof(273)
                sizes = page.tags.valueof(279)
                offsets = (offsets,) if isinstance(offsets, int) else offsets
                sizes = (sizes,) if isinstance(sizes, int) else sizes
            else:
                offsets, sizes = page.dataoffsets, page.databytecounts
            yield (
                "directory", page.index, page.offset, page.imagewidth,
                page.imagelength, page.bitspersample, page.samplesperpixel,
                int(page.sampleformat), int(page.photometric), int(page.compression),
                int(page.planarconfig), int(page.subfiletype),
                page.tilewidth if tiled else 0,
                page.tilelength if tiled else page.tags.valueof(278, default=0xFFFFFFFF),
                len(offsets), len(page.subifds or ()),
            )
            for index in choose_striles(page, sizes, tiled):
                offset, size = offsets[index], sizes[index]
                tiff.filehandle.seek(offset)
                raw = tiff.filehandle.read(size)
                if len(raw) != size:
                    raise ValueError(f"{source}, IFD {page.index}: truncated strile {index}")
                expected = ndpi_pixels(page, raw) if page.is_ndpi else pixels(page, index, raw)
                yield ("strile", index, offset, size, fnv_bytes(raw), len(expected),
                       *(value for pixel in expected for value in pixel))


def file_records(root, source):
    archive, separator, member = source.partition("!")
    if separator:
        with zipfile.ZipFile(root / archive) as file, file.open(member) as compressed:
            # IFDs and tiles are read out of order. A temporary seekable copy
            # avoids reinflating the ZIP member after every backwards seek.
            with tempfile.TemporaryFile() as stream:
                shutil.copyfileobj(compressed, stream)
                stream.seek(0)
                yield from records(source, stream, member)
    else:
        with (root / source).open("rb") as stream:
            yield from records(source, stream, source)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", type=Path, help="OpenSlide corpus directory")
    parser.add_argument("sources", nargs="*",
                        help="corpus paths or archive.zip!member; defaults to the inventory")
    parser.add_argument("--inventory", type=Path,
                        help="inventory JSON (default: sibling libtiff-test-data repository)")
    args = parser.parse_args()
    sources = args.sources
    if not sources:
        inventory = args.inventory or (
            args.root.parent / "libtiff-test-data" / "openslide" / "openslide-inventory.json"
        )
        sources = []
        for asset in json.loads(inventory.read_text())["assets"]:
            if asset["status"] == "tested":
                path = asset["path"]
                members = asset.get("tiff_members")
                if members:
                    sources.extend(f"{path}!{member}" for member in members)
                else:
                    sources.append(path)
    print(f"# v1, tifffile {tifffile.__version__}, imagecodecs {imagecodecs.__version__}")
    print(
        '# file: path, file_bytes, bigtiff, big_endian, main_ifds\n'
        '# directory: index, offset, width, height, bits, samples, sample_format, photometric,\n'
        '#            compression, planar, subfile_type, tile_width_or_zero, rows, striles, subifds\n'
        '# strile: index, offset, encoded_bytes, fnv1a64, sample_count, (decoded_byte_offset, value, tolerance)...'
    )
    for source in sorted(sources):
        for row in file_records(args.root, source):
            print(*row, sep="\t")


if __name__ == "__main__":
    main()
