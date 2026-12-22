#!/usr/bin/env bash
# Build the FFmpeg runtime that ships inside the xylem VideoFromHell.pak/lib.
#
# xylem has no FFmpeg. Its hardware decoders need FFmpeg's V4L2 Request API
# hwaccels, which live in ports/xylem/ffmpeg-patches; see
# ports/xylem/build-ffmpeg.sh for what is built and why it isn't the mlp1
# package's FFmpeg 4.4.
#
# Fetches the pinned FFmpeg and dav1d release tarballs (sha256-checked), then
# builds them inside the xylem-toolchain image. Both boards use the same result,
# which is reused while the tarballs, the patches, the container script and the
# image are unchanged.
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
APP_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"
IMAGE="${XYLEM_IMAGE:-ghcr.io/utility-muffin-research-kitchen/xylem-toolchain@sha256:060271ce8aa5d90043ed1b753da5c76e459d2fbd28628a4bfa96e0ae7eff40e7}"

FFMPEG_VERSION=8.1.4
FFMPEG_SHA256=8155bdaf6640bfcec206d543a152832d1737a225eb64edf7d9e4f912f0f04bac
FFMPEG_URL="https://ffmpeg.org/releases/ffmpeg-$FFMPEG_VERSION.tar.xz"
DAV1D_VERSION=1.5.4
DAV1D_SHA256=686616b7c69eb88d44459391ab25cac13b6647a3b288835c5784e71c1514a5c5
DAV1D_URL="https://downloads.videolan.org/pub/videolan/dav1d/$DAV1D_VERSION/dav1d-$DAV1D_VERSION.tar.xz"

SRC_DIR="$APP_DIR/build/ffmpeg-src"
TARBALL="$SRC_DIR/ffmpeg-$FFMPEG_VERSION.tar.xz"
DAV1D_TARBALL="$SRC_DIR/dav1d-$DAV1D_VERSION.tar.xz"
OUT="$APP_DIR/build/xylem/ffmpeg"
INNER="$APP_DIR/ports/xylem/build-ffmpeg.sh"
PATCHES="$APP_DIR/ports/xylem/ffmpeg-patches"

sha256_of() {
  if command -v sha256sum >/dev/null 2>&1; then sha256sum "$1" | cut -d' ' -f1
  else shasum -a 256 "$1" | cut -d' ' -f1; fi
}

fetch() {  # fetch <file> <url> <sha256>
  if [ ! -f "$1" ] || [ "$(sha256_of "$1")" != "$3" ]; then
    echo "=== Fetching $2 ==="
    curl -fsSL --retry 3 -o "$1.part" "$2"
    mv "$1.part" "$1"
  fi
  local actual
  actual="$(sha256_of "$1")"
  if [ "$actual" != "$3" ]; then
    echo "checksum mismatch for $1: $actual != $3" >&2
    exit 1
  fi
}

mkdir -p "$SRC_DIR"
fetch "$TARBALL" "$FFMPEG_URL" "$FFMPEG_SHA256"
fetch "$DAV1D_TARBALL" "$DAV1D_URL" "$DAV1D_SHA256"

image_id="$(docker image inspect --format '{{.Id}}' "$IMAGE" 2>/dev/null || true)"
if [ -z "$image_id" ]; then
  docker pull "$IMAGE" >/dev/null
  image_id="$(docker image inspect --format '{{.Id}}' "$IMAGE")"
fi
stamp="ffmpeg=$FFMPEG_VERSION sha256=$FFMPEG_SHA256 dav1d=$DAV1D_SHA256 image=$image_id inner=$(sha256_of "$INNER") patches=$(cat "$PATCHES"/*.patch | sha256_of -)"
if [ -f "$OUT/stamp" ] && [ "$(cat "$OUT/stamp")" = "$stamp" ]; then
  echo "=== Reusing FFmpeg $FFMPEG_VERSION: $OUT ==="
  exit 0
fi

echo "=== Building FFmpeg $FFMPEG_VERSION for xylem ==="
rm -rf "$OUT"
mkdir -p "$OUT"
docker run --rm \
  -v "$TARBALL":/src/ffmpeg.tar.xz:ro \
  -v "$DAV1D_TARBALL":/src/dav1d.tar.xz:ro \
  -v "$INNER":/src/build-ffmpeg.sh:ro \
  -v "$PATCHES":/src/patches:ro \
  -v "$OUT":/out \
  -e FFMPEG_VERSION="$FFMPEG_VERSION" \
  -e FFMPEG_URL="$FFMPEG_URL" \
  -e FFMPEG_SHA256="$FFMPEG_SHA256" \
  -e DAV1D_VERSION="$DAV1D_VERSION" \
  -e DAV1D_URL="$DAV1D_URL" \
  -e DAV1D_SHA256="$DAV1D_SHA256" \
  "$IMAGE" bash /src/build-ffmpeg.sh
printf '%s\n' "$stamp" >"$OUT/stamp"
echo "=== FFmpeg ready: $OUT/lib ==="
