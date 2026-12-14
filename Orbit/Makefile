
VERSION_WORD := 0x00000018
VERSION_SLUG_WORD := $(shell git rev-parse --short=8 HEAD || echo FFFFFFFF)

PREFIX		?= arm-none-eabi-
NM := $(PREFIX)nm
PYTHON ?= python
export CROSS_COMPILE := $(PREFIX)
export CC
CC		:= $(PREFIX)gcc
CXX		:= $(PREFIX)g++
OBJDUMP		:= $(PREFIX)objdump
OBJCOPY		:= $(PREFIX)objcopy

COMPRESSION_RATIO ?= 4

GLOBAL_DEFINES = -D__GBA__
RESIDENT_FULL_ROM = 0x08160000
RESIDENT_COMPACT_ROM = 0x08170000
RESIDENT_FONT_ROM = 0x08178000
RESIDENT_LANGUAGE_ROM = 0x0817C000
RESIDENT_LAYOUT_FLAGS = -DRESIDENT_FULL_ROM=$(RESIDENT_FULL_ROM) \
                        -DRESIDENT_COMPACT_ROM=$(RESIDENT_COMPACT_ROM) \
                        -DRESIDENT_FONT_ROM=$(RESIDENT_FONT_ROM) \
                        -DRESIDENT_LANGUAGE_ROM=$(RESIDENT_LANGUAGE_ROM)

# BOARD can be "sd", "lite", "chis"
BOARD ?= sd

ifeq ($(BOARD),lite)
  GLOBAL_DEFINES += -DSUPERCARD_LITE_IO
  COMPRESS_FIRMWARE = 1
  MAXFSIZE = 496
  FWFLAVOUR = "Lite"
else ifeq ($(BOARD),sd)
  GLOBAL_DEFINES += -DSUPERCARD_FLASH_ADDRPERM
  BUNDLE_GBC_EMULATOR = 1
  COMPRESS_FIRMWARE = 1
  MAXFSIZE = 512
  FWFLAVOUR = "SD"
else ifeq ($(BOARD),chis)
  GLOBAL_DEFINES += -DSUPPORT_NORGAMES -DSUPERCHIS_IO -DFONTS_EXT
  BUNDLE_GBC_EMULATOR = 1
  BUNDLE_OTHER_EMULATORS = 1
  # Can't be over 2MiB (hardlimit)
  MAXFSIZE = 2048
  FWFLAVOUR = "Chis"
  ORBIT_ASSET = res/orbit.skin res/orbit.camera
  ORBIT_AUDIO_ASSETS = res/orbit.pcm
  HACK_ENHANCED_2 ?= 1
  ifeq ($(HACK_ENHANCED_2),1)
    GLOBAL_DEFINES += -DHACK_ENHANCED_2 $(RESIDENT_LAYOUT_FLAGS)
  endif
else
  $(error No valid board specified in BOARD)
endif

FWBINFILES=firmware.ewram.gba res/patches.db res/fonts.pack

ifeq ($(ENABLE_DISK_LOGGING),1)
  PAYLOADFLAGS += -DENABLE_DISK_LOGGING
endif
ifeq ($(ENABLE_EMU_LOGGING),1)
  PAYLOADFLAGS += -DENABLE_EMU_LOGGING
endif
ifeq ($(ENABLE_UART_LOGGING),1)
  PAYLOADFLAGS += -DENABLE_UART_LOGGING
endif

ifeq ($(COMPRESS_FIRMWARE),1)
  GLOBAL_DEFINES += -DCOMPRESS_FONTS -DCOMPRESS_PATCHES -DCOMPRESS_FIRMWARE
  FWBINFILES := $(addsuffix .comp,$(FWBINFILES))
endif

ifeq ($(BOARD),chis)
  # 沿用主线字体压缩，为自有补丁库留空间，扩展字库内容保持完整。
  GLOBAL_DEFINES += -DCOMPRESS_FONTS
  FWBINFILES := $(filter-out res/fonts.pack res/fonts.pack.comp,$(FWBINFILES)) res/fonts-ext.pack.comp
endif

ifeq ($(BUNDLE_GBC_EMULATOR),1)
  GLOBAL_DEFINES += -DBUNDLE_GBC_EMULATOR
  BIEMUFILES += emu/jagoombacolor_v0.5.gba.comp
endif

ifeq ($(BUNDLE_OTHER_EMULATORS),1)
  GLOBAL_DEFINES += -DBUNDLE_OTHER_EMULATOR
  BIEMUFILES += emu/pocketnes_20130701.gba.comp \
                emu/wasabigba_v0.2.4.gba.comp \
                emu/NGPGBA_v0.5.7.gba.comp \
                emu/pceadvance-v7.5-scptch.gba.comp \
                emu/smsadvance-v2.5-scptch.gba.comp emu/sfc-patches.bin
