# Video From Hell — Leaf video player.
#
# This repository owns its package build. Leaf may explicitly stage it for
# developer acceptance, but the app is Pak Rat-owned and never belongs in the
# default Leaf payload.

MLP1_PACKAGE := build/mlp1/package/VideoFromHell.pak
MLP1_ARCHIVE := build/mlp1/VideoFromHell.pak.zip
MLP1_BIN     := ports/mlp1/pak/bin/videofromhell
MLP1_FFMPEG  := build/mlp1/ffmpeg
XYLEM_FFMPEG := build/xylem/ffmpeg
PAK_VERSION  := $(shell python3 -c 'import json; print(json.load(open("pak/pak.json"))["pak_version"])')

XYLEM_IMAGE ?= ghcr.io/utility-muffin-research-kitchen/xylem-toolchain@sha256:060271ce8aa5d90043ed1b753da5c76e459d2fbd28628a4bfa96e0ae7eff40e7
XYLEM_CATASTROPHE_REF := ecc90d27c0e1552dbb08b477fbbb658441b4e21f
XYLEM_CAT_FETCHED := $(CURDIR)/build/deps/Catastrophe
XYLEM_CATASTROPHE_DIR ?= $(XYLEM_CAT_FETCHED)
XYLEM_CATASTROPHE_DIR := $(abspath $(XYLEM_CATASTROPHE_DIR))
ifeq ($(XYLEM_CATASTROPHE_DIR),$(XYLEM_CAT_FETCHED))
XYLEM_CAT_READY := $(XYLEM_CAT_FETCHED)/.leaf-ref-$(XYLEM_CATASTROPHE_REF)
else
XYLEM_CAT_READY := $(XYLEM_CATASTROPHE_DIR)/include/catastrophe.h
endif

XYLEM_FFMPEG_VERSION := $(shell sed -n 's/^FFMPEG_VERSION=//p' scripts/build-xylem-ffmpeg.sh)

CJSON_DIR ?= ../Jawaka/third_party/cjson
STUB_SOURCES := third_party/ffmpeg/stub/vfh_avformat_stub.c \
	third_party/ffmpeg/stub/vfh_avcodec_stub.c \
	third_party/ffmpeg/stub/vfh_avutil_stub.c \
	third_party/ffmpeg/stub/vfh_swresample_stub.c \
	third_party/ffmpeg/stub/vfh_swscale_stub.c \
	third_party/mpp/stub/vfh_mpp_stub.c

.PHONY: package-platform package-mlp1 package-mlp1-xylem package-rgdsplus-xylem package-xylem \
	package-archive package-archive-xylem package-smoke package-smoke-xylem package-smoke-all \
	dist-pakrat decode-check-xylem mlp1 probe-mlp1 player-smoke-mlp1 media-smoke-mlp1 media-fixture-smoke-mlp1 test pakrat-metadata-check stubs-test sources-test library-test art-test osd-test resume-test queue-test status-test srt-test launch-test clean

# The packages share their downloads and their FFmpeg, which two builds at once
# would delete under each other. Inside the containers the compilers still run in
# parallel.
.NOTPARALLEL:

test: pakrat-metadata-check stubs-test sources-test library-test art-test osd-test resume-test queue-test status-test srt-test launch-test

pakrat-metadata-check:
	@python3 scripts/pakrat-metadata-check.py

stubs-test:
	@mkdir -p build/tests/stubs
	@set -e; for source in $(STUB_SOURCES); do \
		object="build/tests/stubs/$$(basename "$${source%.c}").o"; \
		$(CC) -std=c11 -Wall -Wextra -Werror \
			-Ithird_party/ffmpeg/include -Ithird_party/mpp/include \
			-c "$$source" -o "$$object"; \
	done

