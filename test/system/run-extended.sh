#!/bin/sh
# Run the extended GoogleTest suite with a verified libtiff-pics snapshot.
# The dedicated CI job serializes updates to its persistent cache.
set -eu

executable=${1:?Pass the path to the system_tiff_corpus test executable}
: "${TIFF_CORPUS_CACHE:?Set TIFF_CORPUS_CACHE to the jail-visible image archive root}"

export TIFF_CORPUS_OPENSLIDE_DIR="$TIFF_CORPUS_CACHE/openslide"
export TIFF_CORPUS_OPENSLIDE_REFERENCE="$TIFF_CORPUS_CACHE/libtiff-test-data/openslide/openslide-reference.tsv"
if [ ! -r "$TIFF_CORPUS_OPENSLIDE_REFERENCE" ]; then
    echo "Missing or unreadable OpenSlide reference: $TIFF_CORPUS_OPENSLIDE_REFERENCE" >&2
    exit 1
fi

manifest=test/system/libtiff-pics.sha256
revision=99da18e065f52254d334bbe1d9912d639092a041
manifest_hash=$(cmake -E sha256sum "$manifest")
pics_cache="$TIFF_CORPUS_CACHE/libtiff-pics"
snapshot="$pics_cache/libtiff-pics-$revision-${manifest_hash%% *}"
staging=
extracted=
cleanup()
{
    if [ -n "$staging" ]; then
        rm -rf "$staging"
    fi
    if [ -n "$extracted" ]; then
        rm -rf "$extracted"
    fi
}
trap cleanup EXIT
trap 'exit 1' HUP INT TERM

verify_snapshot()
{
    while read -r expected filename; do
        if ! actual=$(cd "$1" && cmake -E sha256sum "$filename") ||
            [ "$actual" != "$expected  $filename" ]; then
            echo "Checksum verification failed for libtiff-pics/$filename" >&2
            return 1
        fi
    done < "$manifest"
}

if [ ! -d "$snapshot" ]; then
    mkdir -p "$pics_cache"
    staging=$(mktemp -d "$pics_cache/.libtiff-pics.XXXXXXXX")
    git -C "$staging" init --quiet
    git -C "$staging" remote add origin https://gitlab.com/libtiff/libtiff-pics.git
    git -C "$staging" fetch --quiet --depth=1 origin "$revision"
    GIT_LFS_SKIP_SMUDGE=1 git -C "$staging" checkout --quiet --detach "$revision"
    paths=$(awk '{print $2}' "$manifest" | paste -sd , -)
    git -C "$staging" lfs pull --include="$paths" --exclude="" origin
    verify_snapshot "$staging"
    mv "$staging" "$snapshot"
    staging=
else
    verify_snapshot "$snapshot"
fi

echo "Using libtiff-pics revision $revision from $snapshot"
export TIFF_CORPUS_PICS_DIR="$snapshot"

# Some TIFF images are stored in ZIP files. Extract just the referenced
# members into writable, per-run scratch space.
zip_members=$(awk -F '\t' '$1 == "file" && $2 ~ /!/ {print $2}' "$TIFF_CORPUS_OPENSLIDE_REFERENCE")
if [ -n "$zip_members" ]; then
    extracted=$(mktemp -d "${TMPDIR:-/tmp}/libtiff-openslide.XXXXXXXX")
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
"$executable" '--gtest_filter=ExtendedTiffCorpus.*'
