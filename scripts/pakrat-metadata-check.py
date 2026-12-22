#!/usr/bin/env python3
"""Validate the app-owned Pak Rat metadata before a future release."""

import json
import pathlib
import re


ROOT = pathlib.Path(__file__).resolve().parents[1]
ARTIFACTS = {
    "mlp1": "VideoFromHell.pak.zip",
    "mlp1-xylem": "VideoFromHell.mlp1-xylem.pak.zip",
    "rgdsplus-xylem": "VideoFromHell.rgdsplus-xylem.pak.zip",
}


def load(path: str) -> dict:
    return json.loads((ROOT / path).read_text(encoding="utf-8"))


def require(condition: bool, message: str) -> None:
    if not condition:
        raise SystemExit(f"pakrat-metadata-check: {message}")


manifest = load("pak/pak.json")
metadata = load("pakrat.json")
release_lock = load("release-lock.json")
makefile = (ROOT / "Makefile").read_text(encoding="utf-8")

require(metadata.get("schema") == 1, "Pak Rat schema must be 1")
require(metadata.get("id") == "org.umrk.videofromhell", "unexpected app id")
require("compat" not in metadata, "compatibility packages are not supported")
version = str(manifest.get("pak_version", ""))
require(re.fullmatch(r"\d+\.\d+\.\d+", version) is not None, "invalid version")
packages = metadata.get("leaf", {}).get("packages")
require(isinstance(packages, list) and
        [package.get("platform") for package in packages] == list(ARTIFACTS),
        f"expected the Leaf packages {', '.join(ARTIFACTS)}")
for package in packages:
    platform = package["platform"]
    require(package.get("version") == version, f"{platform}: metadata/manifest version mismatch")
    require(package.get("artifact_name") == ARTIFACTS[platform], f"{platform}: unexpected artifact name")
    require(package.get("install_name") == "VideoFromHell.pak", f"{platform}: unexpected install name")
    require(package.get("runtime_manifest_path") == "pak.json", f"{platform}: unexpected manifest path")
    require(package.get("package_dir") == f"build/{platform}/package/VideoFromHell.pak",
            f"{platform}: unexpected package dir")
    require(package.get("build_command") == ["make", "package-platform", f"PLATFORM={platform}"],
            f"{platform}: unexpected build command")

require((ROOT / f"docs/release-notes-v{version}.md").is_file(),
        "missing docs/release-notes-v<version>.md for the release workflow")
for key in ("catastrophe_commit", "jawaka_commit", "xylem_catastrophe_commit"):
    require(re.fullmatch(r"[0-9a-f]{40}", str(release_lock.get(key, ""))) is not None,
            f"{key} must be a full SHA")
for key in ("mlp1_toolchain_image", "xylem_toolchain_image"):
    require("@sha256:" in str(release_lock.get(key, "")), f"{key} must be digest-pinned")
for variable, key in (("XYLEM_IMAGE", "xylem_toolchain_image"),
                      ("XYLEM_CATASTROPHE_REF", "xylem_catastrophe_commit")):
    match = re.search(rf"^{variable} [?:]= (\S+)$", makefile, re.MULTILINE)
    require(match is not None and match.group(1) == release_lock[key],
            f"Makefile {variable} must match release-lock.json {key}")

print("pakrat-metadata-check: PASS")