endif

BASEFLAGS=$(GLOBAL_DEFINES) -mcpu=arm7tdmi -mtune=arm7tdmi

FW_OPT := $(if $(filter chis,$(BOARD)),-Os,-O2)
CFLAGS=$(FW_OPT) -ggdb \
       $(BASEFLAGS) $(PAYLOADFLAGS) \
       -DFW_MAX_SIZE_KB=$(MAXFSIZE) -DFW_FLAVOUR="\"$(FWFLAVOUR)\"" \
       -DSC_FAST_ROM_MIRROR="use_fast_mirror()" \
       -DSD_PREERASE_BLOCKS_WRITE \
       -DVERSION_WORD="$(VERSION_WORD)" \
       -DVERSION_SLUG_WORD="0x$(VERSION_SLUG_WORD)" \
       -Wall -Isrc -I. -mthumb -flto -flto-partition=none


INGAME_CFLAGS=-Os -ggdb \
              $(BASEFLAGS) \
              -DNO_SUPERCARD_INIT \
              -DSD_PREERASE_BLOCKS_WRITE \
              -Wall -Isrc -I. \
              -mthumb -flto

DLDI_CFLAGS=-Os -ggdb \
            $(BASEFLAGS) -DSDDRV_TIMEOUT_MULT=2 \
            -DSD_PREERASE_BLOCKS_WRITE \
            -Wall -Isrc -I. \
            -mthumb -flto -fPIC

DIRECTSAVE_CFLAGS=-Os -ggdb \
                 $(BASEFLAGS) -DSDDRV_TIMEOUT_MULT=16 \
                 -DNO_SUPERCARD_INIT \
                 -Wall -Isrc -I. \
                 -marm -flto -fPIC

FATFSFILES=fatfs/diskio.c \
           fatfs/ff.c \
           fatfs/ffsystem.c \
           fatfs/ffunicode.c

DLDIFILES=src/dldi.S \
          src/dldi_driver.c \
          src/crc.c \
          src/supercard_io.S \
          src/supercard_driver.c

DIRECTSAVEFILES=src/directsaver.S \
                src/directsave_emu.c \
                src/crc.c \
                src/supercard_driver.c

MENUFILES=src/ingame.S \
          src/ingame_menu.c \
          src/rtc_state.c \
          src/cimpl.c \
          src/fonts/font_render.c \
          src/save.c \
          src/util.c \
          src/utf_util.c \
          src/fileutil.c \
          src/crc.c \
          src/nanoprintf.c \
          src/supercard_io.S \
          src/supercard_driver.c \
          ${FATFSFILES}

INFILES=src/gba_ewram_crt0.S \
        src/main.c \
        src/log.c \
        src/cimpl.c \
        src/settings.c \
        src/rtc_state.c \
        src/rtc_custom.c \
        src/loader.c \
        src/menu_layout.c \
        src/menu_overlay_profile.c \
        src/save.c \
        src/patchengine.c \
        src/patchengine_standard.c \
        src/webpatch.c \
        src/irqpatch.c \
        src/patcher.c \
        src/romcompat.c \
        src/waitscan.c \
        src/hackpatch.c \
        src/patches.S \
        src/menu.c \
        src/recent.c \
        src/cheats.c \
        src/flash.c \
        src/sha256.c \
        src/misc.c \
        src/util.c \
        src/utf_util.c \
        src/emu.c \
        src/sfc.c \
        src/fileutil.c \
        src/asmutil.S \
        src/gbahw.c \
        src/virtfs.c \
        src/flash_mgr.c \
        src/binassets.S \
        src/crc.c \
        src/nds_loader.c \
        src/dldi_patcher.c \
        src/supercard_driver.c \
        src/supercard_io.S \
        src/heapsort.c \
        src/nanoprintf.c \
        src/fonts/font_render.c \
        ${FATFSFILES}

RESIDENT_ASSETS=ingame.resident.full.stage ingame.resident.full.flash ingame.resident.compact.stage ingame.resident.compact.flash ingame.resident.fonts src/menu_resident_offsets.h
ifeq ($(BOARD),chis)
INFILES += src/xmb_audio.c
endif
ifeq ($(HACK_ENHANCED_2),1)
FWBINFILES+=$(RESIDENT_ASSETS) res/hack-enhanced-2.db src/patch_library_offsets.h
endif
all:	$(ORBIT_ASSET) $(ORBIT_AUDIO_ASSETS) $(FWBINFILES) $(BIEMUFILES) directsave.payload ingame_trampoline.payload cheat_import.payload
	# Wrap the firmware around a ROM->EWRAM loader
	$(CC) $(CFLAGS) -o firmware.elf rom_boot.S -T ldscripts/gba_romboot.ld -nostartfiles -nostdlib -Wl,--defsym,MAX_FLASH_SIZE=$(MAXFSIZE)K
	$(OBJCOPY) --output-target=binary firmware.elf superfw.gba
	# Fix the header/checksum.
	$(PYTHON) tools/fw-fixer.py superfw.gba
	cp superfw.gba superfw.fw

