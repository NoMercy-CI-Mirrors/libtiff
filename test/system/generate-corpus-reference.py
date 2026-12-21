#!/usr/bin/env python3
"""Generate bounded TIFF references with tifffile and imagecodecs, independently of libtiff."""

import argparse
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import tempfile
import zipfile
import zlib

import imagecodecs
import numpy
import tifffile

LIMIT = 16 * 1024 * 1024
FNV_OFFSET = 0xCBF29CE484222325
FNV_PRIME = 0x100000001B3
PIXEL_CODECS = {1, 5, 7, 8, 32773, 32946, 33003, 33005, 34712}
# Probe tolerances: lossy JPEG, and Aperio YCbCr converted to RGB by libtiff's
# JFIF formula rather than OpenJPEG's sample code.
PROBE_TOLERANCE = {7: 3, 33003: 2}


def fnv_bytes(data):
    value = FNV_OFFSET
    for byte in data:
        value = ((value ^ byte) * FNV_PRIME) & ((1 << 64) - 1)
    return value


def choose_striles(page, counts, tiled, all_planes):
    """Select the centre and a likely detailed strile, with bounded reads."""
    if tiled:
        across = (page.imagewidth + page.tilewidth - 1) // page.tilewidth
        centre = (page.imagelength // 2 // page.tilelength) * across
        centre += page.imagewidth // 2 // page.tilewidth
    else:
        centre = page.imagelength // 2 // page.rowsperstrip
    eligible = [i for i, size in enumerate(counts) if 0 < size <= LIMIT]
    planes = page.samplesperpixel if all_planes and int(page.planarconfig) == 2 else 1
    for plane in range(planes):
        per_plane = len(counts) // planes
        candidates = [i for i in eligible if i // per_plane == plane]
        if not candidates:
            continue
        nearest = min(candidates, key=lambda i: abs(i - plane * per_plane - centre))
        yield nearest
        # Prefer a second candidate with greater compressed detail.
        if int(page.compression) != 1:
            largest = max(candidates, key=counts.__getitem__)
            if largest != nearest:
                yield largest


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
                         PROBE_TOLERANCE.get(compression, 0))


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


def pics_pixels(page, index, raw):
    """Sample the native decoded strile layout, including packed and planar data."""
    compression = int(page.compression)
    photo = int(page.photometric)
    bits = page.bitspersample
    width = page.tilewidth if page.is_tiled else page.imagewidth
    height = page.tilelength if page.is_tiled else min(page.rowsperstrip, page.imagelength)
    channels = page.samplesperpixel if int(page.planarconfig) == 1 else 1
    row_bytes = (width * channels * bits + 7) // 8
    if row_bytes * height > LIMIT:
        return []
    if photo == 6 and compression in (1, 5):
        # TIFF stores subsampled YCbCr as clumps of Y values followed by Cb and Cr.
        clumps = raw if compression == 1 else imagecodecs.lzw_decode(raw)
        return [(i, clumps[i], 0) for i in (len(clumps) // 4, len(clumps) // 2,
                                            len(clumps) * 3 // 4) if i < len(clumps)]
    if compression not in PIXEL_CODECS | {2, 3, 4} or (
        photo == 6 and compression != 7
    ):
        return []
    if compression == 7 and photo == 6:
        return pixels(page, index, raw)
    if compression == 7 and photo == 10:
        # The ITULAB JPEG carries Lab channels in the JPEG YCbCr layout.
        lab = imagecodecs.jpeg_decode(raw, tables=page.jpegtables,
                                      colorspace="YCbCr", outcolorspace="YCbCr")
        row = index * page.rowsperstrip
        return sample_points(lab, width, width, min(lab.shape[0], page.imagelength - row),
                             channels, 3)
    decoded, position, shape = page.decode(raw, index, jpegtables=page.jpegtables)
    valid_width = min(shape[2], page.imagewidth - position[3])
    valid_height = min(shape[1], page.imagelength - position[2])
    if valid_width <= 0 or valid_height <= 0 or shape[2] != width:
        return []

    probes = []
    for fraction in (1, 2, 3):
        x = valid_width * fraction // 4
        y = valid_height * fraction // 4
        for channel in range(channels):
            sample = x * channels + channel
            # The reference stores byte offsets in little-endian sample order.
            # Packed rows always use MSB-first bit order after libtiff decoding.
            row = decoded[0, y].reshape(-1)
            if bits % 8:
                # Compare complete bytes in the valid portion of the row.
                byte = min(sample * bits // 8, valid_width * channels * bits // 8 - 1)
                if byte < 0:
                    continue
                covered = range(byte * 8, byte * 8 + 8)
                value = 0
                for bit in covered:
                    value = value * 2 + ((int(row[bit // bits]) >> (bits - 1 - bit % bits)) & 1)
                probes.append((y * row_bytes + byte, value, 0))
                continue
            sample_bytes = bits // 8
            if decoded.dtype.kind == "f":
                value = numpy.asarray(row[sample], dtype=decoded.dtype.newbyteorder("<")).tobytes()
            else:
                value = int(row[sample]).to_bytes(sample_bytes, "little",
                                                  signed=decoded.dtype.kind == "i")
            # JPEG with more than 12 bits per sample can only be lossless.
            lossy = compression == 7 and bits <= 12
            probes.extend((y * row_bytes + sample * sample_bytes + i, byte,
                           3 if lossy else 0) for i, byte in enumerate(value))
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


def old_jpeg_pixels(tiff, page):
    # Some old-JPEG files have a complete JPEG interchange stream in addition
    # to the TIFF strile offsets. Sample Y on its native subsampling grid.
    if 513 not in page.tags or 514 not in page.tags or len(page.dataoffsets) != 1:
        return []
    offset, size = (page.tags[tag].value[0] for tag in (513, 514))
    width, height = page.imagewidth, page.imagelength
    if size > LIMIT or width * height * 3 > LIMIT or int(page.photometric) != 6:
        return []
    tiff.filehandle.seek(offset)
    data = tiff.filehandle.read(size)
    decoded = imagecodecs.jpeg_decode(data, outcolorspace="YCbCr")
    if decoded.shape != (height, width, 3):
        return []
    horizontal, vertical = page.tags.valueof(530, default=(2, 2))
    clumps_per_row = (width + horizontal - 1) // horizontal
    clump_bytes = horizontal * vertical + 2
    probes = []
    for fraction in (1, 2, 3):
        x, y = width * fraction // 4, height * fraction // 4
        clump = (y // vertical) * clumps_per_row + x // horizontal
        offset = clump * clump_bytes + (y % vertical) * horizontal + x % horizontal
        probes.append((offset, int(decoded[y, x, 0]), 3))
    return probes


def sample_format(page):
    # The obsolete DataType tag uses zero for unspecified samples.
    datatype = page.tags.valueof(32996)
    if datatype is None or 339 in page.tags:
        return int(page.sampleformat)
    if isinstance(datatype, tuple):
        datatype = datatype[0]
    return {0: 4, 1: 2, 2: 1, 3: 3}[datatype]


def records(source, stream, filename, pics):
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
                sample_format(page), int(page.photometric), int(page.compression),
                int(page.planarconfig), int(page.subfiletype),
                page.tilewidth if tiled else 0,
                page.tilelength if tiled else page.tags.valueof(278, default=0xFFFFFFFF),
                len(offsets), len(page.subifds or ()),
            )
            for index in choose_striles(page, sizes, tiled, pics):
                offset, size = offsets[index], sizes[index]
                tiff.filehandle.seek(offset)
                raw = tiff.filehandle.read(size)
                if len(raw) != size:
                    raise ValueError(f"{source}, IFD {page.index}: truncated strile {index}")
                if page.is_ndpi:
                    expected = ndpi_pixels(page, raw)
                elif pics and int(page.compression) == 6:
                    expected = old_jpeg_pixels(tiff, page)
                else:
                    probes = pics_pixels if pics else pixels
                    expected = probes(page, index, raw)
                yield ("strile", index, offset, size, fnv_bytes(raw), len(expected),
                       *(value for pixel in expected for value in pixel))


def file_records(root, source, pics):
    archive, separator, member = source.partition("!")
    if separator:
        with zipfile.ZipFile(root / archive) as file, file.open(member) as compressed:
            # IFDs and tiles are read out of order. A temporary seekable copy
            # avoids reinflating the ZIP member after every backwards seek.
            with tempfile.TemporaryFile() as stream:
                shutil.copyfileobj(compressed, stream)
                stream.seek(0)
                yield from records(source, stream, member, pics)
    else:
        with (root / source).open("rb") as stream:
            yield from records(source, stream, source, pics)


# OpenJPEG test data (--openjpeg): every codestream is wrapped as one TIFF
# strip by the test, which checks the outcome recorded here. Decoded values
# come from imagecodecs; the libtiff behaviour modelled below is the one
# documented in doc/doxygen/codecs.md.

OPENJPEG_SUFFIXES = {".jp2", ".j2k", ".j2c", ".jpc", ".jhc", ".jph"}
OPENJPEG_LIMIT = 64 * 1024 * 1024
JP2_SIGNATURE = b"\x00\x00\x00\x0cjP  \r\n\x87\n"
OUTCOMES = {"exact", "probes", "decodes", "fails", "refused", "skip"}
PHOTOMETRIC_MINISBLACK, PHOTOMETRIC_RGB, PHOTOMETRIC_YCBCR = 1, 2, 6
COMPRESSION_JP2000, COMPRESSION_APERIO_MIL = 34712, 33003
JP2_ENUM_SRGB, JP2_ENUM_GREY, JP2_ENUM_SYCC = 16, 17, 18
COMPONENTS_MISMATCH = "Codestream components do not match the TIFF strile"
PALETTE_REFUSED = "JP2 files with a palette are not supported"


def jp2_boxes(data, start, end):
    """Yield (type, payload start, payload end) for the boxes in data[start:end]."""
    position = start
    while position + 8 <= end:
        length = int.from_bytes(data[position:position + 4], "big")
        kind = bytes(data[position + 4:position + 8])
        header = 8
        if length == 1:
            if position + 16 > end:
                return
            length = int.from_bytes(data[position + 8:position + 16], "big")
            header = 16
        elif length == 0:
            length = end - position
        if length < header or position + length > end:
            if kind == b"jp2c":
                yield kind, position + header, end
            return
        yield kind, position + header, position + length
        position += length


def codestream_header(data):
    """Return what OpenJPEG reads from the JP2 boxes and the SIZ marker."""
    header = {"jp2": data.startswith(JP2_SIGNATURE), "colour": None,
              "palette": False, "components": [], "origin": (0, 0),
              "size": (0, 0)}
    codestream = data
    if header["jp2"]:
        codestream = b""

        def note(kind, payload):
            if kind == b"colr" and header["colour"] is None and len(payload) >= 3:
                method = payload[0]
                if method == 1 and len(payload) >= 7:
                    header["colour"] = ("enum", int.from_bytes(payload[3:7], "big"))
                else:
                    header["colour"] = ("method", method)

        # OpenJPEG reads the colour box inside jp2h, and at the top level once
        # it has read jp2h or skipped another box (its skipped-box state
        # includes the header flag).
        header_read = False
        for kind, start, end in jp2_boxes(data, 0, len(data)):
            if kind == b"jp2c":
                codestream = data[start:end]
                break
            if kind == b"jp2h":
                for inner, a, b in jp2_boxes(data, start, end):
                    note(inner, data[a:b])
                    header["palette"] |= inner == b"pclr"
                header_read = True
                continue
            header["palette"] |= kind == b"pclr"
            if header_read:
                note(kind, data[start:end])
            elif kind not in (b"jP  ", b"ftyp"):
                header_read = True
    if len(codestream) >= 42 and codestream[:4] == b"\xff\x4f\xff\x51":
        field = lambda offset: int.from_bytes(codestream[offset:offset + 4], "big")
        x1, y1, x0, y0 = field(8), field(12), field(16), field(20)
        count = int.from_bytes(codestream[40:42], "big")
        components = []
        for i in range(count):
            entry = codestream[42 + 3 * i:45 + 3 * i]
            if len(entry) < 3:
                components = []
                break
            components.append({"prec": (entry[0] & 0x7F) + 1, "sgnd": entry[0] >> 7,
                               "dx": entry[1], "dy": entry[2]})
        header["components"] = components
        header["origin"] = (x0, y0)
        header["size"] = (max(x1 - x0, 0), max(y1 - y0, 0))
    return header


def wrapping(header, channels):
    """Choose the TIFF tags for one strip holding the codestream."""
    width, height = header["size"]
    count = max(len(channels), 1)
    precision = max((c["prec"] for c in channels), default=8)
    bits = 8 if precision <= 8 else 16
    signed = bool(channels) and all(c["sgnd"] for c in channels)
    full = lambda c: c["dx"] == 1 and c["dy"] == 1
    colour = header["colour"]
    compression, photometric, ycbcr = COMPRESSION_JP2000, PHOTOMETRIC_MINISBLACK, (0, 0)
    if count in (3, 4) and all(full(c) for c in channels):
        if header["jp2"] and colour == ("enum", JP2_ENUM_SYCC) and count == 3:
            photometric, ycbcr = PHOTOMETRIC_YCBCR, (1, 1)
        else:
            photometric = PHOTOMETRIC_RGB
    elif (count == 3 and full(channels[0])
          and (channels[1]["dx"], channels[1]["dy"]) == (channels[2]["dx"], channels[2]["dy"])):
        compression, photometric = COMPRESSION_APERIO_MIL, PHOTOMETRIC_RGB
    extra = count - (3 if photometric != PHOTOMETRIC_MINISBLACK else 1)
    return {"compression": compression, "width": max(width, 1), "height": max(height, 1),
            "samples": count, "bits": bits, "format": 2 if signed else 1,
            "photometric": photometric, "extra": max(extra, 0), "ycbcr": ycbcr}


def components_match(channels, wrap, origin):
    """libtiff's JPEG2000CheckImage(), for the wrapping chosen."""
    if len(channels) != wrap["samples"] or not channels:
        return False
    aperio = (wrap["compression"] == COMPRESSION_APERIO_MIL and wrap["format"] == 1
              and wrap["samples"] == 3 and (channels[1]["dx"], channels[1]["dy"]) != (1, 1))
    if aperio and (channels[1]["dx"] not in (1, 2, 4) or channels[1]["dy"] not in (1, 2, 4)):
        return False
    if wrap["photometric"] == PHOTOMETRIC_YCBCR:
        sub = wrap["ycbcr"]
    elif aperio:
        sub = (channels[1]["dx"], channels[1]["dy"])
    else:
        sub = (1, 1)
    if sub != (1, 1) and origin != (0, 0):
        return False
    for index, channel in enumerate(channels):
        chroma = index in (1, 2)
        if (channel["dx"], channel["dy"]) != (sub if chroma else (1, 1)):
            return False
        if not 1 <= channel["prec"] <= wrap["bits"]:
            return False
        if aperio and channel["prec"] != channels[0]["prec"]:
            return False
        if channel["sgnd"] != (wrap["format"] == 2):
            return False
    return True


def colour_matches(header, wrap):
    """libtiff's JPEG2000CheckColour() for a JP2 file."""
    to_rgb = wrap["compression"] == COMPRESSION_APERIO_MIL and wrap["photometric"] == PHOTOMETRIC_RGB
    colour = header["colour"]
    if colour == ("enum", JP2_ENUM_SRGB):
        return wrap["photometric"] == PHOTOMETRIC_RGB and not to_rgb
    if colour == ("enum", JP2_ENUM_SYCC):
        return wrap["photometric"] == PHOTOMETRIC_YCBCR or to_rgb
    if colour == ("enum", JP2_ENUM_GREY):
        return wrap["photometric"] == PHOTOMETRIC_MINISBLACK
    return False


def expected_strip(decoded, bits):
    """The strip libtiff returns: unscaled samples in little-endian order."""
    values = numpy.asarray(decoded)
    signed = values.dtype.kind == "i"
    if bits == 16:
        return values.astype("<i2" if signed else "<u2").tobytes()
    return values.astype("i1" if signed else "u1").tobytes()


def openjpeg_outcome(data, header, channels, wrap):
    """Return the outcome fields for one codestream, in libtiff's order."""
    origin = header["origin"]
    if not channels or header["size"][0] == 0 or header["size"][1] == 0:
        return ("fails",)
    # libtiff refuses a larger strip before OpenJPEG decodes it. Without
    # decoding, an OpenJPEG header failure cannot be told apart, so any
    # failure is expected.
    strip = wrap["width"] * wrap["height"] * wrap["samples"] * wrap["bits"] // 8
    if strip > OPENJPEG_LIMIT:
        return ("fails",)
    decoded, error = None, None
    try:
        decoded = imagecodecs.jpeg2k_decode(data)
    except imagecodecs.Jpeg2kError as exception:
        error = str(exception)
    except NotImplementedError:
        pass
    # libtiff checks the header only after OpenJPEG has read it.
    if error is not None and "opj_read_header" in error:
        return ("fails",)
    if header["palette"]:
        return ("refused", PALETTE_REFUSED)
    if not components_match(channels, wrap, origin):
        return ("refused", COMPONENTS_MISMATCH)
    if error is not None:
        return ("fails",)
    if header["jp2"] and not colour_matches(header, wrap):
        return ("refused", "JP2 colour specification")
    if decoded is None:
        return ("decodes",)
    colour = header["colour"]
    converted = (colour == ("enum", JP2_ENUM_SYCC)
                 or (len(channels) == 3 and channels[1]["dx"] != 1)
                 or (header["jp2"] and colour is not None and colour[0] == "method"))
    if wrap["compression"] == COMPRESSION_APERIO_MIL and (channels[1]["dx"], channels[1]["dy"]) != (1, 1):
        if wrap["bits"] != 8 or decoded.ndim != 3:
            return ("decodes",)
        width, height = wrap["width"], wrap["height"]
        probes = []
        for y in (height // 4, height // 2, height * 3 // 4):
            for x in (width // 4, width // 2, width * 3 // 4):
                for c in range(3):
                    probes.extend(((y * width + x) * 3 + c, int(decoded[y, x, c]), 2))
        return ("probes", len(probes) // 3, *probes)
    if converted:
        return ("decodes",)
    return ("exact", zlib.crc32(expected_strip(decoded, wrap["bits"])))


def load_overrides(path):
    """Read path, outcome, message and reason from the hand-written file."""
    overrides = {}
    for number, line in enumerate(path.read_text().splitlines(), 1):
        if not line.strip() or line.startswith("#"):
            continue
        fields = line.split("\t")
        if len(fields) != 4 or fields[1] not in OUTCOMES - {"exact", "probes"}:
            raise ValueError(f"{path}:{number}: expected path, outcome, message, reason")
        source, outcome, message, reason = fields
        if not reason:
            raise ValueError(f"{path}:{number}: an override needs a reason")
        if outcome == "refused" and not message:
            raise ValueError(f"{path}:{number}: a refusal needs a message")
        overrides[source] = (outcome, message, reason)
    return overrides


def git(root, *arguments):
    """Run git in a checkout that another user may own, as on a read-only mount."""
    root = Path(root).resolve()
    return subprocess.run(["git", "-c", f"safe.directory={root}", "-C", str(root), *arguments],
                          capture_output=True, check=True).stdout


def tracked_codestreams(root):
    """Map each codestream in the checkout's commit to its blob ID.

    The IDs come from the commit, not the index, which may have other
    contents staged.
    """
    tracked = {}
    for entry in git(root, "ls-tree", "-r", "-z", "HEAD", "--", "input").split(b"\0"):
        if not entry:
            continue
        info, path = entry.split(b"\t", 1)
        _mode, _kind, blob = info.decode().split()
        path = path.decode()
        if Path(path).suffix.lower() in OPENJPEG_SUFFIXES:
            tracked[path] = blob
    return tracked


def openjpeg_records(root, overrides):
    # Test exactly the codestreams the commit tracks, with their committed
    # contents, so that a narrowed, incomplete or modified checkout fails.
    tracked = tracked_codestreams(root)
    sources = sorted(tracked)
    missing = set(overrides) - set(sources)
    if missing:
        raise ValueError(f"overrides name missing files: {sorted(missing)}")
    for source in sources:
        path = root / source
        if not path.is_file():
            raise ValueError(f"{source} is missing from the checkout")
        data = path.read_bytes()
        blob = hashlib.sha1(b"blob %d\0" % len(data) + data).hexdigest()
        if blob != tracked[source]:
            raise ValueError(f"{source} differs from the checkout's commit")
        header = codestream_header(data)
        channels = header["components"]
        wrap = wrapping(header, channels)
        outcome = openjpeg_outcome(data, header, channels, wrap)
        if source in overrides:
            kind, message, reason = overrides[source]
            yield ("#", f"override {source}: {reason}")
            outcome = (kind, message if kind == "refused" else reason) if kind in ("refused", "skip") else (kind,)
        yield ("codestream", source, len(data), zlib.crc32(data), wrap["compression"],
               wrap["width"], wrap["height"], wrap["samples"], wrap["bits"],
               wrap["format"], wrap["photometric"], wrap["extra"], *wrap["ycbcr"], *outcome)


def openjpeg_self_check(rows):
    records = {row[1]: row for row in rows if row[0] == "codestream"}
    problems = []
    if len(records) != 210:
        problems.append(f"{len(records)} records, expected 210")
    for row in records.values():
        if row[14] not in OUTCOMES:
            problems.append(f"{row[1]}: unknown outcome {row[14]}")
    file1 = records.get("input/conformance/file1.jp2")
    if not file1 or file1[4:11] != (COMPRESSION_JP2000, 768, 512, 3, 8, 1, PHOTOMETRIC_RGB) or file1[14] != "exact":
        problems.append(f"file1.jp2: {file1}")
    for source, outcome in (("conformance/file3.jp2", "probes"),
                            ("conformance/file6.jp2", "exact"),
                            ("conformance/p0_07.j2k", "exact")):
        row = records.get(f"input/{source}")
        if not row or row[14] != outcome:
            problems.append(f"{source}: {row}")
    for source in ("conformance/file9.jp2", "nonregression/issue235.jp2"):
        row = records.get(f"input/{source}")
        if not row or row[14:] != ("refused", PALETTE_REFUSED):
            problems.append(f"{source}: {row}")
    return problems


def openjpeg_main(root, expected, self_check):
    revision = git(root, "rev-parse", "HEAD").decode().strip()
    rows = list(openjpeg_records(root, load_overrides(expected)))
    print(f"# openjpeg v1, tifffile {tifffile.__version__}, imagecodecs {imagecodecs.__version__}, "
          f"{imagecodecs.jpeg2k_version()}, openjpeg-data {revision}")
    print(
        "# codestream: path, file_bytes, crc32, compression, width, height, samples, bits,\n"
        "#             sample_format, photometric, extra_samples, ycbcr_h, ycbcr_v, outcome, outcome fields\n"
        "# outcomes: exact <crc32> | probes <n> (<byte_offset> <value> <tolerance>)... |\n"
        "#           decodes | fails | refused <message> | skip <reason>"
    )
    for row in rows:
        if row[0] == "#":
            print("#", row[1])
        else:
            print(*row, sep="\t")
    if self_check:
        problems = openjpeg_self_check(rows)
        if problems:
            raise SystemExit("self-check failed:\n  " + "\n  ".join(problems))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", type=Path, nargs="?", help="corpus directory")
    parser.add_argument("sources", nargs="*",
                        help="corpus paths or archive.zip!member; defaults to the inventory")
    parser.add_argument("--inventory", type=Path,
                        help="inventory JSON (default: sibling libtiff-test-data repository)")
    parser.add_argument("--libtiff-pics", action="store_true",
                        help="include native sample probes and default to tracked TIFF files")
    parser.add_argument("--openjpeg", type=Path, metavar="ROOT",
                        help="write the reference for an openjpeg-data checkout instead")
    parser.add_argument("--expected", type=Path,
                        help="with --openjpeg: hand-written outcome overrides")
    parser.add_argument("--self-check", action="store_true",
                        help="with --openjpeg: check known records after writing")
    args = parser.parse_args()
    if args.openjpeg:
        if not args.expected:
            parser.error("--openjpeg needs --expected")
        openjpeg_main(args.openjpeg, args.expected, args.self_check)
        return
    if args.root is None:
        parser.error("the corpus directory is required")
    sources = args.sources
    if not sources and args.libtiff_pics:
        files = subprocess.check_output(["git", "-C", str(args.root), "ls-files", "-z"])
        sources = [path for path in files.decode().split("\0")
                   if Path(path).suffix.lower() in (".tif", ".tiff")]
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
        for row in file_records(args.root, source, args.libtiff_pics):
            print(*row, sep="\t")


if __name__ == "__main__":
    main()
