# arca_mirror: display mirror (RFB + WebSocket + HTTP), view-only unless --control
# Cross-compiled static, linking the LibVNCServer built by ../vnc_client.

CROSS_COMPILE ?= arm-linux-gnueabihf-
CC = $(CROSS_COMPILE)gcc
STRIP = $(CROSS_COMPILE)strip

DEPS_DIR = ../vnc_client/deps
COMMON_DIR = ../native_apps/common
BUILD_DIR = build
TARGET = arca_mirror
TARGET_STRIPPED = $(TARGET)_stripped

SRCS = arca_mirror.c mirror_drm.c mirror_fb.c mirror_input.c
OBJS = $(SRCS:%.c=$(BUILD_DIR)/%.o) $(BUILD_DIR)/product.o

CFLAGS = -O2 \
         -march=armv7-a \
         -mfpu=neon \
         -Wall \
         -Wextra \
         -I. \
         -I$(COMMON_DIR) \
         -I$(DEPS_DIR)/include

LDFLAGS = -static \
          $(DEPS_DIR)/lib/libvncserver.a \
          $(DEPS_DIR)/lib/libz.a \
          $(DEPS_DIR)/lib/libjpeg.a \
          -lpthread

.PHONY: all clean

all: $(TARGET)

$(BUILD_DIR)/%.o: %.c mirror_drm.h mirror_fb.h mirror_input.h
	@echo "CC $<"
	@mkdir -p $(BUILD_DIR)
	@$(CC) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)/product.o: $(COMMON_DIR)/product.c $(COMMON_DIR)/product.h
	@echo "CC $<"
	@mkdir -p $(BUILD_DIR)
	@$(CC) $(CFLAGS) -c $< -o $@

$(TARGET): $(OBJS)
	@echo "LD $@"
	@$(CC) $(OBJS) $(LDFLAGS) -o $@
	@$(STRIP) $(TARGET) -o $(TARGET_STRIPPED)
	@echo "Build complete: $(TARGET_STRIPPED)"
	@ls -l $(TARGET_STRIPPED)

clean:
	@rm -rf $(BUILD_DIR) $(TARGET) $(TARGET_STRIPPED)