ifeq ($(BOARD),chis)
FWMENUASSETS=ingamemenu.head ingamemenu.compact.head ingamemenu.compact.flash menu_flash_fetch.bin src/menu_flash_offsets.h
ifeq ($(HACK_ENHANCED_2),1)
FWMENUASSETS+=$(RESIDENT_ASSETS)
NOR_MENU_ELF=ingame.resident.full.elf
endif
else
FWMENUASSETS=ingamemenu.payload
endif

firmware.ewram.gba: Makefile src/xmb_menu.inc src/xmb_settings.inc src/orbit.inc $(INFILES) src/vblank_bridge.h src/menu_overlay_profiles.h src/sfc_core_layout.h $(FWMENUASSETS) superfw.dldi.payload directsave.payload ingame_trampoline.payload ingame_nor_scatter.payload rtc_custom.payload src/rtc_custom_identities.h src/rtc_state.h src/autogen/messages_data.h src/autogen/sighash.h src/hack_save_signatures.h src/rtc_speed.h ldscripts/gba_ewram.ld.i
	# Build the actual firmware image
	$(CC) $(CFLAGS) -o firmware.ewram.elf $(INFILES) -T ldscripts/gba_ewram.ld.i -nostartfiles -Wl,-Map=firmware.ewram.map -Wl,--print-memory-usage -fno-builtin
	$(OBJCOPY) --output-target=binary firmware.ewram.elf firmware.ewram.gba

superfw.dldi.payload:	$(DLDIFILES)
	# Build in-game menu
	$(CC) $(DLDI_CFLAGS) -o superfw.dldi.elf $(DLDIFILES) -T ldscripts/gba_dldi.ld \
			-nostartfiles -fno-builtin -Wl,-Map=superfw.dldi.map -Wl,--print-memory-usage
	$(OBJCOPY) --output-target=binary superfw.dldi.elf superfw.dldi.payload

directsave.payload:	$(DIRECTSAVEFILES)
	$(CC) $(DIRECTSAVE_CFLAGS) -o directsave.elf $(DIRECTSAVEFILES) -T ldscripts/gba_directsave.ld \
			-nostartfiles -fno-builtin -Wl,-Map=directsave.map -Wl,--print-memory-usage
	$(OBJCOPY) --output-target=binary directsave.elf directsave.payload

ingamemenu.payload:	$(MENUFILES) src/ingame.h src/autogen/menu_messages.h src/rtc_speed.h ldscripts/gba_ingame.ld
	# Build in-game menu
	# 控制代码展开，使主线更新后的菜单继续使用现有 ROM 预留布局。
	$(CC) $(INGAME_CFLAGS) -fno-inline-functions-called-once -o ingamemenu.elf $(MENUFILES) -T ldscripts/gba_ingame.ld \
			-nostartfiles -fno-builtin -Wl,-Map=firmware.ingame.map -Wl,--print-memory-usage
	$(OBJCOPY) --output-target=binary ingamemenu.elf ingamemenu.payload

ingamemenu.compact.raw: src/menu_messages_compact.h src/menu_format.c $(MENUFILES) src/ingame.h src/menu_compact_render.h src/autogen/menu_messages.h src/rtc_speed.h ldscripts/gba_ingame.ld
	$(CC) $(INGAME_CFLAGS) -fno-tree-sra -DCOMPACT_INGAME_MENU -o ingamemenu.compact.elf $(subst src/nanoprintf.c,src/menu_format.c,$(MENUFILES)) -Wl,--defsym,IGM_EWRAM_LIMIT=35K -Wl,--defsym,IGM_SPILL_LIMIT=33K -T ldscripts/gba_ingame.ld \
		-nostartfiles -fno-builtin -Wl,-Map=firmware.ingame.compact.map -Wl,--print-memory-usage
	$(OBJCOPY) --output-target=binary ingamemenu.compact.elf ingamemenu.compact.raw

RESIDENT_LINK=src/menu_resident.S src/ingame.h src/autogen/menu_messages.h src/menu_messages_compact.h ldscripts/gba_ingame_resident.ld Makefile

ingame.resident.full.elf: $(MENUFILES) $(RESIDENT_LINK)
	$(CC) $(INGAME_CFLAGS) -DRESIDENT_IGM -fno-inline-functions-called-once -o $@ $(MENUFILES) -T ldscripts/gba_ingame_resident.ld \
		-Wl,--defsym,IGM_FLASH_BASE=$(RESIDENT_FULL_ROM) -nostartfiles -fno-builtin -Wl,-Map=ingame.resident.full.map

