#!/bin/sh
# Run the extended GoogleTest suite against the mounted archive.
set -eu

executable=${1:?Pass the path to the system_tiff_corpus test executable}
: "${TIFF_CORPUS_CACHE:?Set TIFF_CORPUS_CACHE to the jail-visible image archive root}"

export TIFF_CORPUS_OPENSLIDE_DIR="$TIFF_CORPUS_CACHE/openslide"
export TIFF_CORPUS_OPENSLIDE_REFERENCE="$TIFF_CORPUS_CACHE/libtiff-test-data/openslide/openslide-reference.tsv"
export TIFF_CORPUS_PICS_DIR="$TIFF_CORPUS_CACHE/libtiff-pics"
export TIFF_CORPUS_PICS_REFERENCE="$TIFF_CORPUS_CACHE/libtiff-test-data/libtiff-pics/libtiff-pics-reference.tsv"
pics_checksums="$TIFF_CORPUS_CACHE/libtiff-test-data/libtiff-pics/libtiff-pics.sha256"

for reference in "$TIFF_CORPUS_OPENSLIDE_REFERENCE" "$TIFF_CORPUS_PICS_REFERENCE" "$pics_checksums"; do
    if [ ! -s "$reference" ]; then
        echo "Missing or empty corpus data: $reference" >&2
        exit 1
    fi
done

# LFS object IDs pin the archive bytes and detect unhydrated pointer files.
have_checksum=false
while IFS= read -r entry || [ -n "$entry" ]; do
    [ -n "$entry" ] || continue
    have_checksum=true
    expected=${entry%%  *}
    filename=${entry#*  }
    if ! actual=$(cd "$TIFF_CORPUS_PICS_DIR" && cmake -E sha256sum "$filename") ||
        [ "$actual" != "$expected  $filename" ]; then
        echo "Checksum verification failed for libtiff-pics/$filename" >&2
        exit 1
    fi
done < "$pics_checksums"
if ! "$have_checksum"; then
    echo "No libtiff-pics checksums in $pics_checksums" >&2
    exit 1
fi

here=$(cd "$(dirname "$0")" && pwd -P)
scratch=$(mktemp -d "${TMPDIR:-/tmp}/libtiff-corpus.XXXXXXXX")
cleanup()
{
    rm -rf "$scratch"
}
trap cleanup EXIT
trap 'exit 1' HUP INT TERM

# Some TIFF images are stored in ZIP files. Extract just the referenced
# members into writable, per-run scratch space.
zip_members=$(awk -F '\t' '$1 == "file" && $2 ~ /!/ {print $2}' "$TIFF_CORPUS_OPENSLIDE_REFERENCE")
if [ -n "$zip_members" ]; then
    extracted="$scratch/openslide"
    export TIFF_CORPUS_OPENSLIDE_UNPACKED="$extracted"
    while IFS= read -r source; do
        archive=${source%%!*}
        member=${source#*!}
        destination="$extracted/$archive/$member"
        mkdir -p "$(dirname "$destination")"
        unzip -p "$TIFF_CORPUS_OPENSLIDE_DIR/$archive" "$member" > "$destination"
    done <<EOF
$zip_members
EOF
fi

# OpenJPEG's test data, which the test wraps as TIFF strips. Its reference is
# generated here with tifffile and imagecodecs, against the installed
# OpenJPEG, at the commit whose expected outcomes this checkout records.
openjpeg_dir="$TIFF_CORPUS_CACHE/openjpeg-data"
openjpeg_revision=$(cat "$here/openjpeg-data-revision")
if [ ! -d "$openjpeg_dir/input" ]; then
    echo "Missing OpenJPEG test data: $openjpeg_dir" >&2
    exit 1
fi
# git compares safe.directory with the checkout's real path.
openjpeg_dir=$(cd "$openjpeg_dir" && pwd -P)
if ! actual_revision=$(git -c safe.directory="$openjpeg_dir" -C "$openjpeg_dir" rev-parse HEAD); then
    echo "Cannot read the commit of $openjpeg_dir" >&2
    exit 1
fi
if [ "$actual_revision" != "$openjpeg_revision" ]; then
    echo "$openjpeg_dir is at $actual_revision; this checkout needs $openjpeg_revision" >&2
    exit 1
fi
if ! python3 -I -c 'import imagecodecs, numpy, tifffile'; then
    echo "The OpenJPEG reference needs Python 3 with tifffile, imagecodecs and numpy" >&2
    exit 1
fi
openjpeg_reference="$scratch/openjpeg-reference.tsv"
if ! python3 -I "$here/generate-corpus-reference.py" --openjpeg "$openjpeg_dir" \
        --expected "$here/openjpeg-expected.tsv" --self-check > "$openjpeg_reference" \
        2> "$scratch/openjpeg-generator.log" ||
    ! grep -q '^codestream' "$openjpeg_reference"; then
    cat "$scratch/openjpeg-generator.log" >&2
    echo "Could not generate the OpenJPEG reference" >&2
    exit 1
fi
export TIFF_CORPUS_OPENJPEG_DIR="$openjpeg_dir"
export TIFF_CORPUS_OPENJPEG_REFERENCE="$openjpeg_reference"

"$executable" '--gtest_filter=ExtendedTiffCorpus.*'
