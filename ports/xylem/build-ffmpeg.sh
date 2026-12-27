#!/bin/bash
# Configure and build Video From Hell's bundled FFmpeg for xylem. Runs INSIDE
# the xylem-toolchain image; scripts/build-xylem-ffmpeg.sh mounts the pinned
# tarballs at /src/ffmpeg.tar.xz and /src/dav1d.tar.xz, the patches at
# /src/patches and the output directory at /out.
#
# This is not the mlp1 package's FFmpeg 4.4 (ports/mlp1/build-ffmpeg.sh). The
# hardware decoders on xylem are V4L2 stateless ones, which FFmpeg drives
# through its V4L2 Request API hwaccels. Those are out of tree and only exist
# for current FFmpeg, so ffmpeg-patches/ carries them:
#   0001  Kwiboo's v4l2-request-n8.1 branch, the series LibreELEC and ROCKNIX ship
#   0002  the two EXT_SPS_*_RPS controls rkvdec needs to decode HEVC correctly
#   0003  report frames the driver failed to decode
#   0004  leave monochrome H.264 to software
#   0005  do not crash on a damaged picture that never started
#
# LGPL-2.1+ only (no --enable-gpl / --enable-nonfree), shared libraries, and
# nothing autodetected from the sysroot. The demuxers, decoders and parsers are
# the mlp1 list. H.264 and HEVC decode in hardware when the driver takes the
# stream and in software otherwise. AV1 decodes through dav1d (BSD-2-Clause),
# built as a static PIC library and linked into libavcodec.
set -euo pipefail

# The image sets SYSROOT and CROSS_COMPILE for the target.
: "${SYSROOT:?not in the xylem toolchain image}"
CROSS="$CROSS_COMPILE"
WORK=/tmp/ffmpeg-build
LIBS=(libavformat.so.62 libavcodec.so.62 libavutil.so.60 libswresample.so.6 libswscale.so.9)

demuxers=(mov matroska avi mpegts mpegps mpegvideo flv)
decoders=(
  h264 hevc mpeg4 h263 msmpeg4v1 msmpeg4v2 msmpeg4v3 mpeg1video mpeg2video
  vp8 vp9 flv vp6 vp6f vp6a theora vc1 wmv1 wmv2 wmv3 mjpeg png
  aac aac_latm ac3 eac3 dca truehd mlp mp1float mp2float mp3float opus vorbis
  flac alac wmav1 wmav2 wmapro amrnb amrwb adpcm_ima_wav adpcm_ms
  pcm_u8 pcm_s16be pcm_s16le pcm_s24be pcm_s24le pcm_s32le pcm_f32le
  pcm_alaw pcm_mulaw pcm_bluray pcm_dvd libdav1d
)
parsers=(
  h264 hevc mpeg4video mpegvideo h263 vp8 vp9 vc1 mjpeg png
  aac aac_latm ac3 dca mlp mpegaudio opus vorbis flac
)
hwaccels=(h264_v4l2request hevc_v4l2request)

join() { local IFS=,; echo "$*"; }

rm -rf "$WORK" /tmp/dav1d-build /tmp/dav1d-prefix
mkdir -p "$WORK" /tmp/dav1d-build/src

tar -xJf /src/dav1d.tar.xz -C /tmp/dav1d-build/src --strip-components=1
cat >/tmp/dav1d-build/cross.txt <<CROSS
[binaries]
c = '${CROSS}gcc'
ar = '${CROSS}ar'
strip = '${CROSS}strip'
pkg-config = 'pkg-config'

[properties]
sys_root = '$SYSROOT'

[host_machine]
system = 'linux'
cpu_family = 'aarch64'
cpu = 'cortex-a55'
endian = 'little'
CROSS
# The image exports CC for the target; meson would take it for the build machine.
env -u CC -u CXX -u CPP -u AS -u AR -u LD -u NM -u RANLIB -u STRIP \
  meson setup /tmp/dav1d-build/out /tmp/dav1d-build/src \
  --cross-file /tmp/dav1d-build/cross.txt --prefix=/usr --libdir=lib \
  --buildtype=release --default-library=static -Db_staticpic=true \
  -Denable_tools=false -Denable_tests=false -Denable_examples=false \
  -Dbitdepths=8,16 >/tmp/dav1d_setup.log 2>&1 || { tail -40 /tmp/dav1d_setup.log; exit 1; }
ninja -C /tmp/dav1d-build/out >/tmp/dav1d_build.log 2>&1 || { tail -40 /tmp/dav1d_build.log; exit 1; }
# Into this throwaway container's sysroot, where pkg-config finds it.
DESTDIR="$SYSROOT" ninja -C /tmp/dav1d-build/out install >/tmp/dav1d_install.log 2>&1 \
  || { tail -20 /tmp/dav1d_install.log; exit 1; }

