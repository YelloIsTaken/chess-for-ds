# ChessDS - chess for Nintendo DS / DSi with lichess.org online play.
#
# Requires BlocksDS (https://blocksds.skylyrac.net). Easiest way to build:
#     ./build.sh            (uses the skylyrac/blocksds Docker image)
# or, with BlocksDS installed locally:
#     make

export BLOCKSDS            ?= /opt/blocksds/core
export BLOCKSDSEXT         ?= /opt/blocksds/external
export WONDERFUL_TOOLCHAIN ?= /opt/wonderful
ARM_NONE_EABI_PATH         ?= $(WONDERFUL_TOOLCHAIN)/toolchain/gcc-arm-none-eabi/bin/

NAME          := chessds
GAME_TITLE    := ChessDS
GAME_SUBTITLE := Chess + lichess.org
GAME_AUTHOR   := chess-for-ds
GAME_ICON     := icon.bmp

# ARM7 core with WiFi support (DSi WPA2 included)
ARM7ELF := $(BLOCKSDS)/sys/arm7/main_core/arm7_dswifi.elf

MBEDTLS := third_party/mbedtls

SOURCES_C    := $(shell find source -name "*.c")
MBEDTLS_C    := $(wildcard $(MBEDTLS)/library/*.c)

INCLUDEFLAGS := -Isource -Isource/net -I$(MBEDTLS)/include \
                -I$(BLOCKSDS)/libs/dswifi/include -I$(BLOCKSDS)/libs/libnds/include
LIBDIRSFLAGS := -L$(BLOCKSDS)/libs/dswifi/lib -L$(BLOCKSDS)/libs/libnds/lib
LIBS         := -ldswifi9 -lnds9 -lc

DEFINES  := -D__NDS__ -D__BLOCKSDS__ -DARM9 \
            -DMBEDTLS_CONFIG_FILE='"mbedtls_config_ds.h"'
SPECS    := $(BLOCKSDS)/sys/crts/ds_arm9.specs
ARCH     := -mcpu=arm946e-s+nofp
CFLAGS   := -std=gnu11 -Wall -O2 -ffunction-sections -fdata-sections \
            $(INCLUDEFLAGS) $(DEFINES) $(ARCH) -specs=$(SPECS)
# Most code is Thumb (small). Crypto and the chess engine are hot loops that
# need ARM mode (Thumb-1 has no 32x32->64 multiply).
THUMB    := -mthumb
ARMMODE  := -marm
LDFLAGS  := $(ARCH) -mthumb $(LIBDIRSFLAGS) -Wl,-Map,build/$(NAME).map \
            -Wl,--gc-sections -Wl,--start-group $(LIBS) -Wl,--end-group \
            -specs=$(SPECS)

PREFIX  := $(ARM_NONE_EABI_PATH)arm-none-eabi-
CC      := $(PREFIX)gcc

ARM_SOURCES := source/chess/chess.c source/chess/engine.c

OBJS := $(patsubst %.c,build/%.o,$(SOURCES_C)) \
        $(patsubst %.c,build/%.o,$(MBEDTLS_C))
DEPS := $(OBJS:.o=.d)

ROM := $(NAME).nds

.PHONY: all clean test

all: $(ROM)

$(ROM): build/$(NAME).elf $(GAME_ICON)
	@echo "  NDSTOOL $@"
	@$(BLOCKSDS)/tools/ndstool/ndstool -c $@ -7 $(ARM7ELF) -9 build/$(NAME).elf \
		-b $(GAME_ICON) "$(GAME_TITLE);$(GAME_SUBTITLE);$(GAME_AUTHOR)"

build/$(NAME).elf: $(OBJS)
	@echo "  LD      $@"
	@$(CC) -o $@ $(OBJS) $(LDFLAGS)

build/$(MBEDTLS)/%.o: $(MBEDTLS)/%.c
	@mkdir -p $(@D)
	@echo "  CC.arm  $<"
	@$(CC) $(CFLAGS) $(ARMMODE) -w -MMD -MP -c -o $@ $<

$(patsubst %.c,build/%.o,$(ARM_SOURCES)): build/%.o: %.c
	@mkdir -p $(@D)
	@echo "  CC.arm  $<"
	@$(CC) $(CFLAGS) $(ARMMODE) -O3 -MMD -MP -c -o $@ $<

build/source/%.o: source/%.c
	@mkdir -p $(@D)
	@echo "  CC      $<"
	@$(CC) $(CFLAGS) $(THUMB) -MMD -MP -c -o $@ $<

# Host-side unit tests (chess rules, engine, JSON, HTTP parsing)
test:
	$(MAKE) -C tests

clean:
	@echo "  CLEAN"
	@rm -rf build $(ROM)

-include $(DEPS)
