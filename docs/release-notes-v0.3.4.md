# Video From Hell 0.3.4

Video From Hell is an optional video player for Leaf on the Miniloong Pocket 1
and the Anbernic RG DS Plus. Install or update it through Pak Rat.

## Changes since 0.3.3

- Run on Leaf 1.0, on the Miniloong Pocket 1 and the RG DS Plus.
- Play H.264 and HEVC videos up to 4K with the device's hardware decoder on Leaf
  1.0, 10-bit videos included. A video the hardware can't decode plays in
  software.

On Leaf 0.14 nothing changes, and Pak Rat keeps offering 0.3.3 there.

## Known limits

- HDR videos look washed out.
- 4K videos at 60 frames a second skip frames.

## Installing by hand

Unzip the file for your device and copy the `VideoFromHell.pak` folder to your SD
card:

| Device | File | Folder |
| --- | --- | --- |
| Miniloong Pocket 1, Leaf 1.0 | `VideoFromHell.mlp1-xylem.pak.zip` | `Apps/mlp1/` |
| RG DS Plus, Leaf 1.0 | `VideoFromHell.rgdsplus-xylem.pak.zip` | `Apps/rgdsplus/` |
| Miniloong Pocket 1, Leaf 0.14 | `VideoFromHell.pak.zip` | `Apps/mlp1/` |

The files named `ffmpeg-...tar.xz` are the source code of the FFmpeg inside the
packages. You don't need them to watch videos.

The update keeps your videos, watch history and queue. Video From Hell remains
optional and is not included in Leaf SD release ZIPs.
