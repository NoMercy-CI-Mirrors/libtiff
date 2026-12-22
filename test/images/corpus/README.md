# TIFF corpus fixtures

The routine GoogleTest suite uses these fixtures through the public libtiff
API. With GoogleTest enabled, run `ctest --test-dir build -L system` or
`make -C test/system check` from a configured Autotools build. Normal test
runs include the routine corpus.

## Fixture sources

- `gdal/` holds nine unmodified GDAL Autotest TIFFs from commit
  `b5a9fab4df12cb9e2d1b7db95a5d9902f1cc4720` (v3.12.0). The
  [fixture directory][gdal] contains the originals. Find
  `byte_little_endian_golden.tif` in its `cog/` subdirectory. The GDAL project
  describes the test data as intended to be freely redistributable in the
  [Autotest README][gdaldist]. See [GDAL's general licence notice](gdal/LICENSE.txt).
- `tubhiswt-2D/` contains the two unmodified TIFF members of
  [tubhiswt-2D.zip][omezip]. Josh Bembenek prepared and imaged the
  *C. elegans* embryos on a WiscScan multiphoton workstation. The OME
  Consortium publishes the Bio-Formats 5.2.0-m4 exports in its
  [OME-TIFF sample-data collection][ome] under [CC BY 4.0][ccby].
  The archive SHA-256 is
  `1c7442a455a9382c5a2f166a61f6481b29d67a7338b70a5470b5f7f060b75127`.
- `generate.py` regenerates the project-original big-endian complex,
  orientation, alpha, pyramid, sidecar, and packed-bit fixtures. It serializes TIFF bytes independently of
  libtiff. The expected pixel values are derived from the specified patterns.
  Run `python3 test/images/corpus/generate.py` to regenerate them.

The [SHA-256 manifest](SHA256SUMS) records the distributed image bytes.
For the authentic fixtures, the raster oracles were calculated independently
from uncompressed source pixels. The tiled LZW file shares the uncompressed
GDAL raster. Standard GeoTIFF projection and COG conformance checks belong
to the corresponding geospatial tools.

## Extended suite

The GitLab job `freebsd-tiff-corpus` targets the FreeBSD runner jail
tagged `freebsd15` and `tiff-corpus`. Set `TIFF_CORPUS_CACHE` in the
`environment` array of each eligible runner's `[[runners]]` block in
`config.toml`. Use the shared image archive root visible inside that
runner's jail. For an image archive mounted at `/images`:

```toml
environment = ["TIFF_CORPUS_CACHE=/images"]
```

The job runs on protected refs and merge request pipelines in the upstream
libtiff project. It uses the Debug executable and shared libtiff from the
`freebsd15` build, so the corpus runner must have compatible system and codec
libraries. The job checks which libtiff the loader resolves before running the
tests. Stage a hydrated `libtiff-pics/` checkout, the `openslide/` archive
and an `openjpeg-data/` checkout under that root, alongside the
`libtiff-test-data/` reference repository. The job verifies fixture
checksums and reads the mounted archive directly. It needs writable scratch
space for selected ZIP members and the generated OpenJPEG reference, and
Python 3 with tifffile, imagecodecs and numpy on the runner.

Very large files can be staged on the host and mounted read-only into the
jail when corresponding tests are added. Keep restricted fixtures on a
separate mount exposed only to jobs authorized to read them.

[gdal]: https://github.com/OSGeo/gdal/tree/b5a9fab4df12cb9e2d1b7db95a5d9902f1cc4720/autotest/gcore/data
[gdaldist]: https://github.com/OSGeo/gdal/blob/b5a9fab4df12cb9e2d1b7db95a5d9902f1cc4720/autotest/README.md
[omezip]: https://downloads.openmicroscopy.org/images/OME-TIFF/2016-06/tubhiswt-2D.zip
[ome]: https://docs.openmicroscopy.org/ome-model/6.2.2/ome-tiff/data.html
[ccby]: https://creativecommons.org/licenses/by/4.0/

## libtiff-pics checkout

The extended suite checks all tracked TIFFs in the staged checkout. The
references in `$TIFF_CORPUS_CACHE/libtiff-test-data/libtiff-pics/` identify
the checkout revision and pin each file with its Git LFS SHA-256 object ID.

The reference checks each main IFD and probes encoded strips and tiles.
Decoded comparisons include packed samples, separate planes, floating-point
samples, CCITT fax, and JPEG. TIFF-FX JBIG, SGILog, and old JPEG directories
without an independent decoded reference still get metadata and file
checksum checks. The old-JPEG codec does not expose raw striles. Where it
has a standalone JPEG interchange stream, the generator samples luminance.

Regenerate the reference with tifffile and imagecodecs from a hydrated
libtiff-pics checkout:

```sh
python3 test/system/generate-corpus-reference.py --libtiff-pics \
  /zarchive/images/libtiff-pics > /tmp/libtiff-pics-reference.tsv
```

Review the output before updating the archive reference and the
corresponding checksum list.

## OpenSlide archive

The extended suite reads the public [OpenSlide test-data archive][oscatalogue]
under `$TIFF_CORPUS_CACHE/openslide/`. Reference metadata lives in the sibling
archive repository `$TIFF_CORPUS_CACHE/libtiff-test-data/openslide/`. Its
`openslide-inventory.json` accounts for all 66 entries on bair and records
publisher checksums and reuse terms. Its `openslide-reference.tsv` covers 43
images, including the TIFF view of dual-format DICOM members, the TIFF
directories in Olympus VSI, and six readable NDPI files. The largest NDPI uses vendor-specific
offsets above 4 GiB. Its TIFF view could not be opened. The inventory
records that file and the collections with no standalone TIFF view.

The reference file is tab-separated with one `file` record per tested asset,
one `directory` record for each main IFD, and up to two `strile` records per
directory. It pins geometry, directory and strile offsets, sample format,
photometric interpretation, compression, plane layout and other TIFF tag
values. The strile checks include an exact hash of the encoded bytes and
point samples of decoded pixels. JPEG comparisons allow a difference of
three values per 8-bit channel. The probes include the centre and a candidate
with more detail, chosen by compressed size. JPEG 2000 directories (Aperio
33003 and 33005, and 34712 in Olympus VSI) get pixel comparisons too. For
Aperio 33003, libtiff converts YCbCr to RGB with the JFIF formula and
tifffile with OpenJPEG's sample code, so those comparisons allow a
difference of two values per channel. The dual-format DICOM members that
label 33003 as YCbCr get metadata and encoded-strile comparisons only.

The job opens mounted images in place. It extracts only the referenced
ZIP members into writable scratch space, about 875 MiB in total, and
removes the temporary files on exit. The archive mount can be read-only.
The job reads selected strips and tiles from each image.

Generate expectations with `tifffile` and `imagecodecs`. They parse the TIFF
and decode its individual compressed segments independently of libtiff.
The OpenSlide library's TIFF backends use libtiff, so the tests use the
OpenSlide project's image bytes and provenance as inputs to separate
readers. Run the generator against a mounted archive to regenerate all
entries marked `tested` in the inventory:

```sh
python3 test/system/generate-corpus-reference.py /zarchive/images/openslide \
  > /tmp/openslide-reference.tsv
```

The generator reads the inventory from the sibling metadata repository.
Pass `--inventory` to use another copy, or pass image paths, including
`archive.zip!member`, to regenerate a subset. Review the generated reference
before replacing the one on the host. The reference records the package
versions used.

## OpenJPEG test data

The extended suite reads every codestream in the `input/` directory of
[OpenJPEG's test data][opjdata] (`.jp2`, `.j2k`, `.j2c`, `.jpc`, `.jhc` and
`.jph`: 210 files from the JPEG 2000 conformance set and OpenJPEG's
non-regression and fuzzing cases) through libtiff's JPEG 2000 codec. The
repository has no licence file, so none of it is copied here. Stage a
checkout under `$TIFF_CORPUS_CACHE/openjpeg-data/` at the commit recorded in
`test/system/openjpeg-data-revision`; only `input/` is needed:

```sh
git clone --filter=blob:none --no-checkout \
  https://github.com/uclouvain/openjpeg-data.git openjpeg-data
git -C openjpeg-data sparse-checkout set input
git -C openjpeg-data checkout "$(cat test/system/openjpeg-data-revision)"
```

`run-extended.sh` refuses a checkout at another commit, and the generator
refuses one whose codestreams are missing or differ from the commit's
(it compares git's blob IDs from the commit). It generates the
reference at run time with `generate-corpus-reference.py --openjpeg`, which
decodes each codestream with imagecodecs against the installed OpenJPEG, so
the expected values follow that OpenJPEG. For each file the reference
records the TIFF tags for wrapping it as one strip and the outcome: an exact
CRC-32 of the decoded strip, probes of Aperio 33003 YCbCr converted to RGB,
a successful read where no independent decoded values exist, a failure, or a
refusal with libtiff's message. The test wraps each codestream in a TIFF in
memory and reads it with a 64 MiB single-allocation limit.

`test/system/openjpeg-expected.tsv` overrides outcomes that the generator
cannot model, one tab-separated line per file: path, outcome, libtiff
message for a refusal, and reason. A known libtiff bug is recorded as `skip`
with its issue, and the test lists every skipped file. Update the file in the
same change as any libtiff change to what the codec accepts.

To generate the reference by hand, for example to see the outcomes:

```sh
python3 test/system/generate-corpus-reference.py --openjpeg \
  /zarchive/images/openjpeg-data --expected test/system/openjpeg-expected.tsv \
  --self-check > /tmp/openjpeg-reference.tsv
```

## Running the extended suite

To run the extended checks locally, point `TIFF_CORPUS_CACHE` at the shared
root and use `sh test/system/run-extended.sh` with the path to the built
`system_tiff_corpus` program.

[oscatalogue]: https://openslide.cs.cmu.edu/download/openslide-testdata/index.json
[opjdata]: https://github.com/uclouvain/openjpeg-data