tar -xJf /src/ffmpeg.tar.xz -C "$WORK" --strip-components=1
cd "$WORK"
for patch in /src/patches/*.patch; do
  echo "applying $(basename "$patch")"
  patch -p1 --no-backup-if-mismatch <"$patch" >/tmp/ff_patch.log 2>&1 \
    || { cat /tmp/ff_patch.log; exit 1; }
done

configure_args=(
  --prefix=/usr
  --enable-cross-compile --arch=aarch64 --cpu=cortex-a55 --target-os=linux
  --cross-prefix="$CROSS" --sysroot="$SYSROOT" --pkg-config=pkg-config
  --enable-shared --disable-static --enable-pic
  --disable-autodetect --disable-everything
  --disable-programs --disable-doc --disable-debug
  --disable-avdevice --disable-avfilter
  --disable-network
  --enable-pthreads --enable-libdav1d
  --enable-libdrm --enable-libudev --enable-v4l2-request
  --enable-avformat --enable-avcodec --enable-swresample --enable-swscale --enable-zlib
  --enable-protocol=file
  --enable-demuxer="$(join "${demuxers[@]}")"
  --enable-decoder="$(join "${decoders[@]}")"
  --enable-parser="$(join "${parsers[@]}")"
  --enable-hwaccel="$(join "${hwaccels[@]}")"
)
./configure "${configure_args[@]}" >/tmp/ff_configure.log 2>&1 \
  || { tail -40 /tmp/ff_configure.log; tail -30 ffbuild/config.log; exit 1; }
# A misspelt component is only a configure warning; make it fatal.
if grep -i "did not match anything" /tmp/ff_configure.log; then exit 1; fi
# --disable-autodetect also turns threads off unless asked for, and an hwaccel
# whose kernel header check fails is dropped without an error.
for want in PTHREADS LIBDAV1D LIBDAV1D_DECODER V4L2_REQUEST \
            H264_V4L2REQUEST_HWACCEL HEVC_V4L2REQUEST_HWACCEL; do
  grep -qE "^#define (CONFIG|HAVE)_$want 1\$" config.h config_components.h \
    || { echo "$want is not enabled" >&2; exit 1; }
done
# RUNPATH $ORIGIN, as for the mlp1 build. Appended to config.mak because
# configure re-evaluates --extra-ldsoflags; library.mak expands the link rule
# twice (define + eval), hence four dollars for one.
cat >>ffbuild/config.mak <<'MAK'
LDSOFLAGS += -Wl,-rpath,'$$$$ORIGIN' -Wl,--enable-new-dtags
MAK
make -j"$(nproc)" >/tmp/ff_make.log 2>&1 || { tail -60 /tmp/ff_make.log; exit 1; }
make install DESTDIR="$WORK/stage" >/tmp/ff_install.log 2>&1 \
  || { tail -20 /tmp/ff_install.log; exit 1; }

# FAT32 has no symlinks: ship each library once, under its SONAME. The headers
# are for the app build and stay out of the pak.
mkdir -p /out/lib /out/licenses
cp -R "$WORK/stage/usr/include" /out/include
for lib in "${LIBS[@]}"; do
  cp -L "$WORK/stage/usr/lib/$lib" "/out/lib/$lib"
  "${CROSS}strip" --strip-unneeded "/out/lib/$lib"
  runpath="$("${CROSS}readelf" -d "/out/lib/$lib" | sed -n 's/.*(RUNPATH).*\[\(.*\)\]/\1/p')"
  [ "$runpath" = '$ORIGIN' ] || { echo "$lib RUNPATH is '$runpath', want \$ORIGIN" >&2; exit 1; }
done
cp COPYING.LGPLv2.1 /out/licenses/COPYING.LGPLv2.1
cp /tmp/dav1d-build/src/COPYING /out/licenses/dav1d-COPYING
cp /src/patches/*.patch /out/licenses/
REPOSITORY=https://github.com/Utility-Muffin-Research-Kitchen/VideoFromHell
# The Makefile fills in @VERSION@ when it makes a package.
{
  echo "FFmpeg $FFMPEG_VERSION with patches, built for Video From Hell (LGPL-2.1-or-later)."
  echo "Source: $FFMPEG_URL"
  echo "Also attached to this version's release: $REPOSITORY/releases/tag/v@VERSION@"
  echo "SHA-256: $FFMPEG_SHA256"
  echo "Patches, in order, shipped next to this file:"
  (cd /src/patches && sha256sum ./*.patch | sed 's/^/  /')
  echo "Build script: $REPOSITORY/blob/v@VERSION@/ports/xylem/build-ffmpeg.sh"
  echo "Configure:"
  sed -n 's/^#define FFMPEG_CONFIGURATION "\(.*\)"$/\1/p' config.h
  echo
  echo "Includes dav1d $DAV1D_VERSION (BSD-2-Clause, see dav1d-COPYING), statically linked into libavcodec."
  echo "Source: $DAV1D_URL"
  echo "SHA-256: $DAV1D_SHA256"
} >/out/licenses/FFMPEG-SOURCE.txt
ls -l /out/lib