sources-test:
	@mkdir -p build/tests
	@$(CC) -std=c11 -D_DEFAULT_SOURCE -Wall -Wextra -Icmd/videofromhell \
		cmd/videofromhell/vfh_sources.c cmd/videofromhell/vfh_sources_test.c \
		-o build/tests/vfh-sources-test
	@build/tests/vfh-sources-test

library-test:
	@mkdir -p build/tests
	@$(CC) -std=c11 -D_DEFAULT_SOURCE -Wall -Wextra -Icmd/videofromhell -I$(CJSON_DIR) \
		cmd/videofromhell/vfh_sources.c cmd/videofromhell/vfh_library.c \
		cmd/videofromhell/vfh_library_test.c $(CJSON_DIR)/cJSON.c \
		-o build/tests/vfh-library-test
	@build/tests/vfh-library-test

art-test:
	@mkdir -p build/tests
	@$(CC) -std=c11 -D_DEFAULT_SOURCE -Wall -Wextra -Werror -Icmd/videofromhell \
		cmd/videofromhell/vfh_art.c cmd/videofromhell/vfh_art_test.c \
		-o build/tests/vfh-art-test
	@build/tests/vfh-art-test

osd-test:
	@mkdir -p build/tests
	@$(CC) -std=c11 -Wall -Wextra -Werror -Icmd/videofromhell \
		cmd/videofromhell/vfh_osd.c cmd/videofromhell/vfh_osd_test.c \
		-o build/tests/vfh-osd-test
	@build/tests/vfh-osd-test

resume-test:
	@mkdir -p build/tests
	@$(CC) -std=c11 -D_DEFAULT_SOURCE -Wall -Wextra -Icmd/videofromhell -I$(CJSON_DIR) \
		cmd/videofromhell/vfh_resume.c cmd/videofromhell/vfh_resume_test.c \
		$(CJSON_DIR)/cJSON.c -o build/tests/vfh-resume-test
	@build/tests/vfh-resume-test

queue-test:
	@mkdir -p build/tests
	@$(CC) -std=c11 -D_DEFAULT_SOURCE -Wall -Wextra -Werror -Icmd/videofromhell -I$(CJSON_DIR) \
		cmd/videofromhell/vfh_queue.c cmd/videofromhell/vfh_resume.c \
		cmd/videofromhell/vfh_queue_test.c \
		$(CJSON_DIR)/cJSON.c -o build/tests/vfh-queue-test
	@build/tests/vfh-queue-test

status-test:
	@mkdir -p build/tests
	@$(CC) -std=c11 -D_DEFAULT_SOURCE -Wall -Wextra -Werror -Icmd/videofromhell -I$(CJSON_DIR) \
		cmd/videofromhell/vfh_status.c cmd/videofromhell/vfh_status_test.c \
		$(CJSON_DIR)/cJSON.c -lpthread -o build/tests/vfh-status-test
	@build/tests/vfh-status-test

srt-test:
	@mkdir -p build/tests
	@$(CC) -std=c11 -D_DEFAULT_SOURCE -Wall -Wextra -Icmd/videofromhell \
		cmd/videofromhell/vfh_srt.c cmd/videofromhell/vfh_srt_test.c \
		-o build/tests/vfh-srt-test
	@build/tests/vfh-srt-test

launch-test:
	@sh ./scripts/launch-smoke.sh

package-platform:
	@test -n "$(PLATFORM)" || { echo "usage: make package-platform PLATFORM=<platform>" >&2; exit 1; }
	@case "$(PLATFORM)" in \
		mlp1) $(MAKE) package-mlp1 ;; \
		mlp1-xylem) $(MAKE) package-mlp1-xylem ;; \
		rgdsplus-xylem) $(MAKE) package-rgdsplus-xylem ;; \
		*) echo "unsupported Video From Hell package platform: $(PLATFORM)" >&2; exit 1 ;; \
	esac

mlp1:
	@./scripts/build-mlp1.sh

# Phase 5 gate: test-only MPP throughput binary, intentionally outside the Pak.
probe-mlp1:
	@./scripts/build-mlp1.sh vfh-probe

