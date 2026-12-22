#!/bin/sh
set -eu
PAK_DIR="$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)"

# Source the Leaf platform env (paths, runtime directories) when present.
PLATFORM="${PLATFORM:-@BOARD@}"
if [ -n "${UMRK_ENV_FILE:-}" ] && [ -f "$UMRK_ENV_FILE" ]; then
  . "$UMRK_ENV_FILE"
else
  for root in "${SDCARD_PATH:-/mnt/sdcard}" /mnt/sdcard; do
    env_sh="$root/.system/leaf/platforms/$PLATFORM/launcher/env.sh"
    if [ -f "$env_sh" ]; then . "$env_sh"; break; fi
  done
fi

# xylem's Weston, when Leaf's environment did not say.
XDG_RUNTIME_DIR="${XDG_RUNTIME_DIR:-/run/xylem/xdg}"
WAYLAND_DISPLAY="${WAYLAND_DISPLAY:-wayland-1}"
export XDG_RUNTIME_DIR WAYLAND_DISPLAY

export VIDEOFROMHELL_PAK_DIR="$PAK_DIR"
if [ -z "${RECORDINGS_PATH:-}" ]; then
  export RECORDINGS_PATH="${SDCARD_PATH:-/mnt/sdcard}/Recordings"
fi
LOG_DIR="${LOGS_PATH:-${USERDATA_PATH:-$PAK_DIR}}"
mkdir -p "$LOG_DIR" 2>/dev/null || true

cd "$PAK_DIR"
exec "$PAK_DIR/bin/videofromhell" "$@" 2>"$LOG_DIR/videofromhell.log"
