#!/usr/bin/env bash
set -euo pipefail

PLATFORM="${1:?usage: $0 <mlp1-xylem|rgdsplus-xylem> [target...]}"
shift
case "$PLATFORM" in
  mlp1-xylem) BOARD_DEFINE="-DPLATFORM_MLP1" ;;
  rgdsplus-xylem) BOARD_DEFINE="-DPLATFORM_RGDSPLUS" ;;
  *)
    echo "unsupported xylem platform: $PLATFORM" >&2
    exit 2
    ;;
esac

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
VFH_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"
IMAGE="${XYLEM_IMAGE:-ghcr.io/utility-muffin-research-kitchen/xylem-toolchain@sha256:060271ce8aa5d90043ed1b753da5c76e459d2fbd28628a4bfa96e0ae7eff40e7}"
CATA_DIR="${XYLEM_CATASTROPHE_DIR:-$VFH_DIR/build/deps/Catastrophe}"

if [ ! -f "$CATA_DIR/include/catastrophe.h" ]; then
  echo "Catastrophe not found at $CATA_DIR; run make package-xylem, which fetches it" >&2
  exit 1
fi

XYLEM_IMAGE="$IMAGE" "$SCRIPT_DIR/build-xylem-ffmpeg.sh"

# Made here, not by the container, which on Linux would own it as root.
mkdir -p "$VFH_DIR/build/$PLATFORM"
echo "=== Building Video From Hell for $PLATFORM ==="
docker run --rm \
  -v "$VFH_DIR":/workspace/VideoFromHell \
  -v "$CATA_DIR":/workspace/Catastrophe:ro \
  -w /workspace/VideoFromHell \
  "$IMAGE" \
  bash -c 'exec make -C ports/xylem -j4 "$@"' _ \
    PLATFORM="$PLATFORM" BOARD_DEFINE="$BOARD_DEFINE" "${@:-all}"
echo "=== Build complete: build/$PLATFORM/bin ==="