# Test-only acceptance runner: opens the real player and requires NV12 output.
player-smoke-mlp1:
	@./scripts/build-mlp1.sh vfh-player-smoke

# Test-only acceptance runner for VFH's metadata + poster decoder path.
media-smoke-mlp1:
	@./scripts/build-mlp1.sh vfh-media-smoke

# Generates disposable device-side fixtures for the poster acceptance gates.
media-fixture-smoke-mlp1: media-smoke-mlp1
	@./scripts/media-fixture-smoke-mlp1.sh

# The pak carries its own FFmpeg (lib/) plus its license and source notice
# (licenses/FFmpeg/); see scripts/build-mlp1-ffmpeg.sh.
package-mlp1: mlp1
	@rm -rf "$(MLP1_PACKAGE)"
	@mkdir -p "$(MLP1_PACKAGE)/bin" "$(MLP1_PACKAGE)/lib" "$(MLP1_PACKAGE)/licenses/FFmpeg"
	@cp -R pak/launch.sh pak/pak.json pak/res "$(MLP1_PACKAGE)/"
	@cp "$(MLP1_BIN)" "$(MLP1_PACKAGE)/bin/videofromhell"
	@cp $(MLP1_FFMPEG)/lib/*.so.* "$(MLP1_PACKAGE)/lib/"
	@cp $(MLP1_FFMPEG)/licenses/* "$(MLP1_PACKAGE)/licenses/FFmpeg/"
	@echo "=== Packaged: $(MLP1_PACKAGE) ==="

ifeq ($(XYLEM_CATASTROPHE_DIR),$(XYLEM_CAT_FETCHED))
$(XYLEM_CAT_READY):
	rm -rf "$(XYLEM_CAT_FETCHED)"
	@mkdir -p "$(XYLEM_CAT_FETCHED)"
	git -C "$(XYLEM_CAT_FETCHED)" init --quiet
	git -C "$(XYLEM_CAT_FETCHED)" fetch --quiet --depth=1 https://github.com/Utility-Muffin-Research-Kitchen/Catastrophe.git $(XYLEM_CATASTROPHE_REF)
	git -C "$(XYLEM_CAT_FETCHED)" checkout --quiet --detach FETCH_HEAD
	@touch "$@"
else
$(XYLEM_CAT_READY):
	@echo "Catastrophe was not found at $(XYLEM_CATASTROPHE_DIR)" >&2; exit 1
endif

package-mlp1-xylem:
	@$(MAKE) package-xylem XYLEM_PLATFORM=mlp1-xylem XYLEM_BOARD=mlp1

package-rgdsplus-xylem:
	@$(MAKE) package-xylem XYLEM_PLATFORM=rgdsplus-xylem XYLEM_BOARD=rgdsplus

# As package-mlp1, with the newer FFmpeg that knows the V4L2 decoders; see
# scripts/build-xylem-ffmpeg.sh.
package-xylem: $(XYLEM_CAT_READY)
	@test -n "$(XYLEM_PLATFORM)" && test -n "$(XYLEM_BOARD)" || { echo "use package-mlp1-xylem or package-rgdsplus-xylem" >&2; exit 1; }
	@XYLEM_IMAGE="$(XYLEM_IMAGE)" XYLEM_CATASTROPHE_DIR="$(XYLEM_CATASTROPHE_DIR)" \
		./scripts/build-xylem.sh "$(XYLEM_PLATFORM)"
	@set -e; pkg="build/$(XYLEM_PLATFORM)/package/VideoFromHell.pak"; \
	rm -rf "$$pkg"; \
	mkdir -p "$$pkg/bin" "$$pkg/lib" "$$pkg/licenses/FFmpeg"; \
	cp -R pak/res "$$pkg/"; \
	sed "s/@BOARD@/$(XYLEM_BOARD)/g" pak/launch-xylem.sh > "$$pkg/launch.sh"; \
	chmod 755 "$$pkg/launch.sh"; \
	python3 -c 'import json, pathlib, sys; d = json.loads(pathlib.Path("pak/pak.json").read_text(encoding="utf-8")); d["platform"] = sys.argv[1]; pathlib.Path(sys.argv[2]).write_text(json.dumps(d, indent=2) + "\n", encoding="utf-8")' \
		"$(XYLEM_PLATFORM)" "$$pkg/pak.json"; \
	cp "build/$(XYLEM_PLATFORM)/bin/videofromhell" "$$pkg/bin/videofromhell"; \
	chmod 755 "$$pkg/bin/videofromhell"; \
	cp $(XYLEM_FFMPEG)/lib/*.so.* "$$pkg/lib/"; \
	cp $(XYLEM_FFMPEG)/licenses/* "$$pkg/licenses/FFmpeg/"; \
	sed "s/@VERSION@/$(PAK_VERSION)/g" $(XYLEM_FFMPEG)/licenses/FFMPEG-SOURCE.txt \
		> "$$pkg/licenses/FFmpeg/FFMPEG-SOURCE.txt"; \
	echo "=== Packaged: $$pkg ==="

# Test-only: decodes a file through the player's hardware path and prints the
# MD5 of the pictures, to compare with a conformance stream's own.
decode-check-xylem: $(XYLEM_CAT_READY)
	@XYLEM_IMAGE="$(XYLEM_IMAGE)" XYLEM_CATASTROPHE_DIR="$(XYLEM_CATASTROPHE_DIR)" \
		./scripts/build-xylem.sh mlp1-xylem vfh-decode-check

package-archive: package-mlp1
	@python3 scripts/package-mlp1.py \
		--package "$(MLP1_PACKAGE)" \
		--archive "$(MLP1_ARCHIVE)"

package-archive-xylem: package-mlp1-xylem package-rgdsplus-xylem
	@python3 scripts/package-mlp1.py \
		--package "build/mlp1-xylem/package/VideoFromHell.pak" \
		--archive "dist/VideoFromHell.mlp1-xylem.pak.zip"
	@python3 scripts/package-mlp1.py \
		--package "build/rgdsplus-xylem/package/VideoFromHell.pak" \
		--archive "dist/VideoFromHell.rgdsplus-xylem.pak.zip"

package-smoke: package-archive
	@python3 scripts/package-smoke.py \
		--package "$(MLP1_PACKAGE)" \
		--archive "$(MLP1_ARCHIVE)" \
		--version "$(PAK_VERSION)"

package-smoke-xylem: package-archive-xylem
	@set -e; for platform in mlp1-xylem rgdsplus-xylem; do \
		python3 scripts/package-smoke.py \
			--package "build/$$platform/package/VideoFromHell.pak" \
			--archive "dist/VideoFromHell.$$platform.pak.zip" \
			--version "$(PAK_VERSION)" \
			--platform "$$platform"; \
	done

package-smoke-all: package-smoke package-smoke-xylem

# Every file a release publishes, with their checksums: the archives, and the
# source of the FFmpeg that the xylem ones modify.
dist-pakrat: package-archive package-archive-xylem
	@cp "$(MLP1_ARCHIVE)" dist/VideoFromHell.pak.zip
	@cp "build/ffmpeg-src/ffmpeg-$(XYLEM_FFMPEG_VERSION).tar.xz" dist/
	@cd dist && python3 -c 'import hashlib, pathlib, sys; [print(hashlib.sha256(pathlib.Path(name).read_bytes()).hexdigest(), "", name) for name in sys.argv[1:]]' \
		VideoFromHell.pak.zip VideoFromHell.mlp1-xylem.pak.zip VideoFromHell.rgdsplus-xylem.pak.zip \
		ffmpeg-$(XYLEM_FFMPEG_VERSION).tar.xz | tee SHA256SUMS

clean:
	rm -rf build dist ports/*/build ports/*/pak/bin
