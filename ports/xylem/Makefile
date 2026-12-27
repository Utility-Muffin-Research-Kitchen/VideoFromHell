# Video From Hell cross-build for xylem. Runs inside the xylem toolchain
# container, which provides CC and SYSROOT; scripts/build-xylem.sh sets the rest.
VFH      ?= /workspace/VideoFromHell
CATA     ?= /workspace/Catastrophe
CJSON    ?= $(CATA)/include/cjson
FFMPEG   ?= $(VFH)/build/xylem/ffmpeg
PLATFORM ?= mlp1-xylem
BOARD_DEFINE ?= -DPLATFORM_MLP1
SRC      := $(VFH)/cmd/videofromhell
OBJDIR   := $(VFH)/build/$(PLATFORM)/obj
BINDIR   := $(VFH)/build/$(PLATFORM)/bin

INCLUDES := -I$(SRC) -I$(FFMPEG)/include -I$(CATA)/include -I$(CJSON) \
	-I$(SYSROOT)/usr/include/SDL2 -I$(SYSROOT)/usr/include/libdrm
# The board define is not optional: without it Catastrophe builds its desktop
# path, with SDL's own button mapping instead of the Leaf Gamepad's.
CPPFLAGS := -D_DEFAULT_SOURCE $(BOARD_DEFINE) -DPLATFORM_XYLEM $(INCLUDES)
CFLAGS   := -std=c11 -O2 -Wall -Wextra -Wno-unused-parameter -MMD -MP

# The pak's own FFmpeg, found through $ORIGIN/../lib. There is none in the OS.
FFMPEG_LIBS := -L$(FFMPEG)/lib -Wl,-rpath,'$$ORIGIN/../lib' -Wl,--enable-new-dtags \
	-l:libavformat.so.62 -l:libavcodec.so.62 -l:libavutil.so.60 \
	-l:libswresample.so.6 -l:libswscale.so.9
LDLIBS := -lSDL2 -lSDL2_ttf -lSDL2_image -lasound -lm -lpthread \
	-Wl,-rpath-link,$(FFMPEG)/lib $(FFMPEG_LIBS)

APP_OBJ := $(addprefix $(OBJDIR)/, main.o vfh_sources.o vfh_library.o vfh_queue.o \
	vfh_status.o vfh_osd.o vfh_art.o vfh_media.o vfh_thumb.o vfh_player.o vfh_v4l2.o \
	vfh_gl_video.o vfh_inhibit.o vfh_resume.o vfh_srt.o cJSON.o)
CHECK_OBJ := $(addprefix $(OBJDIR)/, vfh_decode_check.o vfh_v4l2.o)

.PHONY: all vfh-decode-check clean
all: $(BINDIR)/videofromhell
vfh-decode-check: $(BINDIR)/vfh-decode-check

$(BINDIR)/videofromhell: $(APP_OBJ)
	mkdir -p $(@D)
	$(CC) -o $@ $^ $(LDLIBS)

# Test only, never in the pak.
$(BINDIR)/vfh-decode-check: $(CHECK_OBJ)
	mkdir -p $(@D)
	$(CC) -o $@ $^ -lpthread -Wl,-rpath-link,$(FFMPEG)/lib $(FFMPEG_LIBS)

$(OBJDIR)/%.o: $(SRC)/%.c | $(OBJDIR)
	$(CC) $(CPPFLAGS) $(CFLAGS) -c -o $@ $<

$(OBJDIR)/cJSON.o: $(CJSON)/cJSON.c | $(OBJDIR)
	$(CC) $(CPPFLAGS) -std=c11 -O2 -w -c -o $@ $<

$(OBJDIR):
	mkdir -p $@

clean:
	rm -rf $(OBJDIR) $(BINDIR)

-include $(wildcard $(OBJDIR)/*.d)