ingame.resident.compact.elf: $(MENUFILES) src/menu_format.c src/menu_compact_render.h $(RESIDENT_LINK)
	$(CC) $(INGAME_CFLAGS) -DRESIDENT_LANGUAGE_ROM=$(RESIDENT_LANGUAGE_ROM) -DRESIDENT_IGM -DCOMPACT_INGAME_MENU -fno-tree-sra -o $@ $(subst src/nanoprintf.c,src/menu_format.c,$(MENUFILES)) -T ldscripts/gba_ingame_resident.ld \
		-Wl,--defsym,IGM_FLASH_BASE=$(RESIDENT_COMPACT_ROM) -nostartfiles -fno-builtin -Wl,-Map=ingame.resident.compact.map

$(RESIDENT_ASSETS) &: ingame.resident.full.elf ingame.resident.compact.elf tools/build_resident_menu.py res/fonts-ext.pack
	$(PYTHON) tools/build_resident_menu.py

res/hack-enhanced-2.db src/patch_library_offsets.h &: res/patches.db res/hackpatches.db
	$(PYTHON) -c "from pathlib import Path; p=Path('res/patches.db').read_bytes(); Path('res/hack-enhanced-2.db').write_bytes(p+Path('res/hackpatches.db').read_bytes()); Path('src/patch_library_offsets.h').write_text('#define HACK2_BASE_DB_SIZE %d\n' % len(p))"

ingamemenu.head ingamemenu.body ingamemenu.size.S ingamemenu.compact.head ingamemenu.compact.body ingamemenu.compact.size.S ingamemenu.compact.payload ingame_nor_scatter.payload ingamemenu.compact.flash menu_flash_fetch.bin src/menu_flash_offsets.h &: ingamemenu.payload ingamemenu.compact.raw $(NOR_MENU_ELF) src/ingame_nor_scatter.S src/menu_flash_fetch.S tools/build_menu_assets.py
	$(PYTHON) tools/build_menu_assets.py $(NOR_MENU_ELF)

src/vblank_bridge.h: src/vblank_bridge.S tools/build_vblank_bridge.py
	$(PYTHON) tools/build_vblank_bridge.py

cheat_import.payload cheat_runtime.payload &: $(wildcard src/cheat_formats/*) src/cheats.h tools/build_cheat_engine.py
	$(PYTHON) tools/build_cheat_engine.py

ingame_trampoline.payload:	src/ingame_trampoline.S
	$(CC) $(BASEFLAGS) -nostartfiles -T ldscripts/gba_ingametramp.ld -o ingame_trampoline.elf src/ingame_trampoline.S
	$(OBJCOPY) --output-target=binary ingame_trampoline.elf ingame_trampoline.payload

src/autogen/messages_data.h:	res/messages.py
	mkdir -p src/autogen
	$(PYTHON) res/messages.py h main > $@

src/menu_messages_compact.h: src/autogen/menu_messages.h tools/build_compact_menu_text.py
	$(PYTHON) tools/build_compact_menu_text.py
	$(PYTHON) tools/build_menu_font_index.py

src/autogen/menu_messages.h:	res/messages.py
	mkdir -p src/autogen
	$(PYTHON) res/messages.py h menu > $@

src/autogen/sighash.h:	src/save_signatures.h tools/gensighash.py
	mkdir -p src/autogen
	$(PYTHON) tools/gensighash.py $< --max-ops=1 > $@

firmware.ewram.gba.comp:	firmware.ewram.gba ./upkr.elf
	./upkr.elf -l $(COMPRESSION_RATIO) $< $@

%.gba.comp:	%.gba.bin ./upkr.elf
	./upkr.elf -l $(COMPRESSION_RATIO) $< $@

rtc_custom.payload: src/rtc_custom.S src/patches.S tools/build_rtc_custom_payload.py
	$(PYTHON) tools/build_rtc_custom_payload.py

%.db.comp:	%.db ./upkr.elf
	./upkr.elf -l $(COMPRESSION_RATIO) $< $@

%.pack.comp:	%.pack apultra.elf
	./apultra.elf $< $@

ldscripts/gba_ewram.ld.i: ldscripts/gba_ewram.ld ldscripts/validate.inc

%.ld.i:	%.ld
	$(CC) -E -P -x c $< -o $@

apultra.elf:	tools/apultra.cc
	g++ -std=c++20 -O3 $< -o $@

upkr.elf:	tools/upkr.cc
	g++ -o $@ $< -O3 -ffast-math

clean:
	rm -f ldscripts/*.i *.gba *.fw *.elf *.payload *.map res/*.comp emu/*.comp *.comp src/autogen/menu_messages.h src/autogen/messages_data.h src/autogen/sighash.h

