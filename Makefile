# Makefile — параллельная сборка мультисистемного эмулятора H3 (замена build.sh).
# Использование:
#   make            — собрать build/h3_bare.bin (+ копию в корень h3_bare.bin)
#   make -j$(nproc) — параллельно, на многоядерной машине ~15 сек
#   make clean      — удалить build/
#   make sd         — собрать SD-образ build/h3_bare.img
#   make fel        — залить через sunxi-fel
#   make help       — справка
#
# r1155 (E10): зависимости от заголовков отслеживаются (-MMD -MP, файлы
# build/*.d подключаются в конце). После правки .h достаточно make; clean
# нужен для смены тулчейна/флагов или после правки самого Makefile.

TOP      := $(dir $(abspath $(lastword $(MAKEFILE_LIST))))
BUILD    := $(patsubst %/,%,$(TOP))/build
BIN      := $(BUILD)/h3_bare.bin
ELF      := $(BUILD)/h3_bare.elf
IMG      := $(BUILD)/h3_bare.img

# Дефолтная цель — сборка прошивки (не первый попавшийся каталог)
.DEFAULT_GOAL := all

# ---- Тулчейн ----
PREFIX := $(if $(shell command -v arm-none-eabi-gcc 2>/dev/null),arm-none-eabi-,arm-linux-gnueabihf-)
CC   := $(PREFIX)gcc
CXX  := $(PREFIX)g++
AS   := $(PREFIX)gcc
LD   := $(PREFIX)g++
OBJCOPY := $(PREFIX)objcopy

# ---- Общие флаги ----
# r1155 (E10): DEPFLAGS добавляется к каждому набору флагов компиляции;
# .d-файлы складываются в build/ и подключаются одним -include в конце.
DEPFLAGS := -MMD -MP
CFLAGS := -mcpu=cortex-a7 -mfpu=neon -mfloat-abi=softfp -marm
CFLAGS += -ffreestanding -Wall -Wextra -O2 -DORANGE_PI_ONE -DALLWINNER_BARE_METAL -DNDEBUG
# r1822: вендорные порты (Musashi, FCEUMM, Lynx, PXT, GW) — неиспользуемые
# параметры/переменные и вложенные комментарии; наш код по ним чист.
CFLAGS += -Wno-unused-parameter -Wno-unused-variable -Wno-comment
# r1822: вендорные порты — сравнения знаков, скобки, const на MMIO-кастах;
# вендор FBNeo эти же флаги уже глушит точечно (см. CPS1_* выше).
CFLAGS += -Wno-sign-compare -Wno-parentheses -Wno-ignored-qualifiers
# r1822: вендорные порты — misleading-indentation, неполные инициализаторы,
# format/int-конверсии в отладочных printf.
CFLAGS += -Wno-misleading-indentation -Wno-missing-field-initializers \
	-Wno-format
# r1850: int-conversion/implicit-int/old-style-definition действуют только для C —
# g++ на них ругался «valid for C/ObjC but not for C++» на каждом C++ файле.
# Отдельная группа для C-компиляции; CXXFLAGS её отфильтровывает.
C_ONLY_WARN := -Wno-int-conversion -Wno-implicit-int -Wno-old-style-definition
CFLAGS += $(C_ONLY_WARN)
# r1822: старый K&R-стиль в портах (mcume, bk, atari800, frodo): неявный int,
# старые определения функций, fallthrough в switch.
CFLAGS += -Wno-implicit-fallthrough
CFLAGS += $(DEPFLAGS)
# r1359: отладочные boot-трассы (LPAE-дампы, перечисление USB-устройств,
# геометрия FAT и т.п.) компилируются только при make BOOT_VERBOSE=1.
# В релизе (0) на успехе UART молчит: остаются только ошибки.
BOOT_VERBOSE ?= 0
CFLAGS += -DBOOT_VERBOSE=$(BOOT_VERBOSE)
INCLUDES := -I$(TOP)h3_bare/include -I$(TOP)h3_bare/cores \
	-I$(TOP)h3_bare/cores/gpgx/core -I$(TOP)h3_bare/cores/gpgx/libretro_inc \
	-I$(TOP)h3_bare/cores/gpgx/core/z80 -I$(TOP)h3_bare/cores/gpgx/core/m68k \
	-I$(TOP)h3_bare/cores/gpgx/core/ntsc -I$(TOP)h3_bare/cores/gpgx/core/sound \
	-I$(TOP)h3_bare/cores/gpgx/core/input_hw -I$(TOP)h3_bare/cores/gpgx/core/cart_hw \
	-I$(TOP)h3_bare/cores/gpgx/core/cart_hw/svp -I$(TOP)h3_bare/cores/gpgx/core/cd_hw \
	-I$(TOP)h3_bare/cores/fceumm -I$(TOP)h3_bare/cores/fceumm/inc \
	-I$(TOP)h3_bare/cores/fceumm/input -I$(TOP)h3_bare/cores/fceumm/boards \
	-I$(TOP)h3_bare/cores/fceumm/palettes -I$(TOP)h3_bare/cores/fceumm/fir \
	-I$(TOP)h3_bare/cores/mcume -I$(TOP)h3_bare/cores/a7800 -I$(TOP)h3_bare/cores/a5200 \
	-I$(TOP)h3_bare/cores/gameboy -I$(TOP)h3_bare/cores/portfolio -I$(TOP)h3_bare/cores/lynx \
	-I$(TOP)h3_bare/cores/ngp -I$(TOP)h3_bare/cores/gba_sp \
	-I$(TOP)h3_bare/src -I$(TOP)h3_bare/platform/fb
SNES_INCLUDES := -I$(TOP)h3_bare/cores/snes -I$(TOP)h3_bare/cores/snes/libretro-common/include $(INCLUDES)
CXXFLAGS := $(filter-out $(C_ONLY_WARN),$(CFLAGS)) -fno-exceptions -fno-rtti -fno-threadsafe-statics
# r1822: GPGX (C++17) использует register в custom.cpp — только для C++.
CXXFLAGS += -Wno-register

# Пер-ядровые флаги
FCEUMM_CFLAGS := $(CFLAGS) -DFRONTEND_SUPPORTS_RGB565 -DFCEU_VERSION_NUMERIC=9900
GBFLAGS       := $(CFLAGS) -std=gnu99 -DPRIu64=\"llu\" -DPRIx64=\"llx\" -DPRId64=\"lld\"
# SNES (Snes9x2005): LAGFIX — ОПЦИЯ, дефолт ВЫКЛ (как в эталоне libretro-snes9x2005).
# При LAGFIX-выходе (finishedFrame) пропускаются S9xPackStatus()/S9xAPUPackStatus()
# — статусы не пакетируются, неточность SPC700-звука/HDMA-таймингов.
# Не-LAGFIX ветка выдаёт ровно один кадр за S9xMainLoop() (выход по SCAN_KEYS_FLAG
# на последнем сканлайне), host на это и рассчитан (snes_host.cpp).
# Включить: make SNES_LAGFIX=1
SNES_LAGFIX ?= 0
SNES_CFLAGS := $(CFLAGS) -DLOAD_FROM_MEMORY -DHAVE_NO_LANGEXTRA -Wno-incompatible-pointer-types
ifeq ($(SNES_LAGFIX),1)
SNES_CFLAGS += -DLAGFIX
endif
GPGX_CFLAGS   := $(CFLAGS) -DLSB_FIRST -DBYTE_ORDER=LITTLE_ENDIAN -DMAXROMSIZE=16777216 -DUSE_16BPP_RENDERING -DFRONTEND_SUPPORTS_RGB565

# ---- Авто-генерация списков объектов ----
OBJ  := $(BUILD)/startup.o
OBJ  += $(BUILD)/resampler44.o
OBJ  += $(addprefix $(BUILD)/,$(addsuffix .o,menu rom_browser disk_swap settings sd fat usb_ohci usb_kbd usb_msd usb_hc fb_text led emu cheatdb sega_pad btn_pad remap i2s tft_drv wifi_net wifi_layer wpa_crypto net_tcp net_ftp))
OBJ  += $(addprefix $(BUILD)/,$(addsuffix .o,system_atari_h3 system_a7800_h3 system_a5200_h3 gameboy_host gameboy_stubs lynx_host snes_host snes_compat gpgx_host gpgx_missing gp_cheats))
OBJ  += $(BUILD)/gba_mgba_host.o
OBJ  += $(BUILD)/gba_bios_data.o
OBJ  += $(addprefix $(BUILD)/,$(addsuffix .o,mgba_gba_audio mgba_gba_bios mgba_gba_cheats mgba_gba_core mgba_gba_dma mgba_gba_gba mgba_gba_hle-bios mgba_gba_input mgba_gba_io mgba_gba_memory mgba_gba_overrides mgba_gba_savedata mgba_gba_serialize mgba_gba_sharkport mgba_gba_sio mgba_gba_timer mgba_gba_video mgba_gba_cart_ereader mgba_gba_cart_gpio mgba_gba_cart_matrix mgba_gba_cart_unlicensed mgba_gba_cart_vfame mgba_gba_cheats_codebreaker mgba_gba_cheats_gameshark mgba_gba_cheats_parv3 mgba_gba_renderers_cache-set mgba_gba_renderers_common mgba_gba_renderers_gl mgba_gba_renderers_software-bg mgba_gba_renderers_software-mode0 mgba_gba_renderers_software-obj mgba_gba_renderers_video-software mgba_gba_sio_gbp mgba_arm_arm mgba_arm_decoder-arm mgba_arm_decoder-thumb mgba_arm_decoder mgba_arm_isa-arm mgba_arm_isa-thumb mgba_core_bitmap-cache mgba_core_cache-set mgba_core_cheats mgba_core_config mgba_core_core mgba_core_directories mgba_core_input mgba_core_interface mgba_core_library mgba_core_lockstep mgba_core_log mgba_core_map-cache mgba_core_mem-search mgba_core_rewind mgba_core_serialize mgba_core_sync mgba_core_thread mgba_core_tile-cache mgba_core_timing mgba_util_audio-buffer mgba_util_audio-resampler mgba_util_circle-buffer mgba_util_configuration mgba_util_convolve mgba_util_crc32 mgba_util_elf-read mgba_util_formatting mgba_util_gbk-table mgba_util_geometry mgba_util_gui mgba_util_hash mgba_util_image mgba_util_interpolator mgba_util_md5 mgba_util_memory mgba_util_patch-fast mgba_util_patch-ips mgba_util_patch-ups mgba_util_patch mgba_util_ring-fifo mgba_util_sfo mgba_util_sha1 mgba_util_string mgba_util_table mgba_util_text-codec mgba_util_vector mgba_util_vfs mgba_util_vfs_vfs-fifo mgba_util_vfs_vfs-lzma mgba_util_vfs_vfs-mem mgba_gb_audio mgba_third-party_inih_ini))
OBJ  += $(addprefix $(BUILD)/,$(addsuffix .o,portfolio_system portfolio_cpu portfolio_i8253 portfolio_i8259))
OBJ  += $(addprefix $(BUILD)/,$(addsuffix .o,uart printf libc_min main cxx_runtime udelay h3_hs_timer h3_ccu h3 h3_smp h3_de2 h3_hdmi dw_hdmi h3_lcd gic))
OBJ  += $(BUILD)/coleco_bios.o
OBJ  += $(addprefix $(BUILD)/,$(addsuffix .o,h3_sdc fw_blob))


# MCUME (старый A2600, x2600/PocketVCS — заменён Stella, не вызывается)
MCUME := $(TOP)h3_bare/cores/mcume
OBJ  += $(foreach fn,Vcsemu Vmachine Raster Table Display Collision Tiasound Options Keyboard Exmacro,$(BUILD)/mcume_$(fn).o)
OBJ  += $(foreach fn,Cpu Memory,$(BUILD)/mcume_$(fn).o)

# A2600 (Stella 2014 libretro-порт, r1525 — замена MCUME)
# Ядро: emucore (TIA/M6502/M6532/Cart*), common (Base/Sound), стабы OSystem.
# Host-слой a2600_host.cpp — точку входа emu_run_a2600, GSU-рендер, ввод, звук.
A2600 := $(TOP)h3_bare/cores/a2600
A2600_INC := -I$(A2600) -I$(A2600)/emucore -I$(A2600)/common -I$(A2600)/stubs -I$(A2600)/libretro_inc
# Stella — C++ c std::string/iostream (как Gearcoleco): БЕЗ -ffreestanding,
# иначе newlib в freestanding-режиме блокирует iostream/sstream/iomanip.
# Исключения ВЫКЛЮЧЕНЫ (-fno-exceptions, как у всех ядер): вендорские
# try/catch в Cart*.cxx убраны (r1525) — иначе libstdc++ тянет locale/cxx11-
# inst в .bss и он перекрывает CPS ZIP_BUF_BIG (0x44C00000).
# THUMB_SUPPORT: включает гостевой ARM-интерпретатор Thumbulator для ARM-
# картриджей (DPC+/CDF/BUS/AR). Эталон stella2014-libretro собирает её с
# -DTHUMB_SUPPORT (Makefile:680-681); без неё runArm() — no-op и ARM-игры
# не исполняются (аудит r1542). Флаг вплоть до r1541 отсутствовал.
A2600_CXXFLAGS := -mcpu=cortex-a7 -mfpu=neon -mfloat-abi=softfp -marm $(DEPFLAGS)
A2600_CXXFLAGS += -Wall -Wextra -O2 -fno-exceptions -fno-rtti -fno-threadsafe-statics
A2600_CXXFLAGS += -Wno-unused-parameter -DTHUMB_SUPPORT
A2600_BONES := Base.cxx Sound.cxx
A2600_EMU := $(foreach f,$(wildcard $(A2600)/emucore/*.cxx),$(BUILD)/a26e_$(notdir $(f:.cxx=.o)))
A2600_OBJS := $(BUILD)/a2600_host.o $(BUILD)/a2600_compat.o $(addprefix $(BUILD)/a26c_,$(notdir $(A2600_BONES:.cxx=.o)))
A2600_OBJS += $(filter-out %Thumbulator.o,$(A2600_EMU)) $(BUILD)/a26_thumbulator.o
OBJ  += $(A2600_OBJS)
OBJ  += $(BUILD)/a2600_renamed.stamp
# r1534: таблица типов контроллеров A2600 (paddle/keypad) — хост-код, не
# Stella; линкуется после ядра, чтобы не сдвигать USB-объекты.
OBJ  += $(BUILD)/a2600_ctrl.o
$(BUILD)/a2600_ctrl.o: $(TOP)h3_bare/cores/a2600_ctrl.c $(TOP)h3_bare/cores/a2600_ctrl.h | $(BUILD)
	$(CC) $(CFLAGS) $(A2600_INC) $(INCLUDES) -c -o $@ $<
$(BUILD)/a2600_host.o: $(TOP)h3_bare/cores/a2600_host.cpp | $(BUILD)
	$(CXX) $(A2600_CXXFLAGS) $(A2600_INC) $(INCLUDES) -c -o $@ $<
# Только rfgetc: остальные rf* уже в libretro-common проекта (r1525).
$(BUILD)/a2600_compat.o: $(TOP)h3_bare/cores/a2600_compat.c | $(BUILD)
	$(CC) $(CFLAGS) $(A2600_INC) $(INCLUDES) -c -o $@ $<
$(BUILD)/a26c_%.o: $(A2600)/common/%.cxx | $(BUILD)
	$(CXX) $(A2600_CXXFLAGS) $(A2600_INC) -c -o $@ $<
$(BUILD)/a26e_%.o: $(A2600)/emucore/%.cxx | $(BUILD)
	$(CXX) $(A2600_CXXFLAGS) $(A2600_INC) -c -o $@ $<
$(BUILD)/a26_thumbulator.o: $(A2600)/emucore/Thumbulator.c | $(BUILD)
	$(CC) $(CFLAGS) $(A2600_INC) -DTHUMB_SUPPORT -c -o $@ $<
# r1525: переименование C++-символов Stella суффиксом _a26 — иначе дубли
# Cartridge/System/Settings и др. с Gearcoleco (gc_Cartridge.o) склеиваются
# --allow-multiple-definition в РАЗНЫЕ тела (порча кучи, r0.193-грабли).
$(BUILD)/a2600_renamed.stamp: $(A2600_OBJS) $(TOP)h3_bare/cores/a2600_rename.sh | $(BUILD)
	$(TOP)h3_bare/cores/a2600_rename.sh $(BUILD) $(A2600_OBJS)
	@touch $@

# A7800
A7800 := $(TOP)h3_bare/cores/a7800
OBJ  += $(foreach fn,ProSystem Sally Maria Memory Cartridge Pokey Riot Tia Region Bios Palette,$(BUILD)/a7800_$(fn).o)

# A5200
A5200 := $(TOP)h3_bare/cores/a5200
OBJ  += $(addprefix $(BUILD)/,a5200_atari5200.o)
OBJ  += $(foreach fn,antic cpu crc32 gtia pokey pokeysnd,$(BUILD)/a5200_$(fn).o)

# Game Boy
GB := $(TOP)h3_bare/cores/gameboy
OBJ  += $(foreach fn,emulator memory joypad,$(BUILD)/gb_$(fn).o)

# Lynx
LYNX := $(TOP)h3_bare/cores/lynx
OBJ  += $(foreach fn,system mikie susie cart memmap eeprom rom ram lynxdec,$(BUILD)/lynx_$(fn).o)
OBJ  += $(addprefix $(BUILD)/,lynx_blip_buffer.o lynx_blip_stereo.o)

# NGP
NGP := $(TOP)h3_bare/cores/ngp
OBJ  += $(addprefix $(BUILD)/,ngp_host.o ngp_main.o ngp_memory.o ngp_graphics.o ngp_tlcs900h.o ngp_z80.o ngp_flash.o ngp_neopopsound.o ngp_sound.o ngp_ngpBios.o ngp_input.o ngp_neopop_blip.o)

# Game & Watch / Электроника (murmulator SM5xx core, r1544)
# Ядро: cpus (SM500/SM5A/SM510/SM511) + system (gw_system/gw_graphic/gw_romloader).
# Host: gw_host.cpp — emu_run_gw, ресемпл звука, палитра фона -> EMU_FB 320x240.
# Ядро — чистый C (murmulator), объекты НЕ переименовываются: глобальных
# коллизий с проектом нет (проверено аудитом r1544).
GW := $(TOP)h3_bare/cores/gw
GW_INC := -I$(GW) -I$(GW)/cpus -I$(GW)/system
GW_C  := $(addprefix $(BUILD)/gw_,sm500core.o sm500op.o sm510base.o sm510core.o sm510op.o sm511core.o sm5acore.o system.o graphic.o romloader.o)
OBJ  += $(addprefix $(BUILD)/,gw_host.o)
OBJ  += $(GW_C)

# ---- PC Engine / TurboGrafx (Beetle PCE Fast / mednafen_pce_fast, HuCard) ----
# Враппер (libretro.c) + движок vendored в h3_bare/cores/pce_fast/.
# Host-слой (pce_host.c) — наш thin libretro-frontend (видео/ввод, без звука).
# CD не поддерживается (pce_stubs.c глушит CD/libretro-common символы).
# Коллизия log_cb с MSX снята objcopy-переименованием в pce_log_cb.
PCE      := $(TOP)h3_bare/cores/pce_fast
PCE_INC  := -I$(PCE) -I$(PCE)/libretro_inc \
	-I$(PCE)/mednafen -I$(PCE)/mednafen/include -I$(PCE)/mednafen/hw_sound \
	-I$(PCE)/mednafen/hw_cpu -I$(PCE)/mednafen/hw_misc -I$(PCE)/mednafen/pce_fast
PCE_CFLAGS := $(CFLAGS) -DINLINE=inline -DMEDNAFEN_VERSION_NUMERIC=931 -DSTDC_HEADERS \
	-D__STDC_LIMIT_MACROS -D__LIBRETRO__ -D_LOW_ACCURACY_ -DFRONTEND_SUPPORTS_RGB565 \
	'-DPRId64="lld"' '-DPRIu64="llu"' '-DPRIx64="llx"' '-DPRIX64="llX"'
PCE_TOP  := general file settings state mempatcher okiadpcm cdstream mednafen-endian
PCE_PF   := huc6280 input psg vdc
PCE_OBJ  := $(addprefix $(BUILD)/pce_m_,$(addsuffix .o,$(PCE_TOP)))
PCE_OBJ  += $(addprefix $(BUILD)/pce_pf_,$(addsuffix .o,$(PCE_PF)))
PCE_OBJ  += $(BUILD)/pce_ac.o $(BUILD)/pce_blip.o $(BUILD)/pce_wrap.o $(BUILD)/pce_host.o $(BUILD)/pce_stubs.o
OBJ      += $(PCE_OBJ)
$(BUILD)/pce_m_%.o: $(PCE)/mednafen/%.c | $(BUILD)
	$(CC) $(PCE_CFLAGS) $(PCE_INC) $(INCLUDES) -c -o $@ $<
$(BUILD)/pce_pf_%.o: $(PCE)/mednafen/pce_fast/%.c | $(BUILD)
	$(CC) $(PCE_CFLAGS) $(PCE_INC) $(INCLUDES) -c -o $@ $<
$(BUILD)/pce_ac.o: $(PCE)/mednafen/hw_misc/arcade_card/arcade_card.c | $(BUILD)
	$(CC) $(PCE_CFLAGS) $(PCE_INC) $(INCLUDES) -c -o $@ $<
$(BUILD)/pce_blip.o: $(PCE)/mednafen/sound/Blip_Buffer.c | $(BUILD)
	$(CC) $(PCE_CFLAGS) $(PCE_INC) $(INCLUDES) -c -o $@ $<
$(BUILD)/pce_wrap.o: $(PCE)/libretro.c | $(BUILD)
	$(CC) $(PCE_CFLAGS) $(PCE_INC) $(INCLUDES) -c -o $@.tmp $<
	$(OBJCOPY) --redefine-sym log_cb=pce_log_cb $@.tmp $@; rm -f $@.tmp
$(BUILD)/pce_host.o: $(TOP)h3_bare/cores/pce_host.c | $(BUILD)
	$(CC) $(PCE_CFLAGS) $(PCE_INC) $(INCLUDES) -c -o $@ $<
$(BUILD)/pce_stubs.o: $(TOP)h3_bare/cores/pce_stubs.c | $(BUILD)
	$(CC) $(PCE_CFLAGS) $(PCE_INC) $(INCLUDES) -c -o $@ $<
.PHONY: pce-obj
pce-obj: $(PCE_OBJ)

# ---- ZX Spectrum (Fuse / fuse-libretro) ----
# Vendored в h3_bare/cores/fuse/ (fuse + libspectrum + vendored libretro-common).
# libretro-API и libretro-common символы collide с PCE — objcopy переименовывает
# их в fuse_* (fuse_rename.sh) согласованно во всех fuse-объектах.
FUSE_ROOT := $(TOP)h3_bare/cores/fuse
FUSE_REL := bzip2/blocksort.c bzip2/bzlib.c bzip2/compress.c bzip2/crctable.c bzip2/decompress.c \
 bzip2/huffman.c bzip2/randtable.c deps/libretro-common/compat/compat_posix_string.c \
 deps/libretro-common/compat/compat_strcasestr.c deps/libretro-common/compat/compat_strl.c \
 deps/libretro-common/compat/fopen_utf8.c deps/libretro-common/encodings/encoding_utf.c \
 deps/libretro-common/file/file_path.c deps/libretro-common/file/file_path_io.c \
 deps/libretro-common/lists/string_list.c deps/libretro-common/streams/file_stream.c \
 deps/libretro-common/string/stdstring.c deps/libretro-common/time/rtime.c \
 deps/libretro-common/vfs/vfs_implementation.c fuse/debugger/breakpoint.c fuse/debugger/command.c \
 fuse/debugger/commandl.c fuse/debugger/commandy.c fuse/debugger/debugger.c \
 fuse/debugger/disassemble.c fuse/debugger/event.c fuse/debugger/expression.c \
 fuse/debugger/system_variable.c fuse/debugger/variable.c fuse/display.c fuse/event.c \
 fuse/infrastructure/startup_manager.c fuse/input.c fuse/keyboard.c fuse/loader.c fuse/machine.c \
 fuse/machines/machines_periph.c fuse/machines/pentagon1024.c fuse/machines/pentagon512.c \
 fuse/machines/pentagon.c fuse/machines/scorpion.c fuse/machines/spec128.c fuse/machines/spec16.c \
 fuse/machines/spec48.c fuse/machines/spec48_ntsc.c fuse/machines/specplus2a.c \
 fuse/machines/specplus2.c fuse/machines/specplus3.c fuse/machines/specplus3e.c \
 fuse/machines/spec_se.c fuse/machines/tc2048.c fuse/machines/tc2068.c fuse/machines/ts2068.c \
 fuse/memory_pages.c fuse/mempool.c fuse/module.c fuse/periph.c fuse/peripherals/ay.c \
 fuse/peripherals/covox.c fuse/peripherals/dck.c fuse/peripherals/disk/beta.c \
 fuse/peripherals/disk/crc.c fuse/peripherals/disk/didaktik.c fuse/peripherals/disk/disciple.c \
 fuse/peripherals/disk/disk.c fuse/peripherals/disk/fdd.c fuse/peripherals/disk/opus.c \
 fuse/peripherals/disk/plusd.c fuse/peripherals/disk/trdos.c fuse/peripherals/disk/upd_fdc.c \
 fuse/peripherals/disk/wd_fdc.c fuse/peripherals/flash/am29f010.c fuse/peripherals/fuller.c \
 fuse/peripherals/ide/divide.c fuse/peripherals/ide/divmmc.c fuse/peripherals/ide/divxxx.c \
 fuse/peripherals/ide/ide.c fuse/peripherals/ide/simpleide.c fuse/peripherals/ide/zxatasp.c \
 fuse/peripherals/ide/zxcf.c fuse/peripherals/ide/zxmmc.c fuse/peripherals/if1.c \
 fuse/peripherals/if2.c fuse/peripherals/joystick.c fuse/peripherals/kempmouse.c \
 fuse/peripherals/melodik.c fuse/peripherals/multiface.c fuse/peripherals/printer.c \
 fuse/peripherals/scld.c fuse/peripherals/sound/sp0256.c fuse/peripherals/sound/uspeech.c \
 fuse/peripherals/speccyboot.c fuse/peripherals/specdrum.c fuse/peripherals/spectranet.c \
 fuse/peripherals/ttx2000s.c fuse/peripherals/ula.c fuse/peripherals/usource.c \
 fuse/phantom_typist.c fuse/pokefinder/pokefinder.c fuse/pokefinder/pokemem.c fuse/psg.c \
 fuse/rectangle.c fuse/rzx.c fuse/slt.c fuse/sound/blipbuffer.c fuse/sound.c fuse/spectrum.c \
 fuse/svg.c fuse/tape.c fuse/timer/native.c fuse/timer/timer.c fuse/uidisplay.c fuse/uimedia.c \
 fuse/unittests/unittests.c fuse/z80/z80.c fuse/z80/z80_debugger_variables.c fuse/z80/z80_ops.c \
 libspectrum/buffer.c libspectrum/bzip2.c libspectrum/creator.c libspectrum/crypto.c \
 libspectrum/csw.c libspectrum/dck.c libspectrum/ide.c libspectrum/libspectrum.c \
 libspectrum/memory.c libspectrum/microdrive.c libspectrum/mmc.c libspectrum/myglib/garray.c \
 libspectrum/myglib/ghash.c libspectrum/myglib/gslist.c libspectrum/plusd.c libspectrum/pzx_read.c \
 libspectrum/rzx.c libspectrum/sna.c libspectrum/snap_accessors.c libspectrum/snapshot.c \
 libspectrum/snp.c libspectrum/sp.c libspectrum/symbol_table.c libspectrum/szx.c libspectrum/tap.c \
 libspectrum/tape_accessors.c libspectrum/tape_block.c libspectrum/tape.c libspectrum/tape_set.c \
 libspectrum/timings.c libspectrum/tzx_read.c libspectrum/tzx_write.c libspectrum/utilities.c \
 libspectrum/warajevo_read.c libspectrum/wav.c libspectrum/z80.c libspectrum/z80em.c \
 libspectrum/zip.c libspectrum/zlib.c libspectrum/zxs.c src/compat/dir.c src/compat/display.c \
 src/compat/fat.c src/compat/file.c src/compat/joystick.c src/compat/keyboard.c src/compat/mouse.c \
 src/compat/osname.c src/compat/paths.c src/compat/sound.c src/compat/timer.c src/compat/ui.c \
 src/coreopt.c src/fuse/fuse.c src/fuse/options_enumerate.c src/fuse/settings.c src/fuse/snapshot.c \
 src/fuse/ui.c src/fuse/utils.c src/libretro.c src/missing.c src/version.c zlib/adler32.c \
 zlib/compress.c zlib/crc32.c zlib/deflate.c zlib/gzclose.c zlib/gzlib.c zlib/gzread.c \
 zlib/gzwrite.c zlib/infback.c zlib/inffast.c zlib/inflate.c zlib/inftrees.c zlib/trees.c \
 zlib/uncompr.c zlib/zutil.c
FUSE_OBJ  := $(foreach f,$(FUSE_REL),$(BUILD)/fz_$(subst /,_,$(f)).o)
FUSE_OBJ  += $(BUILD)/fuse_host.o $(BUILD)/fuse_stubs.o
OBJ       += $(FUSE_OBJ)
FUSE_INC  := -I$(FUSE_ROOT) -I$(FUSE_ROOT)/fuse -I$(FUSE_ROOT)/libspectrum \
    -I$(FUSE_ROOT)/src -I$(FUSE_ROOT)/deps/libretro-common/include \
    -I$(FUSE_ROOT)/zlib -I$(FUSE_ROOT)/bzip2 -I$(FUSE_ROOT)/shim
FUSEFLAGS := -mcpu=cortex-a7 -mfpu=neon -mfloat-abi=softfp -marm -ffreestanding \
    -Wall -O1 -fno-strict-aliasing -fwrapv -DORANGE_PI_ONE -DALLWINNER_BARE_METAL -DNDEBUG \
    -D__GNU_LIBRARY__ '-DPRId64="lld"' '-DPRIu64="llu"' '-DPRIx64="llx"' \
    '-DPRIX64="llX"' '-DPRIuPTR="u"'
include $(TOP)h3_bare/cores/fuse/fuse_rules.mk
$(BUILD)/fuse_host.o: $(TOP)h3_bare/cores/fuse_host.c | $(BUILD)
	$(CC) $(FUSEFLAGS) $(FUSE_INC) $(INCLUDES) -c -o $@ $<
$(BUILD)/fuse_stubs.o: $(TOP)h3_bare/cores/fuse_stubs.c | $(BUILD)
	$(CC) $(FUSEFLAGS) $(FUSE_INC) $(INCLUDES) -c -o $@ $<

# ---- BK-0010/0011M (libretro-bk / BK-Terak-Emu, PDP-11) ----
# Вшитые ROM — bk_roms.c (генерируется из открытого набора). API ядра plain
# retro_* конфликтует с PCE → bk_rename.sh переименовывает в bk_retro_*.
BK_ROOT := $(TOP)h3_bare/cores/bk
BK_REL := access.c boot.c branch.c covox.c double.c ea.c itab.c libretro.c service.c timer.c \
 tape.c disk.c mouse.c single.c weird.c tty.c io.c timing.c sound.c terakdisk.c synth.c \
 emu2149.c main.c scr-libretro.c scr.c tty-libretro.c joystick.c bk_roms.c
BK_OBJ := $(foreach f,$(BK_REL),$(BUILD)/bk_$(f).o)
OBJ += $(BK_OBJ) $(BUILD)/bk_host.o
BK_INC := -I$(BK_ROOT)
BKFLAGS := -mcpu=cortex-a7 -mfpu=neon -mfloat-abi=softfp -marm -ffreestanding \
    -Wall -O2 -fno-strict-aliasing -fwrapv -DORANGE_PI_ONE -DALLWINNER_BARE_METAL -DNDEBUG -DLIBRETRO -DINLINE=inline
include $(TOP)h3_bare/cores/bk/bk_rules.mk
$(BUILD)/bk_host.o: $(TOP)h3_bare/cores/bk_host.c | $(BUILD)
	$(CC) $(BKFLAGS) $(BK_INC) $(INCLUDES) -c -o $@ $<

# ---- Электроника МС-0511 (УКНЦ), порт UKNCBTL (LGPLv3) ----
# Ядро — emubase из ukncbtl-wasm (портативная ветка без Win32/Qt).
# Отличия H3: диски в RAM (Floppy.cpp), IDE-заглушка (uknc_hard_stub.cpp),
# ROM монитора вшит (uknc_rom.h), кадр 640×288 -> 800×600 (4:3) в uknc_host.cpp.
UKNC_ROOT := $(TOP)h3_bare/cores/uknc
UKNC_REL := Board.cpp Floppy.cpp Memory.cpp Processor.cpp
UKNC_OBJ := $(foreach f,$(UKNC_REL),$(BUILD)/uknc_$(f:.cpp=.o))
OBJ += $(UKNC_OBJ) $(BUILD)/uknc_uknc_hard_stub.o $(BUILD)/uknc_host.o
UKNC_INC := -I$(UKNC_ROOT)
# r1880: ядро использует type punning/переполнения как BK; Windows/MSVC-порт
# рассчитывает на signed char, а ARM GCC по умолчанию делает char unsigned —
# без -fsigned-char CPU остаётся в HALT/DCLO и видео не инициализируется.
UKNC_CXXFLAGS := $(CXXFLAGS) -fno-strict-aliasing -fwrapv -fsigned-char
$(BUILD)/uknc_%.o: $(UKNC_ROOT)/emubase/%.cpp | $(BUILD)
	$(CXX) $(UKNC_CXXFLAGS) $(UKNC_INC) $(INCLUDES) -c -o $@ $<
$(BUILD)/uknc_uknc_hard_stub.o: $(UKNC_ROOT)/uknc_hard_stub.cpp | $(BUILD)
	$(CXX) $(UKNC_CXXFLAGS) $(UKNC_INC) $(INCLUDES) -c -o $@ $<
# r1884/r1887: uknc_host.cpp включает uknc_sysdisk.h (вшитый RT-11, 76 800 Б =
# 15 дорожек; STARTS.COM с DK=MZ1) для несистемных образов.
$(BUILD)/uknc_host.o: $(TOP)h3_bare/cores/uknc_host.cpp $(UKNC_ROOT)/uknc_sysdisk.h | $(BUILD)
	$(CXX) $(UKNC_CXXFLAGS) $(UKNC_INC) $(INCLUDES) -c -o $@ $<

# Vectrex (vecx)
VECX := $(TOP)h3_bare/cores/vecx
VECX_INC := -I$(VECX)
# e6809.c/vecx.c ждут INLINE (как в libretro Makefile.common: -DINLINE=inline)
VECX_CFLAGS := $(CFLAGS) -DINLINE=inline
OBJ  += $(addprefix $(BUILD)/,vecx_host.o vecx_e6809.o vecx_vecx.o vecx_vecx_psg.o)
$(BUILD)/vecx_host.o: $(TOP)h3_bare/cores/vecx_host.c | $(BUILD)
	$(CC) $(VECX_CFLAGS) $(VECX_INC) $(INCLUDES) -c -o $@ $<
$(BUILD)/vecx_e6809.o: $(VECX)/e6809.c | $(BUILD)
	$(CC) $(VECX_CFLAGS) $(VECX_INC) -c -o $@ $<
$(BUILD)/vecx_vecx.o: $(VECX)/vecx.c | $(BUILD)
	$(CC) $(VECX_CFLAGS) $(VECX_INC) -c -o $@ $<
$(BUILD)/vecx_vecx_psg.o: $(VECX)/vecx_psg.c | $(BUILD)
	$(CC) $(VECX_CFLAGS) $(VECX_INC) -c -o $@ $<

# Gearcoleco (ColecoVision)
# Ядро Gearcoleco — C++ с std::string/vector (только эпизодически: пути/
# SaveState/breakpoints — не hot-path). Компилируется БЕЗ -ffreestanding,
# чтобы newlib дал C++ STL. Линкуется через -lstdc++ (см. линковку).
# miniz тянет fopen/stat — отключаем MINIZ_NO_STDIO (ROM подаём буфером,
# zip не используем); MINIZ_NO_TIME — убрать utime.
COL := $(TOP)h3_bare/cores/gearcoleco
COL_SRC := $(COL)/src
COL_INC := -I$(COL_SRC)
COL_CXXFLAGS := -mcpu=cortex-a7 -mfpu=neon -mfloat-abi=softfp -marm $(DEPFLAGS)
COL_CXXFLAGS += -Wall -Wextra -O3 -fno-exceptions -fno-rtti -fno-threadsafe-statics
# Дизассемблер/трейс-логирование Gearcoleco ОТКЛЮЧЕНО: LogInstructionEvent()
# вызывается на КАЖДУЮ инструкцию и выделяет record из bump-кучи
# (GetOrCreateDisassemblerRecord) — пул 24 МБ за секунды исчерпывается и
# Coleco «зависает»/падает. Для игры трейс не нужен.
COL_CXXFLAGS += -DGEARCOLECO_DISABLE_DISASSEMBLER
# r1083: -DPERFORMANCE — батч RunFor(75) вместо потактного RunFor(1) в
# RunToVBlank. Без него весь кадр NTSC (~60K тактов) крутится по ОДНОЙ
# инструкции Z80 на итерацию outer-цикла, на каждую вызываются
# Video::Tick+Audio::Tick+Memory::Tick → накладные на кадр на порядок выше
# (игра «тормозила»). Семантика потактовых NMI/VDP инвариантна (Tick ставит
# флаг RequestNMI, обработка сдвигается на ≤75 тактов). Как на PS2/PSP-эталоне.
COL_CXXFLAGS += -DPERFORMANCE
# Файлы ядра (все, кроме miniz — он C)
COL_CORESRC := GearcolecoCore Memory Processor TMS9918A Audio AY8910 Input ColecoVisionIOPorts opcodes opcodes_cb opcodes_ed TraceLogger VgmRecorder Adam AdamMedia AdamNet F18A F18A_enhancements F18AGPU Cartridge Mapper
OBJ  += $(addprefix $(BUILD)/,$(addsuffix .o,coleco_host coleco_compat))
OBJ  += $(addprefix $(BUILD)/,$(foreach fn,$(COL_CORESRC),gc_$(fn).o))
OBJ  += $(addprefix $(BUILD)/,gc_Blip_Buffer.o gc_Effects_Buffer.o gc_Multi_Buffer.o gc_Sms_Apu.o gc_miniz.o)
$(BUILD)/coleco_host.o: $(TOP)h3_bare/cores/coleco_host.cpp | $(BUILD)
	$(CXX) $(COL_CXXFLAGS) $(COL_INC) $(INCLUDES) -c -o $@ $<
$(BUILD)/coleco_compat.o: $(TOP)h3_bare/cores/coleco_compat.c | $(BUILD)
	$(CC) $(CFLAGS) $(INCLUDES) -c -o $@ $<
$(BUILD)/gc_%.o: $(TOP)h3_bare/cores/gearcoleco/src/%.cpp | $(BUILD)
	$(CXX) $(COL_CXXFLAGS) $(COL_INC) -c -o $@.tmp $<
	$(TOP)h3_bare/cores/gc_rename.sh $@.tmp && mv $@.tmp $@
$(BUILD)/gc_%.o: $(TOP)h3_bare/cores/gearcoleco/src/audio/%.cpp | $(BUILD)
	$(CXX) $(COL_CXXFLAGS) $(COL_INC) -c -o $@.tmp $<
	$(TOP)h3_bare/cores/gc_rename.sh $@.tmp && mv $@.tmp $@
$(BUILD)/gc_miniz.o: $(TOP)h3_bare/cores/gearcoleco/src/miniz.c | $(BUILD)
	$(CC) $(CFLAGS) -DMINIZ_NO_STDIO -DMINIZ_NO_TIME $(COL_INC) -c -o $@ $<

# Агат-9 + Apple II+ (Agat Emulator, GPLv2)
# r1297: ядро C, 6502 исполняется СИНХРОННО в core0 (cpu_run_cycles вместо
# потока Windows), кадр 640x400 (DOUBLE_X/DOUBLE_Y), палитра 16 цветов.
# Порт: shim/windows.h (типы Win32), shim/tchar.h, agat_hal.c (HAL — потоки,
# локализация, логи, tsq, слоты, видеобуфер 4bpp и его разворот в RGB565),
# agat_roms.S (вшитые ПЗУ Агат-9 и Apple II+). fdd1.c — рабочий Shugart
# (Disk II, 140 КБ/.nib/.woz — WOZ1/WOZ2, r1361); TEAC — только для Агата.
# Модели Apple-1/2e в
# сборку не входят (init_system_1/2e — заглушки agat_hal.c). Префикс agat_
# снимает коллизии с другими ядрами при линковке с
# --allow-multiple-definition.
AGAT := $(TOP)h3_bare/cores/agat
AGAT_INC := -I$(AGAT)/src -I$(AGAT)/src/shim -I$(AGAT)/src/video
AGAT_CFLAGS := $(CFLAGS) $(AGAT_INC) -O2 -w
AGAT_CFLAGS += -D_stricmp=strcasecmp -DDOUBLE_X -DDOUBLE_Y -DKEY_SCANCODES
AGAT_BONES := agat_hal sysconf baseram xram9 baserom memory apple2 firmware runmgr list joystick
AGAT_VIDEO := chargen videoflash videoinit videoinvalidate videomono videopages videopaint videopal videoprocs videosel videosel7 videosel9 videosela videoselaa videosetmode videoterm
AGAT_FDD   := fdd fdd1 fddaa fddliberty genimage
AGAT_SOUND := sound sound_none
AGAT_CPU   := cpu cpu6502 cpu65C02 M6502
AGAT_OBJS  := $(addprefix $(BUILD)/agat_,$(addsuffix .o,$(AGAT_BONES)))
AGAT_OBJS  += $(addprefix $(BUILD)/agat_v_,$(addsuffix .o,$(AGAT_VIDEO)))
AGAT_OBJS  += $(addprefix $(BUILD)/agat_f_,$(addsuffix .o,$(AGAT_FDD)))
AGAT_OBJS  += $(addprefix $(BUILD)/agat_s_,$(addsuffix .o,$(AGAT_SOUND)))
AGAT_OBJS  += $(addprefix $(BUILD)/agat_c_,$(addsuffix .o,$(AGAT_CPU)))
OBJ += $(AGAT_OBJS) $(BUILD)/agat_host.o $(BUILD)/agat_roms.o
OBJ += $(BUILD)/agat_renamed.stamp

$(BUILD)/agat_%.o: $(AGAT)/src/%.c | $(BUILD)
	$(CC) $(AGAT_CFLAGS) $(INCLUDES) -c -o $@ $<
$(BUILD)/agat_v_%.o: $(AGAT)/src/video/%.c | $(BUILD)
	$(CC) $(AGAT_CFLAGS) $(INCLUDES) -c -o $@ $<
$(BUILD)/agat_f_%.o: $(AGAT)/src/fdd/%.c | $(BUILD)
	$(CC) $(AGAT_CFLAGS) $(INCLUDES) -c -o $@ $<
$(BUILD)/agat_s_%.o: $(AGAT)/src/sound/%.c | $(BUILD)
	$(CC) $(AGAT_CFLAGS) $(INCLUDES) -c -o $@ $<
$(BUILD)/agat_c_%.o: $(AGAT)/src/cpu/%.c | $(BUILD)
	$(CC) $(AGAT_CFLAGS) $(INCLUDES) -c -o $@ $<
$(BUILD)/agat_host.o: $(TOP)h3_bare/cores/agat_host.c | $(BUILD)
	$(CC) $(AGAT_CFLAGS) -I$(TOP)h3_bare/cores $(INCLUDES) -c -o $@ $<
$(BUILD)/agat_roms.o: $(AGAT)/src/agat_roms.S $(AGAT)/rom/monitor9.rom $(AGAT)/rom/agathe9.fnt $(AGAT)/rom/shugart9.rom $(AGAT)/rom/teac.rom $(AGAT)/rom/apple2p.rom $(AGAT)/rom/apple2.fnt $(AGAT)/rom/shugarta.rom | $(BUILD)
	$(CC) $(AGAT_CFLAGS) -I$(TOP) -c -o $@ $<
$(BUILD)/agat_renamed.stamp: $(AGAT_OBJS) $(TOP)h3_bare/cores/agat_rename.sh
	$(TOP)h3_bare/cores/agat_rename.sh $(AGAT_OBJS)
	touch $@

# FCEUmm
FCEUMM := $(TOP)h3_bare/cores/fceumm
OBJ  += $(addprefix $(BUILD)/,$(addsuffix .o,fceumm_host fceumm_fceu fceumm_x6502 fceumm_ppu fceumm_sound fceumm_cart fceumm_ines fceumm_input fceumm_fds fceumm_fds_apu fceumm_palette fceumm_video fceumm_file fceumm_general fceumm_state fceumm_crc32 fceumm_md5 fceumm_fceu-endian fceumm_fceu-memory fceumm_cheat fceumm_filter fceumm_libretro_compat fceumm_vsuni fceumm_unif))
OBJ  += $(patsubst $(FCEUMM)/input/%.c,$(BUILD)/fceumm_in_%.o,$(wildcard $(FCEUMM)/input/*.c))
OBJ  += $(patsubst $(FCEUMM)/boards/%.c,$(BUILD)/fceumm_b_%.o,$(wildcard $(FCEUMM)/boards/*.c))

# SNES (Snes9x 2005)
SNES := $(TOP)h3_bare/cores/snes
OBJ  += $(addprefix $(BUILD)/,$(addsuffix .o,snes_c4 snes_c4emu snes_cheats2 snes_cheats snes_clip snes_cpu snes_cpuexec snes_cpuops snes_data snes_dma snes_dsp1 snes_fxemu snes_fxinst snes_gfx snes_getset snes_globals snes_memmap snes_obc1 snes_ppu snes_sa1 snes_sa1cpu snes_sdd1 snes_sdd1emu snes_seta010 snes_seta011 snes_seta018 snes_seta snes_spc7110 snes_spc7110dec snes_srtc snes_tile snes_apu snes_soundux snes_spc700))

# GPGX (Mega Drive / SMS)
GPGX := $(TOP)h3_bare/cores/gpgx
OBJ  += $(foreach f,$(wildcard $(GPGX)/core/*.c),$(BUILD)/gpgx_core_$(notdir $(f:.c=.o)))
OBJ  += $(foreach d,z80 m68k ntsc sound input_hw cart_hw cd_hw,$(foreach f,$(wildcard $(GPGX)/core/$(d)/*.c),$(BUILD)/gpgx_$(d)_$(notdir $(f:.c=.o))))
OBJ  += $(foreach f,$(wildcard $(GPGX)/core/cart_hw/svp/*.c),$(BUILD)/gpgx_svp_$(notdir $(f:.c=.o)))

# MSX (fMSX)
MSX := $(TOP)h3_bare/cores/msx
MSX_INC := -I$(MSX) -I$(MSX)/host -I$(MSX)/host/include -I$(MSX)/fMSX -I$(MSX)/Z80 -I$(MSX)/EMULib -I$(MSX)/NukeYKT
# fMSX: C-only, использует свой sscanf/strcasestr в msx_compat
# r1369: -DPATCH_Z80 включает Patch.c — эмуляцию BDOS/DiskROM (иначе диски
# fMSX не читаются вообще, PatchZ80 выключен в Z80.h по этому флагу).
MSX_CFLAGS := $(CFLAGS) -DLSB_FIRST -D__C99__ -DINLINE=inline -DPATCH_Z80 $(MSX_INC)
# objcopy-переименование конфликтующих символов MSX (как GBA_RENAME/PPU для SNES),
# чтобы не сталкиваться с CPU/RAM (Snes9x), LoadROM (Snes9x), rf* (GPGX),
# sscanf/time/localtime/strlcpy/fill_pathname_join (FCEUmm/GBA compat).
MSX_RENAME := $(OBJCOPY) \
	--redefine-sym CPU=msx_CPU \
	--redefine-sym RAM=msx_RAM \
	--redefine-sym LoadROM=msx_LoadROM \
	--redefine-sym rfopen=msx_rfopen \
	--redefine-sym rfclose=msx_rfclose \
	--redefine-sym rfread=msx_rfread \
	--redefine-sym rfwrite=msx_rfwrite \
	--redefine-sym rfseek=msx_rfseek \
	--redefine-sym rftell=msx_rftell \
	--redefine-sym rfgets=msx_rfgets \
	--redefine-sym rfeof=msx_rfeof \
	--redefine-sym rfgetc=msx_rfgetc \
	--redefine-sym rfputc=msx_rfputc \
	--redefine-sym filestream_rewind=msx_filestream_rewind \
	--redefine-sym sscanf=msx_sscanf \
	--redefine-sym time=msx_time \
	--redefine-sym localtime=msx_localtime \
	--redefine-sym strlcpy=msx_strlcpy \
	--redefine-sym fill_pathname_join=msx_fill_pathname_join \
	--redefine-sym strcasestr=msx_strcasestr \
	--redefine-sym chdir=msx_chdir \
	--redefine-sym getcwd=msx_getcwd
OBJ  += $(addprefix $(BUILD)/,$(addsuffix .o,msx_host msx_compat msx_log msx2_rom_data msx2ext_rom_data msx2p_rom_data msx2pext_rom_data msx_rom_data msx503_cpm_data msx503_net_data msx_carts_sha_data msx_disk_rom_data msx_dos2_rom_data))
OBJ  += $(addprefix $(BUILD)/,$(addsuffix .o,msx_MSX msx_V9938 msx_Sound msx_SHA1 msx_Floppy msx_FDIDisk msx_MCF msx_Z80 msx_I8255 msx_YM2413 msx_AY8910 msx_SCC msx_WD1793 msx_opll msx_WrapNukeYKT))
# r1369: Patch.c — эмуляция BDOS/DiskROM (PHYDIO/DSKCHG) поверх WD1793. Включён
# вместе с -DPATCH_Z80 (иначе диски fMSX не читаются).
OBJ  += $(BUILD)/msx_Patch.o

$(BUILD)/msx_host.o: $(MSX)/host/msx_host.c | $(BUILD)
	$(CC) $(MSX_CFLAGS) $(INCLUDES) -c -o $@.tmp $<
	$(MSX_RENAME) $@.tmp $@; rm -f $@.tmp
$(BUILD)/msx_compat.o: $(MSX)/host/msx_compat.c | $(BUILD)
	$(CC) $(MSX_CFLAGS) $(INCLUDES) -c -o $@.tmp $<
	$(MSX_RENAME) $@.tmp $@; rm -f $@.tmp
$(BUILD)/msx_log.o: $(MSX)/host/msx_log.c | $(BUILD)
	$(CC) $(MSX_CFLAGS) $(INCLUDES) -c -o $@.tmp $<
	$(MSX_RENAME) $@.tmp $@; rm -f $@.tmp
$(BUILD)/msx2_rom_data.o: $(MSX)/host/msx2_rom_data.c | $(BUILD)
	$(CC) $(CFLAGS) -c -o $@.tmp $<
	$(MSX_RENAME) $@.tmp $@; rm -f $@.tmp
$(BUILD)/msx2ext_rom_data.o: $(MSX)/host/msx2ext_rom_data.c | $(BUILD)
	$(CC) $(CFLAGS) -c -o $@.tmp $<
	$(MSX_RENAME) $@.tmp $@; rm -f $@.tmp
$(BUILD)/msx2p_rom_data.o: $(MSX)/host/msx2p_rom_data.c | $(BUILD)
	$(CC) $(CFLAGS) -c -o $@.tmp $<
	$(MSX_RENAME) $@.tmp $@; rm -f $@.tmp
$(BUILD)/msx2pext_rom_data.o: $(MSX)/host/msx2pext_rom_data.c | $(BUILD)
	$(CC) $(CFLAGS) -c -o $@.tmp $<
	$(MSX_RENAME) $@.tmp $@; rm -f $@.tmp
$(BUILD)/msx_rom_data.o: $(MSX)/host/msx_rom_data.c | $(BUILD)
	$(CC) $(CFLAGS) -c -o $@.tmp $<
	$(MSX_RENAME) $@.tmp $@; rm -f $@.tmp
$(BUILD)/msx503_cpm_data.o: $(MSX)/host/msx503_cpm_data.c | $(BUILD)
	$(CC) $(CFLAGS) -c -o $@.tmp $<
	$(MSX_RENAME) $@.tmp $@; rm -f $@.tmp
$(BUILD)/msx503_net_data.o: $(MSX)/host/msx503_net_data.c | $(BUILD)
	$(CC) $(CFLAGS) -c -o $@.tmp $<
	$(MSX_RENAME) $@.tmp $@; rm -f $@.tmp
$(BUILD)/msx_carts_sha_data.o: $(MSX)/host/msx_carts_sha_data.c | $(BUILD)
	$(CC) $(CFLAGS) -c -o $@.tmp $<
	$(MSX_RENAME) $@.tmp $@; rm -f $@.tmp
$(BUILD)/msx_disk_rom_data.o: $(MSX)/host/msx_disk_rom_data.c | $(BUILD)
	$(CC) $(CFLAGS) -c -o $@.tmp $<
	$(MSX_RENAME) $@.tmp $@; rm -f $@.tmp
$(BUILD)/msx_dos2_rom_data.o: $(MSX)/host/msx_dos2_rom_data.c | $(BUILD)
	$(CC) $(CFLAGS) -c -o $@.tmp $<
	$(MSX_RENAME) $@.tmp $@; rm -f $@.tmp
$(BUILD)/msx_Patch.o: $(MSX)/fMSX/Patch.c | $(BUILD)
	$(CC) $(MSX_CFLAGS) $(INCLUDES) -c -o $@.tmp $<
	$(MSX_RENAME) $@.tmp $@; rm -f $@.tmp
$(BUILD)/msx_MSX.o: $(MSX)/fMSX/MSX.c | $(BUILD)
	$(CC) $(MSX_CFLAGS) $(INCLUDES) -c -o $@.tmp $<
	$(MSX_RENAME) $@.tmp $@; rm -f $@.tmp
$(BUILD)/msx_V9938.o: $(MSX)/fMSX/V9938.c | $(BUILD)
	$(CC) $(MSX_CFLAGS) $(INCLUDES) -c -o $@.tmp $<
	$(MSX_RENAME) $@.tmp $@; rm -f $@.tmp
$(BUILD)/msx_Sound.o: $(MSX)/EMULib/Sound.c | $(BUILD)
	$(CC) $(MSX_CFLAGS) $(INCLUDES) -c -o $@.tmp $<
	$(MSX_RENAME) $@.tmp $@; rm -f $@.tmp
$(BUILD)/msx_SHA1.o: $(MSX)/EMULib/SHA1.c | $(BUILD)
	$(CC) $(MSX_CFLAGS) $(INCLUDES) -c -o $@.tmp $<
	$(MSX_RENAME) $@.tmp $@; rm -f $@.tmp
$(BUILD)/msx_Floppy.o: $(MSX)/EMULib/Floppy.c | $(BUILD)
	$(CC) $(MSX_CFLAGS) $(INCLUDES) -c -o $@.tmp $<
	$(MSX_RENAME) $@.tmp $@; rm -f $@.tmp
$(BUILD)/msx_FDIDisk.o: $(MSX)/EMULib/FDIDisk.c | $(BUILD)
	$(CC) $(MSX_CFLAGS) $(INCLUDES) -c -o $@.tmp $<
	$(MSX_RENAME) $@.tmp $@; rm -f $@.tmp
$(BUILD)/msx_MCF.o: $(MSX)/EMULib/MCF.c | $(BUILD)
	$(CC) $(MSX_CFLAGS) $(INCLUDES) -c -o $@.tmp $<
	$(MSX_RENAME) $@.tmp $@; rm -f $@.tmp
$(BUILD)/msx_Z80.o: $(MSX)/Z80/Z80.c | $(BUILD)
	$(CC) $(MSX_CFLAGS) $(INCLUDES) -c -o $@.tmp $<
	$(MSX_RENAME) $@.tmp $@; rm -f $@.tmp
$(BUILD)/msx_I8255.o: $(MSX)/EMULib/I8255.c | $(BUILD)
	$(CC) $(MSX_CFLAGS) $(INCLUDES) -c -o $@.tmp $<
	$(MSX_RENAME) $@.tmp $@; rm -f $@.tmp
$(BUILD)/msx_YM2413.o: $(MSX)/EMULib/YM2413.c | $(BUILD)
	$(CC) $(MSX_CFLAGS) $(INCLUDES) -c -o $@.tmp $<
	$(MSX_RENAME) $@.tmp $@; rm -f $@.tmp
$(BUILD)/msx_AY8910.o: $(MSX)/EMULib/AY8910.c | $(BUILD)
	$(CC) $(MSX_CFLAGS) $(INCLUDES) -c -o $@.tmp $<
	$(MSX_RENAME) $@.tmp $@; rm -f $@.tmp
$(BUILD)/msx_SCC.o: $(MSX)/EMULib/SCC.c | $(BUILD)
	$(CC) $(MSX_CFLAGS) $(INCLUDES) -c -o $@.tmp $<
	$(MSX_RENAME) $@.tmp $@; rm -f $@.tmp
$(BUILD)/msx_WD1793.o: $(MSX)/EMULib/WD1793.c | $(BUILD)
	$(CC) $(MSX_CFLAGS) $(INCLUDES) -c -o $@.tmp $<
	$(MSX_RENAME) $@.tmp $@; rm -f $@.tmp
$(BUILD)/msx_opll.o: $(MSX)/NukeYKT/opll.c | $(BUILD)
	$(CC) $(MSX_CFLAGS) $(INCLUDES) -c -o $@.tmp $<
	$(MSX_RENAME) $@.tmp $@; rm -f $@.tmp
$(BUILD)/msx_WrapNukeYKT.o: $(MSX)/NukeYKT/WrapNukeYKT.c | $(BUILD)
	$(CC) $(MSX_CFLAGS) $(INCLUDES) -c -o $@.tmp $<
	$(MSX_RENAME) $@.tmp $@; rm -f $@.tmp

# ---- МС1504 (Fake86: 8086/PC-XT, КР1834ВМ86) ----
# Vendored fake86_src; SDL-файлы (main/render/input/parsecl/timing/hostfs/…)
# НЕ собираются. Вместо них: ms1504_host.c (наш host) + ms1504_shim.c
# (заглушки SDL/OSD/хостфс). SDL-free override-заголовки лежат В fake86_src/
# (render.h/hostfs.h/mutex.h без SDL): `#include "hostfs.h"` резолвится в
# каталог включающего файла, поэтому override обязан жить рядом с исходником,
# отдельный -I не перебивает. video.c пропатчен (rgb/initcga без SDL).
MS1504 := $(TOP)h3_bare/cores/ms1504
MS1504_INC := -I$(MS1504)/fake86_src -I$(MS1504)
MS1504_CFLAGS := $(CFLAGS) $(MS1504_INC)
MS1504_BONES  := cpu bios i8237 i8253 i8259 video ports disk bindata sermouse com shim host bios_data boot_ima font_comb
OBJ += $(addprefix $(BUILD)/ms1504_,$(addsuffix .o,$(MS1504_BONES)))
OBJ += $(BUILD)/ms1504_build.o

$(BUILD)/ms1504_%.o: $(MS1504)/fake86_src/%.c | $(BUILD)
	$(CC) $(MS1504_CFLAGS) $(INCLUDES) -c -o $@ $<
$(BUILD)/ms1504_bios_data.o: $(MS1504)/ms1504_bios_data.c | $(BUILD)
	$(CC) $(CFLAGS) -c -o $@ $<
$(BUILD)/ms1504_boot_ima.o: $(MS1504)/ms1504_boot_ima.c | $(BUILD)
	$(CC) $(MS1504_CFLAGS) $(INCLUDES) -c -o $@ $<
$(BUILD)/ms1504_shim.o: $(MS1504)/ms1504_shim.c | $(BUILD)
	$(CC) $(MS1504_CFLAGS) $(INCLUDES) -c -o $@ $<
$(BUILD)/ms1504_com.o: $(MS1504)/ms1504_com.c | $(BUILD)
	$(CC) $(MS1504_CFLAGS) $(INCLUDES) -c -o $@ $<
$(BUILD)/ms1504_font_comb.o: $(MS1504)/ms1504_font_comb.c | $(BUILD)
	$(CC) $(MS1504_CFLAGS) $(INCLUDES) -c -o $@ $<
$(BUILD)/ms1504_host.o: $(MS1504)/ms1504_host.c | $(BUILD)
	$(CC) $(MS1504_CFLAGS) $(INCLUDES) -c -o $@ $<
$(BUILD)/ms1504_build.o: $(MS1504)/ms1504_build.c | $(BUILD)
	$(CC) $(MS1504_CFLAGS) $(INCLUDES) -c -o $@ $<
# После сборки ВСЕХ объектов набора один батч-переименователь добавляет
# префикс m15_ ко всем глобальным символам (согласованно: определения И
# ссылки во всех объектах). Снимает коллизии с другими ядрами
# (--allow-multiple-definition), напр. timing из BK.
MS1504_OBJS := $(addprefix $(BUILD)/ms1504_,$(addsuffix .o,$(MS1504_BONES))) $(BUILD)/ms1504_build.o
$(BUILD)/ms1504_renamed.stamp: $(MS1504_OBJS)
	$(TOP)h3_bare/cores/ms1504_rename.sh $(MS1504_OBJS)
	touch $@

# ---- IBM PC/XT-286 (ядро pico-286: 8086/80286) ----
# Vendored src/emulator/*.c (чистый C). Платформенно-зависимые .inl заменены
# на H3-варианты: disks-h3.c.inl (RAM-образы, как у MS1504) и network-h3.c.inl
# (заглушка). PSRAM/swap/FATFS не используются (RAM — DRAM 640К), AdLib/OPL
# отключён (emu8950 не портирован). Host — pxt_host.c. Сборка локально под H3.
PXT := $(TOP)h3_bare/cores/pxt
PXT_INC := -I$(PXT)/src -I$(PXT)/src/printf -I$(PXT)/src/emu8950
PXT_CFLAGS := $(CFLAGS) -DPICO_ON_DEVICE=0 -DH3_BARE_METAL $(PXT_INC) \
              -fno-strict-aliasing -fwrapv
# объекты ядра (C) + видео + host; rename батчем pxt_*.
# printf_ (printf4/mpaland) — ядро x86 ссылается на printf_, сборка не имеет
# его (проект использует свой h3_bare/src/printf.c). Компилируем отдельно.
PXT_BONES  := cpu fpu i8253 i8259 memory mouse swap xms ports video/cga video/tga video/vga
PXT_PRINTF := $(BUILD)/pxt_printf.o
OBJ += $(addprefix $(BUILD)/pxt_,$(addsuffix .o,$(PXT_BONES)))
OBJ += $(BUILD)/pxt_host.o
OBJ += $(PXT_PRINTF)

$(BUILD)/pxt_%.o: $(PXT)/src/emulator/%.c | $(BUILD)
	@mkdir -p $(@D)
	$(CC) $(PXT_CFLAGS) $(INCLUDES) -c -o $@ $<
$(BUILD)/pxt_host.o: $(PXT)/src/pxt_host.c | $(BUILD)
	$(CC) $(PXT_CFLAGS) $(INCLUDES) -c -o $@ $<
$(BUILD)/pxt_printf.o: $(PXT)/src/printf/printf.c | $(BUILD)
	$(CC) $(PXT_CFLAGS) $(INCLUDES) -c -o $@ $<
# после сборки ВСЕХ объектов набора один батч-ренеимёр добавляет префикс
# pxt_ ко всем глобальным символам (согласованно: определения И ссылки во
# всех объектах), снимая коллизии с другим C-ядром (RAM/exec86/portin/...).
PXT_OBJS := $(addprefix $(BUILD)/pxt_,$(addsuffix .o,$(PXT_BONES))) $(BUILD)/pxt_host.o $(BUILD)/pxt_printf.o
$(BUILD)/pxt_renamed.stamp: $(PXT_OBJS)
	$(TOP)h3_bare/cores/pxt_rename.sh $(PXT_OBJS)
	touch $@

# ---- Радио-86РК (порт RK8266: i8080 + ВГ75/ВВ55 + вшитый монитор) ----
# r1185: CPU — i8080.c (Alexander Demin, GPL-2+), машина/порты — rk86_machine.c,
# рендер — rk86_video.c, образы монитора 2К и знакогенератора — rk86_data.c.
# Переименование не нужно: внешние символы только rk86_*/i8080_*, остальное static.
RK86 := $(TOP)h3_bare/cores/rk86
RK86_INC := -I$(RK86)
RK86_CFLAGS := $(CFLAGS) $(RK86_INC)
RK86_BONES := i8080 rk86_machine rk86_video rk86_data
OBJ += $(addprefix $(BUILD)/rk86_,$(addsuffix .o,$(RK86_BONES)))
OBJ += $(BUILD)/rk86_host.o

$(BUILD)/rk86_i8080.o: $(RK86)/i8080.c | $(BUILD)
	$(CC) $(RK86_CFLAGS) $(INCLUDES) -c -o $@ $<
$(BUILD)/rk86_rk86_machine.o: $(RK86)/rk86_machine.c | $(BUILD)
	$(CC) $(RK86_CFLAGS) $(INCLUDES) -c -o $@ $<
$(BUILD)/rk86_rk86_video.o: $(RK86)/rk86_video.c | $(BUILD)
	$(CC) $(RK86_CFLAGS) $(INCLUDES) -c -o $@ $<
$(BUILD)/rk86_rk86_data.o: $(RK86)/rk86_data.c | $(BUILD)
	$(CC) $(RK86_CFLAGS) $(INCLUDES) -c -o $@ $<
$(BUILD)/rk86_host.o: $(TOP)h3_bare/cores/rk86_host.c | $(BUILD)
	$(CC) $(RK86_CFLAGS) $(INCLUDES) -c -o $@ $<


# ---- Atari 8-bit (400/800/XL/XE): libretro-core atari800 (вендор) ----
# r778: ядро в прошивке (host a8_host.c + файловый слой a8_fs.c). ROM-буфер
# регистрируется в a8_fs; системные OS-ROM вшиты (EMUOS_ALTIRRA).
A8 := $(TOP)h3_bare/cores/atari800
A8_INC := -I$(A8) -I$(A8)/shim -I$(A8)/atari800/src -I$(A8)/libretro \
	-I$(A8)/libretro/libretro-common/include -I$(A8)/deps/zlib
A8_CFLAGS := -mcpu=cortex-a7 -mfpu=neon -mfloat-abi=softfp -marm -Wall -Wextra $(DEPFLAGS) \
	-O2 -fno-strict-aliasing -fwrapv -DORANGE_PI_ONE -DALLWINNER_BARE_METAL -DNDEBUG \
	$(A8_INC) -D__LIBRETRO__ -D__STDC_FORMAT_MACROS \
	-Wno-unused -Wno-unused-parameter -Wno-parentheses -Wno-sign-compare \
	-Wno-array-bounds
# ВАЖНО: БЕЗ -ffreestanding — newlib в freestanding не определяет PRId64,
# а libretro-common требует его («inttypes.h is being screwy»).
# Категории (свои префиксы — избегаем дублей имён, напр. crc32 в ядре и zlib)
A8C := afile antic atari binload cartridge cassette compfile cfg cpu crc32 devices cartridge_info esc gtia img_tape log memory monitor pbi pia pokey pokeysnd mzpokeysnd remez rtime sio sysrom util sound pbi_proto80 af80 input statesav ui_basic ui artifact colours colours_ntsc colours_pal colours_external screen cycle_map pbi_mio pbi_bb pbi_scsi ide xep80 xep80_fonts file_export filter_ntsc atari_ntsc
A8L := platform carts_hash libretro-core core-mapper graph vkbd retro_strings retro_utils retro_disk_control retro_vfs retro_files
A8M := memory_stream compat_strl compat_strcasestr fopen_utf8 encoding_utf file_path file_path_io stdstring rtime
A8R := altirraos_xl altirraos_800 altirra_basic altirra_5200_os altirra_5200_charset
A8Z := adler32 crc32 inflate inftrees deflate trees zutil inffast gzread gzclose gzlib gzwrite
A8_OBJS := $(addprefix $(BUILD)/a8c_,$(addsuffix .o,$(A8C))) \
	$(addprefix $(BUILD)/a8l_,$(addsuffix .o,$(A8L))) \
	$(addprefix $(BUILD)/a8m_,$(addsuffix .o,$(A8M))) \
	$(addprefix $(BUILD)/a8r_,$(addsuffix .o,$(A8R))) \
	$(addprefix $(BUILD)/a8z_,$(addsuffix .o,$(A8Z)))
# r778: ядро + host + файловый слой идут в прошивку.
# r1013: ЕДИНЫЙ файловый слой прошивки вынесен в cores/fs_layer.c (из
# atari800/a8_fs.c) — его глобальные fopen/fread/stat/open/read видят ВСЕ
# ядра. a8_fs.o остаётся тонким мостом a8_fs_register->fs_register.
OBJ += $(A8_OBJS) $(BUILD)/a8_host.o $(BUILD)/a8_fs.o $(BUILD)/fs_layer.o

$(BUILD)/a8c_%.o: $(A8)/atari800/src/%.c | $(BUILD)
	$(CC) $(A8_CFLAGS) -c -o $@ $<
$(BUILD)/a8c_atari_ntsc.o: $(A8)/atari800/src/atari_ntsc/atari_ntsc.c | $(BUILD)
	$(CC) $(A8_CFLAGS) -c -o $@ $<
$(BUILD)/a8l_%.o: $(A8)/libretro/%.c | $(BUILD)
	$(CC) $(A8_CFLAGS) -c -o $@ $<
# r782: cmdline.c включается (#include) в libretro-core.c — обязаны
# пересобирать libretro-core.o при правке cmdline.c (Makefile не
# трекает зависимости от включённых файлов).
$(BUILD)/a8l_libretro-core.o: $(A8)/libretro/cmdline.c
$(BUILD)/a8m_%.o: $(A8)/libretro/libretro-common/streams/%.c | $(BUILD)
	$(CC) $(A8_CFLAGS) -c -o $@ $<
$(BUILD)/a8m_compat_strl.o: $(A8)/libretro/libretro-common/compat/compat_strl.c | $(BUILD)
	$(CC) $(A8_CFLAGS) -c -o $@ $<
$(BUILD)/a8m_compat_strcasestr.o: $(A8)/libretro/libretro-common/compat/compat_strcasestr.c | $(BUILD)
	$(CC) $(A8_CFLAGS) -c -o $@ $<
$(BUILD)/a8m_fopen_utf8.o: $(A8)/libretro/libretro-common/compat/fopen_utf8.c | $(BUILD)
	$(CC) $(A8_CFLAGS) -c -o $@ $<
$(BUILD)/a8m_encoding_utf.o: $(A8)/libretro/libretro-common/encodings/encoding_utf.c | $(BUILD)
	$(CC) $(A8_CFLAGS) -c -o $@ $<
$(BUILD)/a8m_file_path.o: $(A8)/libretro/libretro-common/file/file_path.c | $(BUILD)
	$(CC) $(A8_CFLAGS) -c -o $@ $<
$(BUILD)/a8m_file_path_io.o: $(A8)/libretro/libretro-common/file/file_path_io.c | $(BUILD)
	$(CC) $(A8_CFLAGS) -c -o $@ $<
$(BUILD)/a8m_stdstring.o: $(A8)/libretro/libretro-common/string/stdstring.c | $(BUILD)
	$(CC) $(A8_CFLAGS) -c -o $@ $<
$(BUILD)/a8m_rtime.o: $(A8)/libretro/libretro-common/time/rtime.c | $(BUILD)
	$(CC) $(A8_CFLAGS) -c -o $@ $<
$(BUILD)/a8r_%.o: $(A8)/atari800/src/roms/%.c | $(BUILD)
	$(CC) $(A8_CFLAGS) -c -o $@ $<
$(BUILD)/a8z_%.o: $(A8)/deps/zlib/%.c | $(BUILD)
	$(CC) $(A8_CFLAGS) -c -o $@ $<
# Батч-ренейм глобалов ядра в a8_* (как ms1504): после сборки, перед линком.
# Host/файловый слой (a8_host.o/a8_fs.o) НЕ входят в набор — они держат
# внешние имена (emu_run_atari800, fopen/fread/...) и зовут a8_retro_*.
# r778: BSS ядра atari800 вынесен в .a8_bss (NOLOAD, 0x52000000) — иначе
# ~1.9 МБ BSS сдвигают _hend/.coherent/L1-таблицу (ASSERT-ошибка линковки).
# Переименование секции — на каждом объекте ДО батч-ренейма символов.
$(BUILD)/a8_renamed.stamp: $(A8_OBJS)
	for o in $(A8_OBJS); do arm-none-eabi-objcopy --rename-section .bss=.a8_bss "$$o" "$$o" || exit 1; done
	$(TOP)h3_bare/cores/a8_rename.sh $(A8_OBJS)
	touch $@
# r778: host-слой и файловый слой atari800 — как у других ядер (не вендор):
$(BUILD)/a8_host.o: $(A8)/a8_host.c | $(BUILD)
	$(CC) $(A8_CFLAGS) $(INCLUDES) -I$(A8)/libretro/libretro-common/include -c -o $@ $<
$(BUILD)/a8_fs.o: $(A8)/a8_fs.c | $(BUILD)
	$(CC) $(CFLAGS) $(INCLUDES) -I$(A8)/libretro/libretro-common/include -c -o $@ $<

# r1013: единый файловый слой прошивки (cores/fs_layer.c), общий для всех ядер.
$(BUILD)/fs_layer.o: $(TOP)h3_bare/cores/fs_layer.c | $(BUILD)
	$(CC) $(CFLAGS) $(INCLUDES) -I$(A8)/libretro/libretro-common/include -c -o $@ $<

# r1326 (П.9): общий полифазный ресемплер 44100→48000 (resampler44.c/h).
$(BUILD)/resampler44.o: $(TOP)h3_bare/cores/resampler44.c $(TOP)h3_bare/cores/resampler44.h | $(BUILD)
	$(CC) $(CFLAGS) $(INCLUDES) -c -o $@ $<

# ---- Amstrad CPC: libretro-cap32 (Caprice32), ядро в h3_bare/cores/cap32 ----
# r963: вшитый BIOS всех моделей (rom/464.h 6128.h 664.h 6128p.h); host cpc_host.c +
# файловый слой cpc_fs.c (rfopen поверх ROM_BUF). Состав — из Makefile.common вендора.
# Префиксы объектов cpc_/cpcL_/cpcM_ — избегаем дублей имён (crc32, file_stream, ...).
CPC := $(TOP)h3_bare/cores/cap32
CPC_INC := -I$(CPC) -I$(CPC)/cap32 -I$(CPC)/libretro \
	-I$(CPC)/libretro/microui -I$(CPC)/libretro-common/include
CPC_CFLAGS := -mcpu=cortex-a7 -mfpu=neon -mfloat-abi=softfp -marm -Wall -Wextra $(DEPFLAGS) \
	-O2 -fno-strict-aliasing -fwrapv -DORANGE_PI_ONE -DALLWINNER_BARE_METAL -DNDEBUG \
	$(CPC_INC) -D__LIBRETRO__ -D__STDC_FORMAT_MACROS -DINLINE="inline" -DHAVE_CONFIG_H \
	-Wno-unused -Wno-unused-parameter -Wno-parentheses -Wno-sign-compare -Wno-array-bounds \
	-Wno-incompatible-pointer-types -Wno-implicit-function-declaration -Wno-int-conversion

# Ядро (категория cpc_, прямые файлы в cap32/)
CPCC := cap32 slots crtc fdc psg tape cart asic z80 kbdauto \
	lightgun_gunstick lightgun_phaser lightgun_lightgun
# libretro-обвязка (категория cpcL_); libretro-core — главный host (retro_*)
CPCL := libretro-core microui_microui db_database dsk_loader dsk_format dsk_amsdos_catalog \
	gfx_software gfx_video gfx_video8bpp gfx_video16bpp gfx_video24bpp \
	assets_ui_keyboard_bg_crop assets_ui_keyboard_bg assets_ui_keyboard_en \
	assets_ui_keyboard_es assets_ui_keyboard_fr assets_font \
	retro_strings retro_utils retro_disk_control retro_events retro_snd \
	retro_render retro_ui retro_gun retro_keyboard
# libretro-common (категория cpcM_); vfs/file_stream/retro_dirent НЕ нужны —
# файловый слой cpc_fs.c покрывает rf*/filestream_* поверх памяти (newlib
# freestanding не даёт DIR/opendir для vfs_implementation).
CPCLM := file_path file_path_io stdstring compat_strl fopen_utf8 encoding_utf rtime memalign
CPC_OBJS := $(addprefix $(BUILD)/cpc_,$(addsuffix .o,$(CPCC))) \
	$(addprefix $(BUILD)/cpcL_,$(addsuffix .o,$(CPCL))) \
	$(addprefix $(BUILD)/cpcM_,$(addsuffix .o,$(CPCLM)))
OBJ += $(CPC_OBJS) $(BUILD)/cpc_host.o $(BUILD)/cpc_fs.o

$(BUILD)/cpc_%.o: $(CPC)/cap32/%.c | $(BUILD)
	$(CC) $(CPC_CFLAGS) -c -o $@ $<
$(BUILD)/cpc_lightgun_gunstick.o: $(CPC)/cap32/lightgun/gunstick.c | $(BUILD)
	$(CC) $(CPC_CFLAGS) -c -o $@ $<
$(BUILD)/cpc_lightgun_phaser.o: $(CPC)/cap32/lightgun/phaser.c | $(BUILD)
	$(CC) $(CPC_CFLAGS) -c -o $@ $<
$(BUILD)/cpc_lightgun_lightgun.o: $(CPC)/cap32/lightgun/lightgun.c | $(BUILD)
	$(CC) $(CPC_CFLAGS) -c -o $@ $<
$(BUILD)/cpcL_microui_microui.o: $(CPC)/libretro/microui/microui.c | $(BUILD)
	$(CC) $(CPC_CFLAGS) -c -o $@ $<
$(BUILD)/cpcL_db_database.o: $(CPC)/libretro/db/database.c | $(BUILD)
	$(CC) $(CPC_CFLAGS) -c -o $@ $<
$(BUILD)/cpcL_dsk_loader.o: $(CPC)/libretro/dsk/loader.c | $(BUILD)
	$(CC) $(CPC_CFLAGS) -c -o $@ $<
$(BUILD)/cpcL_dsk_format.o: $(CPC)/libretro/dsk/format.c | $(BUILD)
	$(CC) $(CPC_CFLAGS) -c -o $@ $<
$(BUILD)/cpcL_dsk_amsdos_catalog.o: $(CPC)/libretro/dsk/amsdos_catalog.c | $(BUILD)
	$(CC) $(CPC_CFLAGS) -c -o $@ $<
$(BUILD)/cpcL_gfx_software.o: $(CPC)/libretro/gfx/software.c | $(BUILD)
	$(CC) $(CPC_CFLAGS) -c -o $@ $<
$(BUILD)/cpcL_gfx_video.o: $(CPC)/libretro/gfx/video.c | $(BUILD)
	$(CC) $(CPC_CFLAGS) -c -o $@ $<
$(BUILD)/cpcL_gfx_video8bpp.o: $(CPC)/libretro/gfx/video8bpp.c | $(BUILD)
	$(CC) $(CPC_CFLAGS) -c -o $@ $<
$(BUILD)/cpcL_gfx_video16bpp.o: $(CPC)/libretro/gfx/video16bpp.c | $(BUILD)
	$(CC) $(CPC_CFLAGS) -c -o $@ $<
$(BUILD)/cpcL_gfx_video24bpp.o: $(CPC)/libretro/gfx/video24bpp.c | $(BUILD)
	$(CC) $(CPC_CFLAGS) -c -o $@ $<
$(BUILD)/cpcL_assets_ui_keyboard_bg_crop.o: $(CPC)/libretro/assets/ui_keyboard_bg_crop.c | $(BUILD)
	$(CC) $(CPC_CFLAGS) -c -o $@ $<
$(BUILD)/cpcL_assets_ui_keyboard_bg.o: $(CPC)/libretro/assets/ui_keyboard_bg.c | $(BUILD)
	$(CC) $(CPC_CFLAGS) -c -o $@ $<
$(BUILD)/cpcL_assets_ui_keyboard_en.o: $(CPC)/libretro/assets/ui_keyboard_en.c | $(BUILD)
	$(CC) $(CPC_CFLAGS) -c -o $@ $<
$(BUILD)/cpcL_assets_ui_keyboard_es.o: $(CPC)/libretro/assets/ui_keyboard_es.c | $(BUILD)
	$(CC) $(CPC_CFLAGS) -c -o $@ $<
$(BUILD)/cpcL_assets_ui_keyboard_fr.o: $(CPC)/libretro/assets/ui_keyboard_fr.c | $(BUILD)
	$(CC) $(CPC_CFLAGS) -c -o $@ $<
$(BUILD)/cpcL_assets_font.o: $(CPC)/libretro/assets/font.c | $(BUILD)
	$(CC) $(CPC_CFLAGS) -c -o $@ $<
$(BUILD)/cpcL_retro_strings.o: $(CPC)/libretro/retro_strings.c | $(BUILD)
	$(CC) $(CPC_CFLAGS) -c -o $@ $<
$(BUILD)/cpcL_retro_utils.o: $(CPC)/libretro/retro_utils.c | $(BUILD)
	$(CC) $(CPC_CFLAGS) -c -o $@ $<
$(BUILD)/cpcL_retro_disk_control.o: $(CPC)/libretro/retro_disk_control.c | $(BUILD)
	$(CC) $(CPC_CFLAGS) -c -o $@ $<
$(BUILD)/cpcL_retro_events.o: $(CPC)/libretro/retro_events.c | $(BUILD)
	$(CC) $(CPC_CFLAGS) -c -o $@ $<
$(BUILD)/cpcL_retro_snd.o: $(CPC)/libretro/retro_snd.c | $(BUILD)
	$(CC) $(CPC_CFLAGS) -c -o $@ $<
$(BUILD)/cpcL_retro_render.o: $(CPC)/libretro/retro_render.c | $(BUILD)
	$(CC) $(CPC_CFLAGS) -c -o $@ $<
$(BUILD)/cpcL_retro_ui.o: $(CPC)/libretro/retro_ui.c | $(BUILD)
	$(CC) $(CPC_CFLAGS) -c -o $@ $<
$(BUILD)/cpcL_retro_gun.o: $(CPC)/libretro/retro_gun.c | $(BUILD)
	$(CC) $(CPC_CFLAGS) -c -o $@ $<
$(BUILD)/cpcL_retro_keyboard.o: $(CPC)/libretro/retro_keyboard.c | $(BUILD)
	$(CC) $(CPC_CFLAGS) -c -o $@ $<
$(BUILD)/cpcL_libretro-core.o: $(CPC)/libretro/libretro-core.c | $(BUILD)
	$(CC) $(CPC_CFLAGS) -c -o $@ $<
$(BUILD)/cpcM_file_path.o: $(CPC)/libretro-common/file/file_path.c | $(BUILD)
	$(CC) $(CPC_CFLAGS) -c -o $@ $<
$(BUILD)/cpcM_file_path_io.o: $(CPC)/libretro-common/file/file_path_io.c | $(BUILD)
	$(CC) $(CPC_CFLAGS) -c -o $@ $<
$(BUILD)/cpcM_retro_dirent.o: $(CPC)/libretro-common/file/retro_dirent.c | $(BUILD)
	$(CC) $(CPC_CFLAGS) -c -o $@ $<
$(BUILD)/cpcM_file_stream.o: $(CPC)/libretro-common/streams/file_stream.c | $(BUILD)
	$(CC) $(CPC_CFLAGS) -c -o $@ $<
$(BUILD)/cpcM_file_stream_transforms.o: $(CPC)/libretro-common/streams/file_stream_transforms.c | $(BUILD)
	$(CC) $(CPC_CFLAGS) -c -o $@ $<
$(BUILD)/cpcM_vfs_implementation.o: $(CPC)/libretro-common/vfs/vfs_implementation.c | $(BUILD)
	$(CC) $(CPC_CFLAGS) -c -o $@ $<
$(BUILD)/cpcM_stdstring.o: $(CPC)/libretro-common/string/stdstring.c | $(BUILD)
	$(CC) $(CPC_CFLAGS) -c -o $@ $<
$(BUILD)/cpcM_compat_strl.o: $(CPC)/libretro-common/compat/compat_strl.c | $(BUILD)
	$(CC) $(CPC_CFLAGS) -c -o $@ $<
$(BUILD)/cpcM_fopen_utf8.o: $(CPC)/libretro-common/compat/fopen_utf8.c | $(BUILD)
	$(CC) $(CPC_CFLAGS) -c -o $@ $<
$(BUILD)/cpcM_encoding_utf.o: $(CPC)/libretro-common/encodings/encoding_utf.c | $(BUILD)
	$(CC) $(CPC_CFLAGS) -c -o $@ $<
$(BUILD)/cpcM_rtime.o: $(CPC)/libretro-common/time/rtime.c | $(BUILD)
	$(CC) $(CPC_CFLAGS) -c -o $@ $<
$(BUILD)/cpcM_memalign.o: $(CPC)/libretro-common/memmap/memalign.c | $(BUILD)
	$(CC) $(CPC_CFLAGS) -c -o $@ $<
$(BUILD)/cpc_host.o: $(CPC)/cpc_host.c | $(BUILD)
	$(CC) $(CPC_CFLAGS) $(INCLUDES) -I$(CPC)/libretro-common/include -c -o $@ $<
$(BUILD)/cpc_fs.o: $(CPC)/cpc_fs.c | $(BUILD)
	$(CC) $(CFLAGS) $(INCLUDES) -I$(CPC)/libretro-common/include -c -o $@ $<
# Батч-ренейм глобалов ядра в cpc_* (как a8): после сборки, перед линком.
# cpc_fs.o ВХОДИТ в набор: он определяет rf*/filestream-API (cpc_rfopen и голые
# rfeof/rferror/...), поэтому rf* попадают в CANON и голые ссылки ядра
# (fopen→rfopen по file_stream_transforms.h) переименовываются в cpc_* — иначе
# они резолвятся в чужие стабы gpgx_missing.o (rfopen=NULL → DSK Error).
# cpc_host.o НЕ входит — держит внешние имена (emu_run_cpc) и зовёт cpc_retro_*.
$(BUILD)/cpc_renamed.stamp: $(CPC_OBJS) $(BUILD)/cpc_fs.o
	$(TOP)h3_bare/cores/cpc_rename.sh $(CPC_OBJS) $(BUILD)/cpc_fs.o
	touch $@

# ---- Commodore 64 (Frodo / r-type/frodo-libretro, V4_2), ядро в h3_bare/cores/frodo ----
# r1284 (замена VICE): x64sc мёртвый на H3 (тёмный/пустой кадр — рендер
# VIC-II, владелец подтвердил на стенде). Путь закрыт, VICE удалён.
# Frodo — честный C64 (BASIC V2, PAL/NTSC), BIOS вшиты (Src/Basic_ROM.h,
# Kernal_ROM.h, Char_ROM.h, 1541_ROM.h). libco НЕ используем: NO_LIBCO —
# синхронный retro_run() без переключения контекста (как v: C64_retro.i).
# GUI-слой (libretro/gui/SDL) НЕ собирается — enter_gui/gui_poll_events
# заглушены в core-mapper.cpp; минимальный набор Src на GUI не ссылается.
# Host-слой frodo_host.o держит внешние имена (emu_run_frodo, fs_register)
# и зовёт frodo_retro_*; глобалы набора переименовываются в frodo_*.
# Сборка C++ БЕЗ -ffreestanding (как Gearcoleco/CPS1/UAE4All): newlib
# freestanding не даёт hosted-заголовков, ломаются std::vector/STDIN.
FRODO_ROOT := $(TOP)h3_bare/cores/frodo
FRODO_INC  := -I$(FRODO_ROOT) -I$(FRODO_ROOT)/Src \
	-I$(FRODO_ROOT)/shim \
	-I$(FRODO_ROOT)/libretro/core -I$(FRODO_ROOT)/libretro/include \
	-I$(FRODO_ROOT)/libretro/emu -I$(FRODO_ROOT)/libretro
FRODO_CFLAGS := -mcpu=cortex-a7 -mfpu=neon -mfloat-abi=softfp -marm \
	-Wall -O2 -fno-strict-aliasing -fwrapv \
	-fno-exceptions -fno-rtti -fno-threadsafe-statics -fpermissive \
	-DORANGE_PI_ONE -DALLWINNER_BARE_METAL -DNDEBUG -D__LIBRETRO__ \
	-DNO_LIBCO -DHAVE_CONFIG_H -DPRECISE_CPU_CYCLES=1 -DPRECISE_CIA_CYCLES=1 \
	-DPC_IS_POINTER=0 -DKBD_LANG=0 -DFRODO_HPUX_REV=0 \
	-Wno-unused -Wno-unused-parameter -Wno-sign-compare -Wno-parentheses \
	-Wno-format -Wno-misleading-indentation
# Состав: Src C++ (ядро) + libretro-обвязка (libretro-core + core-mapper + graph).
# main.cpp включает main_retro.i; Display.cpp — Display_retro.i; C64.cpp —
# C64_retro.i; SID.cpp — SID_retro.i; Prefs.cpp — Prefs_retro.i.
FRODO_REL_CXX := \
	Src/main Src/Display Src/Prefs Src/SID Src/REU Src/IEC Src/1541fs \
	Src/1541d64 Src/1541t64 Src/1541job Src/SAM \
	Src/C64 Src/CPUC64 Src/VIC Src/CIA Src/CPU1541 \
	libretro/core/libretro-core libretro/core/core-mapper libretro/core/graph
FRODO_OBJS := $(foreach f,$(FRODO_REL_CXX),$(BUILD)/fro_$(subst /,_,$(f)).o)
# Ядро без host-слоя: ренеймим СИМВОЛЫ только ядра (host держит внешние имена).
FRODO_CORE_OBJS := $(filter-out $(BUILD)/frodo_host.o,$(FRODO_OBJS))
FRODO_OBJS += $(BUILD)/frodo_host.o
OBJ += $(FRODO_OBJS)

# Правила: явные имена объектов -> путь в дереве (как u4a; паттерн fro_%.o
# не восстановил бы путь из имени с подчёркиваниями).
define FRODO_RULE_cpp
$(BUILD)/fro_$(subst /,_,$(1)).o: $(FRODO_ROOT)/$(1).cpp | $(BUILD)
	$(CXX) $(FRODO_CFLAGS) $(FRODO_INC) $(INCLUDES) $(DEPFLAGS) -c -o $$@ $$<
endef
$(foreach f,$(FRODO_REL_CXX),$(eval $(call FRODO_RULE_cpp,$(f))))
# r1284: libretro-core.cpp подключает cmdline.c через #include — без явной
# зависимости правка cmdline.c не пересобирает объект (тот же класс, что
# pico_sh2_compiler.o/emit_arm.c, uae4all/libretro-core.cpp).
$(BUILD)/fro_libretro_core_libretro-core.o: $(FRODO_ROOT)/libretro/core/cmdline.c
$(BUILD)/frodo_host.o: $(TOP)h3_bare/cores/frodo_host.c | $(BUILD)
	$(CC) $(FRODO_CFLAGS) $(FRODO_INC) $(INCLUDES) $(DEPFLAGS) -c -o $@ $<
# Стабы POSIX для Frodo (chdir/sigaction — нет в bare-metal fs_layer)
$(BUILD)/frodo_stubs.o: $(TOP)h3_bare/cores/frodo_stubs.c | $(BUILD)
	$(CC) $(FRODO_CFLAGS) $(FRODO_INC) $(INCLUDES) $(DEPFLAGS) -c -o $@ $<
OBJ += $(BUILD)/frodo_stubs.o
# Батч-ренейм глобалов набора в frodo_* (как a8/cpc/u4a): после сборки, перед
# линком. BSS ядра (Retro_Screen 4 МБ и др.) выносим в .frodo_bss (NOLOAD,
# зона бывшего .vice_bss 0x52000000..0x53E00000) — иначе переполнит общий
# .bss (его лимит 0x44C00000, свободно <1 МБ). Переименование секции — на
# КАЖДОМ объекте ДО батч-ренейма символов (как a8/vice). Host-слой
# (frodo_host.o) НЕ входит — держит внешние имена (emu_run_frodo) и зовёт
# frodo_retro_*. Стабы usleep/gettimeofday — uae4all_stubs.c/fs_layer.c.
$(BUILD)/frodo_renamed.stamp: $(FRODO_OBJS) $(TOP)h3_bare/cores/frodo_rename.sh
	for o in $(FRODO_CORE_OBJS); do arm-none-eabi-objcopy --rename-section .bss=.frodo_bss "$$o" "$$o" || exit 1; done
	$(TOP)h3_bare/cores/frodo_rename.sh $(FRODO_CORE_OBJS)
	touch $@

# ---- Enterprise 64/128 (ep128emu / istvan-v/ep128emu) ----
# Vendored в h3_bare/cores/ep128emu/ (src + z80 + roms.hpp — BIOS вшиты).
# Обходим libretro-обвязку core/ и VMThread (pthread): host-слой ep_host.cpp
# инстанцирует Ep128::Ep128VM напрямую и зовёт run(мкс) синхронно.
# Модель 64/128 задаётся через ep_set_model() (resetMemoryConfiguration +
# вшитые ROM exos20/basic20 vs exos21/basic21).
# Сборка C++ БЕЗ -fno-exceptions: движок сплошь на throw/catch (исключения
# обязательны). global-переменные/имена в namespace Ep128*/Ep128Emu — уникальны,
# конфликтов с другими ядрами нет.
EP_ROOT := $(TOP)h3_bare/cores/ep128emu
EP_INC  := -I$(EP_ROOT) -I$(EP_ROOT)/src -I$(EP_ROOT)/z80
EP_CFLAGS := -mcpu=cortex-a7 -mfpu=neon -mfloat-abi=softfp -marm \
	-Wall -O2 -std=gnu++11 -fno-threadsafe-statics \
	-DORANGE_PI_ONE -DALLWINNER_BARE_METAL -DNDEBUG \
	-DEP128EMU_BARE_METAL -DEP128EMU_LIBRETRO_CORE -DEXCLUDE_SOUND_LIBS \
	-Wno-unused -Wno-unused-parameter -Wno-sign-compare -Wno-missing-field-initializers
# Состав движка (Enterprise-only; emucfg/cfg_db/dotconf — не нужны, т.к.
# конфигурируем VM напрямую). Плюс host-слой ep_host.cpp.
EP_REL_CXX := \
	z80/z80 z80/z80funcs2 \
	src/ep128vm src/memory src/ioports src/wd177x src/ide src/ep_fdd \
	src/dave src/nick src/fileio src/vm src/display src/epmemcfg \
	src/snapshot src/bplist src/system src/compress src/comprlib \
	src/decompm2 src/joystick src/soundio src/snd_conv src/tape \
	src/debuglib src/videorec src/cfg_db
# cfg_db.cpp на bare-metal: dotconf-зависимые saveState(*)/loadState(*)/колбэк
# обёрнуты #ifndef EP128EMU_BARE_METAL, поэтому dotconf.c в состав НЕ входит.
# videorec (VideoCapture) нужен по линковке ep128vm (virtual vsyncStateChange),
# debuglib (listZ80Registers/parseHexNumberEx/Z80Disassembler) — ep128vm/vm.
EP_OBJS := $(foreach f,$(EP_REL_CXX),$(BUILD)/ep_$(subst /,_,$(f)).o)
EP_OBJS += $(BUILD)/ep_host.o
OBJ += $(EP_OBJS)

define EP_RULE_cpp
$(BUILD)/ep_$(subst /,_,$(1)).o: $(EP_ROOT)/$(1).cpp | $(BUILD)
	$(CXX) $(EP_CFLAGS) $(EP_INC) $(INCLUDES) $(DEPFLAGS) -c -o $$@ $$<
endef
$(foreach f,$(EP_REL_CXX),$(eval $(call EP_RULE_cpp,$(f))))
# Пустой ROM-сегмент сбрасывается, но директория roms/ только для заголовков —
# файла epfileio.rom в файле не грузим (вшит в roms.hpp).
$(BUILD)/ep_src_epmemcfg.o: $(EP_ROOT)/roms/roms.hpp
$(BUILD)/ep_host.o: $(TOP)h3_bare/cores/ep_host.cpp | $(BUILD)
	$(CXX) $(EP_CFLAGS) $(EP_INC) $(INCLUDES) $(DEPFLAGS) -c -o $@ $<

# ---- Amiga (UAE4All / libretro-порт Chips, замена PUAE r1243) ----
# Vendored в h3_bare/cores/uae4all/ (ядро src + libretro обвязка + deps/libz).
# Сборка libretro-режима; CPU-ядро — Cyclone (ARM ассемблерная, самый быстрый
# на Cortex-A7). zfile/savestate используют zlib — своя копия deps/libz.
# Глобалы набора (memory/custom/sound/...) конфликтуют с другими ядрами —
# uae4all_rename.sh (префикс u4a_). Host-слой uae4all_host.o НЕ входит в набор.
# Правила: явный список (паттерн u4a_%.o конфликтует с wildcard-объектами).
U4A_ROOT := $(TOP)h3_bare/cores/uae4all
# .cpp верхнего уровня (в src/) + m68k (cyclone), vkbd, libretro-обвязка
U4A_CPP := src/audio src/autoconf src/blitfunc src/blittable src/blitter src/cia \
	src/compiler src/custom src/disk src/drawing src/ersatz src/gfxutil src/gui \
	src/keybuf src/main src/md-support src/memory src/missing src/retrogfx \
	src/savedisk src/savestate src/sound_retro src/writelog src/zfile
U4A_CPP += src/m68k/cyclone/m68k_intrf src/m68k/m68k_cmn_intrf src/vkbd/vkbd
U4A_CPP += libretro/core/libretro-core libretro/core/core-mapper libretro/core/graph libretro/core/vkbd
# .s (Cyclone) + zlib (из копии deps/libz)
U4A_ASM := src/m68k/cyclone/cyclone src/m68k/cyclone/memhandlers
U4A_Z   := adler32 compress crc32 deflate gzclose gzlib gzread gzwrite \
	inffast inflate inftrees trees uncompr zutil
U4A_OBJS := $(foreach f,$(U4A_CPP),$(BUILD)/u4a_$(subst /,_,$(f)).o) \
            $(foreach f,$(U4A_ASM),$(BUILD)/u4a_$(subst /,_,$(f)).o) \
            $(foreach f,$(U4A_Z),$(BUILD)/u4a_z_$(f).o)
OBJ += $(U4A_OBJS) $(BUILD)/u4a_host.o
U4A_INC := -I$(U4A_ROOT) -I$(U4A_ROOT)/src -I$(U4A_ROOT)/src/include \
	-I$(U4A_ROOT)/src/menu -I$(U4A_ROOT)/src/vkbd \
	-I$(U4A_ROOT)/libretro/core -I$(U4A_ROOT)/libretro/include -I$(U4A_ROOT)/deps/libz
# C++-ядро — БЕЗ -ffreestanding (как Gearcoleco/CPS1 C++): newlib freestanding
# не даёт hosted-заголовков (requires_hosted.h), ломается malloc/atoi/PRId64.
# r1246: -mfpu=vfpv3-d16 ВМЕСТО neon. Причина (стенд r1245): Cyclone (asm m68k)
# зовёт C-функции с SP, не выровненным на 8 по AAPCS, а gcc с NEON генерит
# `vld1.64 {d16-d17},[sp :64]` — этот вариант требует 8-байтного выравнивания
# и даёт Alignment fault (LPAE DFSR=0x21) на стеке. VFP (vldr/vstr) терпит
# 4-байтное выравнивание, поэтому NEON из этого набора убираем — ядру он не
# нужен (целочисленная эмуляция), а остальные ядра собираются с NEON как прежде.
U4A_CFLAGS := -mcpu=cortex-a7 -mfpu=vfpv3-d16 -mfloat-abi=softfp -marm \
	-std=gnu99 -Wall -Wextra -O3 -fomit-frame-pointer -fno-strict-aliasing -fwrapv \
	-fno-exceptions -fno-rtti -fno-threadsafe-statics \
	-DORANGE_PI_ONE -DALLWINNER_BARE_METAL -DNDEBUG -D__LIBRETRO__ \
	-DNO_MAIN_IN_MAIN_C -DNO_VKBD -DEMULATED_JOYSTICK -DUSE_ZFILE=1 -DCYCLONE_CORE=1 \
	-DUSE_CYCLONE_CORE -DUSE_CYCLONE_MEMHANDLERS -DUSE_FAME_CORE -DUSE_UNDERSCORE \
	-DOS_WITHOUT_MEMORY_MANAGEMENT -DROM_PATH_PREFIX=\"./\" -DDATA_PREFIX=\"./data/\" -DSAVE_PREFIX=\"./\" \
	-Wno-unused -Wno-unused-parameter -Wno-sign-compare -Wno-parentheses
# Правила: явные имена объектов -> путь в дереве
define U4A_RULE_cpp
$(BUILD)/u4a_$(subst /,_,$(1)).o: $(U4A_ROOT)/$(1).cpp | $(BUILD)
	$(CXX) $(U4A_CFLAGS) $(U4A_INC) $(INCLUDES) -Wno-register -c -o $$@ $$<
endef
$(foreach f,$(U4A_CPP),$(eval $(call U4A_RULE_cpp,$(f))))
# r1247: libretro-core.cpp подключает cmdline.cpp через #include — без явной
# зависимости правка cmdline.cpp не пересобирала объект (тот же класс, что
# pico_sh2_compiler.o/emit_arm.c). Держим путь в форме $(U4A_ROOT).
$(BUILD)/u4a_libretro_core_libretro-core.o: $(U4A_ROOT)/libretro/core/cmdline.cpp
define U4A_RULE_s
$(BUILD)/u4a_$(subst /,_,$(1)).o: $(U4A_ROOT)/$(1).s | $(BUILD)
	$(AS) $(U4A_CFLAGS) $(U4A_INC) $(INCLUDES) -c -o $$@ $$<
endef
$(foreach f,$(U4A_ASM),$(eval $(call U4A_RULE_s,$(f))))
define U4A_RULE_z
$(BUILD)/u4a_z_$(1).o: $(U4A_ROOT)/deps/libz/$(1).c | $(BUILD)
	$(CC) $(U4A_CFLAGS) $(U4A_INC) $(INCLUDES) -c -o $$@ $$<
endef
$(foreach f,$(U4A_Z),$(eval $(call U4A_RULE_z,$(f))))
$(BUILD)/u4a_host.o: $(TOP)h3_bare/cores/uae4all_host.c | $(BUILD)
	$(CC) $(U4A_CFLAGS) $(U4A_INC) $(INCLUDES) -c -o $@ $<
# Вшитые BIOS (правило владельца): Kickstart 1.3 + Workbench 1.3 через
# существующий kickstart_data.S (puae) — символы puae_kick13_rom/wb13_adf
# переиспользуются host-слоем uae4all (те же .incbin).
$(BUILD)/u4a_kickstart_data.o: $(TOP)h3_bare/cores/puae/kickstart_data.S $(TOP)h3_bare/cores/puae/bios/kick34005.A500 $(TOP)h3_bare/cores/puae/bios/wb13.adf | $(BUILD)
	$(AS) $(U4A_CFLAGS) -I$(TOP)h3_bare/cores/puae -x assembler-with-cpp -c -o $@ $<
OBJ += $(BUILD)/u4a_kickstart_data.o
# Стабы POSIX-функций, которых нет в bare-metal (glob/usleep — не в fs_layer)
$(BUILD)/u4a_stubs.o: $(TOP)h3_bare/cores/uae4all_stubs.c | $(BUILD)
	$(CC) $(U4A_CFLAGS) $(U4A_INC) $(INCLUDES) -c -o $@ $<
OBJ += $(BUILD)/u4a_stubs.o
$(BUILD)/u4a_renamed.stamp: $(U4A_OBJS) $(TOP)h3_bare/cores/uae4all_rename.sh
	$(TOP)h3_bare/cores/uae4all_rename.sh $(U4A_OBJS)
	touch $@

# ---- CPS-1 (FinalBurn Neo, Capcom Play System 1) ----
# Vendored в h3_bare/cores/cps1/ (не libretro-ядро, а «нативный» FBNeo:
# host сам выбирает драйвер и крутит BurnDrvFrame). Собственные флаги
# из VENDOR.md: -D__fastcall= -DLSB_FIRST=1 -DEMU_M68K -DFBNEO_DEBUG.
# r1850: -DEMU_M68K в флагах не нужен — m68000_intf.h определяет его сам
# (переопределение давало warning на каждом файле с этим заголовком).
# fm.c/ay8910.c/ym2151.c компилируются КАК C (gcc) — иначе имена C++
# и линковка рассыпается. m68kops.c/h генерируются нативным m68kmake.
# Конфликтующие с другими ядрами символы (m68k*/YM2612*) переименовываются
# cps1_rename.sh (см. заметки про BK/PCE).
CPS1 := $(TOP)h3_bare/cores/cps1
CPS1_ZLIB := $(TOP)h3_bare/cores/fuse/zlib
CPS1_INC := -I$(CPS1)/src -I$(CPS1)/src/burn -I$(CPS1)/src/burn/devices \
	-I$(CPS1)/src/burn/snd -I$(CPS1)/src/burn/drv/capcom \
	-I$(CPS1)/src/cpu -I$(CPS1)/src/cpu/m68k -I$(CPS1)/src/cpu/z80 -I$(CPS1)/src/intf/cd \
	-I$(CPS1)/src/cpu/nec -I$(CPS1)/src/cpu/z180 -I$(CPS1)/src/cpu/m6805 -I$(CPS1)/src/cpu/tms32010 \
	-I$(CPS1)/src/cpu/i8051 -I$(CPS1)/src/cpu/i8039 -I$(CPS1)/src/cpu/i8x41 -I$(CPS1)/src/cpu/upd7810 \
	-I$(CPS1)/src/burn/drv/sega -I$(CPS1)/src/burn/drv/namco \
	-I$(CPS1)/src/burn/drv/taito -I$(CPS1)/src/burn/drv/dataeast \
	-I$(CPS1)/src/burn/drv/psikyo -I$(CPS1)/src/burn/drv/midway \
	-I$(CPS1)/src/burn/drv/irem -I$(CPS1)/src/burn/drv/konami -I$(CPS1)/src/cpu/konami \
    -I$(CPS1)/src/cpu/m6502 -I$(CPS1)/src/cpu/h6280 -I$(CPS1)/src/cpu/t11 \
	-I$(BUILD) -I$(CPS1_ZLIB) $(INCLUDES)
CPS1_CFLAGS := -mcpu=cortex-a7 -mfpu=neon -mfloat-abi=softfp -marm -ffreestanding $(DEPFLAGS) \
	-Wall -Wextra -O3 -fomit-frame-pointer -fno-strict-aliasing -fwrapv \
	-DORANGE_PI_ONE -DALLWINNER_BARE_METAL -DNDEBUG \
	-D__fastcall= -DLSB_FIRST=1
# r1822: вендор FBNeo — сравнения знаков/скобки/const на кастах (C-часть).
CPS1_CFLAGS += -Wno-sign-compare -Wno-parentheses -Wno-ignored-qualifiers \
	-Wno-unused-parameter -Wno-unused-variable -Wno-comment
# не даёт <cmath>/tr1/free, на что опирается FBNeo.
CPS1_CXXFLAGS := -mcpu=cortex-a7 -mfpu=neon -mfloat-abi=softfp -marm $(DEPFLAGS) \
	-Wall -Wextra -O3 -fomit-frame-pointer -fno-strict-aliasing -fwrapv \
	-DORANGE_PI_ONE -DALLWINNER_BARE_METAL -DNDEBUG \
    -D__fastcall= -DLSB_FIRST=1 \
    -fno-exceptions -fno-rtti -fno-threadsafe-statics \
    -Wno-write-strings   # r1822: вендор FBNeo — литералы в char* (стиль C++98)
    # r1822: вендор FBNeo — register (C++17), неиспользуемые параметры/переменные,
    # комментарии-в-комментарии; наш код по этим флагам чист (см. HANDOVER).
CPS1_CXXFLAGS += -Wno-register -Wno-unused-parameter -Wno-comment -Wno-unused-variable
# r1822: плюс стилевые (C++-часть FBNeo) — знаки, скобки, const, инициализаторы.
CPS1_CXXFLAGS += -Wno-sign-compare -Wno-parentheses -Wno-ignored-qualifiers \
	-Wno-missing-field-initializers -Wno-misleading-indentation

# r1767: чистый FBNeo — единственное ядро 68000 это Musashi.
M68K_IFACE_OBJ   := $(BUILD)/c1i_m68000_intf.o

# r1770: оптимизированный рендер Sega — отдельный файл-слой
# (h3_bare/cores/cps1_opt/sys16_gfx_opt.cpp); эталонный файл FBNeo не правится.
# Откат к эталонному рендеру — `make SEGA_RENDER_OPT=0` (после смены: make clean).
SEGA_RENDER_OPT ?= 1

# r1783: System 2 — быстрый путь слоёв в opt-копии драйвера
# (h3_bare/cores/cps1_opt/d_namcos2_opt.cpp); вендорный d_namcos2.cpp не
# правится. Откат: `make NAMCO_OPT=0` (после смены флага — make clean).
NAMCO_OPT ?= 1
# r1791: System 24 — opt-копия драйвера
# (h3_bare/cores/cps1_opt/d_sys24_opt.cpp): DrvFrame без суб-строчного
# кванта (MULT 4→1) — в 4 раза меньше вызовов Musashi на кадр.
# Откат: `make SEGAC2_OPT=0` (после смены флага — make clean).
SEGAC2_OPT ?= 1
# r1794: Irem M92/M107 — opt-копии драйверов (DrvFrame-квант 2048→256).
# Откат: `make M92_OPT=0` (после смены флага — make clean).
M92_OPT ?= 1

CPS1_BURN  := burn burn_bitmap burn_gun burn_led burn_memory burn_pal burn_sha1 burn_shift burn_sound cheat debug_track hiscore load tilemap_generic tiles_generic timer vector
CPS1_CAP   := cps cps2_crpt cps_config cps_draw cps_mem cps_obj cps_pal cps_run cps_rw cps_scr cpsr cpsrd cpst ctv d_cps1 d_cps2 fcrash_snd kabuki ps ps_m ps_z qs qs_c qs_z sf2mdt_snd d_mitchell
CPS1_DEV   := eeprom i2ceeprom timekpr resnet nmk112 watchdog taito_m68705 mc8123 8255ppi dtimer 6821pia mb87078 atariic atarimo atarijsa slapstic x2212 avgdvg mathbox
CPS1_SND   := burn_ym2151 burn_ym2203 msm5205 msm6295 samples dac segapcm upd7759 burn_ym2413 burn_ym2612 rf5c68 pokey tms5220 hc55516 vlm5030 multipcm asteroids bzone redbaron llander
CPS1_SNDC  := fm ym2151 fmopl ym2413 ym2612 ay8910
CPS1_Z80   := z80 z80ctc z80daisy z80pio
# Midway T-unit (r1660): драйвер + звук DCS (MK2) на ADSP2100.
CPS1_MID   := midtunit d_tunit dcs2k
# Irem M72 (r1670): R-Type, R-Type II, Image Fight, X Multiply, Gallop.
# CPU V30 (nec) + Z80, YM2151, DAC, защитный mcs51 (i8051) — всё уже в сборке.
# Irem M62 (r1831): Kung-Fu Master, Lode Runner 1–4 и др.; CPU M6803 (есть
# в cpu/m6800), звук irem_sound (AY8910 ×2 + MSM5205 + samples/DAC).
# Atari System 1 (r1834): Marble Madness, Indiana Jones, Road Blasters,
# Road Runner, Peter Pack Rat. CPU M6502 (есть), звук JSA (YM2151+MSM6295+
# POKEY+TMS5220), видео MO (atarimo). Объекты — префикс c1at_.
CPS1_ATARI := d_atarisy1 d_atarisy2
CPS1_IREM  := d_m62 irem_sound d_m72 irem_cpu
# Konami 68000 (r1787): составы объявлены здесь — CPS1_OBJ (:=) ниже
# раскрывается немедленно, правила сборки — в секции Konami после Data East.
# r1852: Contra (6809/HD6309, K007121/K007452), Gradius III и Xexex (68000,
# konamiic/K007232/K054539) — те же правила c1ko_ (drv/konami).
CPS1_KON  := d_tmnt d_xmen d_simpsons d_vendetta d_gijoe konamiic k052109 k053251 k051960 k053245 k053247 k054000 k051733 k053250 k055555 k054338 k056832 konamigx d_contra d_gradius3 d_xexex k007121 k007452
# k051316/k053936 — общие видеомодули Konami (devices), не в drv/konami.
CPS1_KOND := k051316 k053936
# Sega System C2 + System 24 (r1788): Columns/Puyo, Gain Ground, Hot Rod,
# Bonanza Bros. Общие устройства — FD1094 (d_sys24), SN76496/YM2612/upd7759.
CPS1_SEGC2 := d_segac2 d_sys24 d_segas32
CPS1_KONS := k053260 k054539 k007232
# Irem M92/M107 (r1793): Hook, In the Hunt, R-Type Leo, Gunforce 1/2,
# Undercover Cops, Ninja Baseball Batman, Lethal Thunder, Dream Soccer '94.
# CPU V33 (nec) уже в сборке; звук GA20 (iremga20), PIC 8259, YM2151, OKI.
CPS1_M92  := d_m92 d_m107
CPS1_M92D := pic8259
CPS1_M92S := iremga20
# Technos (r1853): Double Dragon 1/2 (pre90s/d_ddragon), China Gate
# (pre90s/d_chinagat), Bogeyman (pre90s/d_bogeyman), WWF Superstars
# (pre90s/d_wwfsstar); Double Dragon 3 (pst90s/d_ddragon3) и WWF WrestleFest
# (pst90s/d_wwfwfest). CPU 6809/HD6309/68000/Z80/6502, звук YM2151+MSM6295/
# MSM5205/AY8910 — всё в дереве. ROM-каталог /roms/technos.
CPS1_TEC  := d_ddragon d_chinagat d_bogeyman d_wwfsstar
# r1893: d_hyperpac (pst90s) — Snow Bros; правило c1p9_ общее с Technos.
CPS1_TEC9 := d_ddragon3 d_wwfwfest d_hyperpac
# r1855: Classics Vol. 2 (pre90s): Rygar (d_tecmo), Solomon's Key (d_solomon),
# Ninja Kid II (d_ninjakd2), Punch-Out!! (d_punchout), Popeye (d_popeye),
# Mr. Do! (d_mrdo). CPU Z80/M6502 — в дереве; звук YM3812 (CPS1_SND3),
# MC8123, NES APU, VLM5030, AY8910, SN76496/MSM5205 — все в сборке.
# r1893: Buster Bros./Pang (bbros, d_mitchell) и Snow Bros (snowbros,
# d_hyperpac) — в /roms/classics2; Snow Bros помечен MISC_POST90S.
CPS1_ARC2 := d_tecmo d_solomon d_ninjakd2 d_punchout d_popeye d_mrdo d_ccastles
# r1859: Sega System E (Fantasy Zone II) — drv/sega/d_segae.cpp, Z80 (MC8123) +
# SN76496; правило c1sea_ (отдельно от c1c2_ System C2/24).
CPS1_SEAE := d_segae
# r1861: Sega Super Scaler (Hang-On, Enduro Racer, Out Run, Super Hang-On):
# d_hangon/d_outrun (drv/sega) на существующих sys16_run/gfx; правило c1ssc_.
CPS1_SSC := d_hangon d_outrun
# Sega System 1 + Zaxxon (r1799): Flicky, My Hero, Gardia, Congo Bongo, Zaxxon,
# Super Zaxxon, Future Spy, Ixion, Tip Top. CPU Z80 (в дереве) + i8751 (mcs51,
# уже в сборке); звук SN76496/сэмплы; MC-8123, 8255PPI, dtimer — в CPS1_DEV.
# ROM-каталог /roms/segasys1; кадр 256×224 (System 1) и 224×256 (Zaxxon).
CPS1_SYS1 := d_sys1 d_zaxxon
# Arcade-классика (r1800): d_dkong (65 драйверов) и d_invaders (10) —
# Z80 + i8035 (mcs48), 8257 DMA, TMS5110, NES APU; кадр 224×256 (вертикальный).
# ROM-каталог /roms/arcade; HARDWARE_MISC_PRE90S + DRV_SYSTEM "Miscellaneous".
# r1840: Williams 6809 (defender/joust/robotron/sinistar/bubbles) —
# drv/pre90s, CPU M6809+M6800 (PIA 6821), звук DAC/HC55516.
CPS1_ARCD  := d_dkong d_invaders d_williams
# r1890: Atari vector — Tempest, Star Wars, Battlezone, Asteroids/Asteroids
# Deluxe (M6502/M6809 + POKEY/TMS5220 + AVG/DVG + mathbox). ROM /roms/atarivec.
CPS1_VEC   := d_tempest d_starwars d_bzone d_asteroids
CPS1_VEC_OBJ := $(addprefix $(BUILD)/c1pk_,$(addsuffix .o,$(CPS1_VEC)))
$(CPS1_VEC_OBJ) $(BUILD)/c1b_vector.o $(BUILD)/c1d_avgdvg.o $(BUILD)/c1d_mathbox.o \
$(BUILD)/c1s_asteroids.o $(BUILD)/c1s_bzone.o $(BUILD)/c1s_redbaron.o $(BUILD)/c1s_llander.o: \
	CPS1_CXXFLAGS += -ffunction-sections -fdata-sections
# r1893: d_mitchell и d_hyperpac содержат десятки игр — лишние секции
# отбрасывает компоновщик (--gc-sections), нужные Bbros/Snowbros остаются.
$(BUILD)/c1c_d_mitchell.o $(BUILD)/c1p9_d_hyperpac.o: \
	CPS1_CXXFLAGS += -ffunction-sections -fdata-sections
# Capcom pre90s (r1851): 1942/1943/Ghouls n Ghosts/Commando/Gunsmoke/Bionic
# Commando/Side Arms/SonSon/Black Tiger. CPU Z80/M6809/M68000 + mcs51 (защита),
# звук AY8910/YM2203/YM2151, watchdog, burn_pal — всё уже в сборке.
CPS1_CAP9  := d_1942 d_1943 d_gng d_commando d_gunsmoke d_bionicc d_sidearms d_sonson d_blktiger
CPS1_ARCDD := 8257dma
CPS1_ARCPS := tms5110 nes_apu
CPS1_ARCC  := mcs48
# r1666: ядро TMS34010 — src/cpu/tms34010 (переписанное ядро FBNeo).
# Старое src/cpu/tms34 удалено вместе с переходом (r1667).
CPS1_TUCORE_OBJ := $(BUILD)/c1t34n_tms34010.o $(BUILD)/c1t34n_tms34010_optable.o \
                   $(BUILD)/c1i_tms34010_intf.o $(BUILD)/c1i_tms34010_compat.o

OBJ += $(addprefix $(BUILD)/c1b_,$(addsuffix .o,$(CPS1_BURN)))
OBJ += $(addprefix $(BUILD)/c1c_,$(addsuffix .o,$(CPS1_CAP)))
OBJ += $(addprefix $(BUILD)/c1d_,$(addsuffix .o,$(CPS1_DEV)))
OBJ += $(addprefix $(BUILD)/c1s_,$(addsuffix .o,$(CPS1_SND)))
OBJ += $(addprefix $(BUILD)/c1sc_,$(addsuffix .o,$(CPS1_SNDC)))
OBJ += $(addprefix $(BUILD)/c1z_,$(addsuffix .o,$(CPS1_Z80)))
OBJ += $(addprefix $(BUILD)/c1mw_,$(addsuffix .o,$(CPS1_MID)))
OBJ += $(addprefix $(BUILD)/c1ir_,$(addsuffix .o,$(CPS1_IREM)))
OBJ += $(addprefix $(BUILD)/c1at_,$(addsuffix .o,$(CPS1_ATARI)))
OBJ += $(addprefix $(BUILD)/c1ir_,$(addsuffix .o,$(CPS1_M92)))
OBJ += $(addprefix $(BUILD)/c1d_,$(addsuffix .o,$(CPS1_M92D)))
OBJ += $(addprefix $(BUILD)/c1s_,$(addsuffix .o,$(CPS1_M92S)))
OBJ += $(addprefix $(BUILD)/c1s1_,$(addsuffix .o,$(CPS1_SYS1)))
OBJ += $(addprefix $(BUILD)/c1pk_,$(addsuffix .o,$(CPS1_ARCD)))
OBJ += $(addprefix $(BUILD)/c1pk_,$(addsuffix .o,$(CPS1_VEC)))
OBJ += $(addprefix $(BUILD)/c1pk_,$(addsuffix .o,$(CPS1_CAP9)))
OBJ += $(addprefix $(BUILD)/c1pk_,$(addsuffix .o,$(CPS1_TEC)))
OBJ += $(addprefix $(BUILD)/c1p9_,$(addsuffix .o,$(CPS1_TEC9)))
OBJ += $(addprefix $(BUILD)/c1pk_,$(addsuffix .o,$(CPS1_ARC2)))
OBJ += $(addprefix $(BUILD)/c1sea_,$(addsuffix .o,$(CPS1_SEAE)))
OBJ += $(addprefix $(BUILD)/c1ssc_,$(addsuffix .o,$(CPS1_SSC)))
OBJ += $(addprefix $(BUILD)/c1d_,$(addsuffix .o,$(CPS1_ARCDD)))
OBJ += $(addprefix $(BUILD)/c1s_,$(addsuffix .o,$(CPS1_ARCPS)))
OBJ += $(addprefix $(BUILD)/c1mu_,$(addsuffix .o,$(CPS1_ARCC)))
OBJ += $(CPS1_TUCORE_OBJ) $(BUILD)/c1ads_adsp2100.o $(BUILD)/c1i_adsp2100_intf.o
OBJ += $(BUILD)/c1m_m68kcpu.o $(BUILD)/c1m_m68kops.o
OBJ += $(M68K_IFACE_OBJ) $(BUILD)/c1i_z80_intf.o
OBJ += $(BUILD)/c1x_stubs.o $(BUILD)/c1x_netg.o $(BUILD)/c1x_neostubs.o $(BUILD)/cps1_host.o

# Только объекты CPS-1 (для отладки цели cps1-obj)
CPS1_OBJ := $(addprefix $(BUILD)/c1b_,$(addsuffix .o,$(CPS1_BURN))) \
	$(addprefix $(BUILD)/c1c_,$(addsuffix .o,$(CPS1_CAP))) \
	$(addprefix $(BUILD)/c1d_,$(addsuffix .o,$(CPS1_DEV))) \
	$(addprefix $(BUILD)/c1s_,$(addsuffix .o,$(CPS1_SND))) \
	$(addprefix $(BUILD)/c1sc_,$(addsuffix .o,$(CPS1_SNDC))) \
	$(addprefix $(BUILD)/c1z_,$(addsuffix .o,$(CPS1_Z80))) \
	$(addprefix $(BUILD)/c1mw_,$(addsuffix .o,$(CPS1_MID))) \
	$(addprefix $(BUILD)/c1ir_,$(addsuffix .o,$(CPS1_IREM))) \
	$(addprefix $(BUILD)/c1at_,$(addsuffix .o,$(CPS1_ATARI))) \
	$(addprefix $(BUILD)/c1ko_,$(addsuffix .o,$(CPS1_KON))) \
	$(addprefix $(BUILD)/c1kd_,$(addsuffix .o,$(CPS1_KOND))) \
	$(addprefix $(BUILD)/c1c2_,$(addsuffix .o,$(CPS1_SEGC2))) \
	$(addprefix $(BUILD)/c1ir_,$(addsuffix .o,$(CPS1_M92))) \
	$(addprefix $(BUILD)/c1d_,$(addsuffix .o,$(CPS1_M92D))) \
	$(addprefix $(BUILD)/c1s_,$(addsuffix .o,$(CPS1_M92S))) \
	$(addprefix $(BUILD)/c1s1_,$(addsuffix .o,$(CPS1_SYS1))) \
	$(addprefix $(BUILD)/c1pk_,$(addsuffix .o,$(CPS1_ARCD))) \
	$(addprefix $(BUILD)/c1pk_,$(addsuffix .o,$(CPS1_VEC))) \
	$(addprefix $(BUILD)/c1pk_,$(addsuffix .o,$(CPS1_CAP9))) \
	$(addprefix $(BUILD)/c1pk_,$(addsuffix .o,$(CPS1_TEC))) \
	$(addprefix $(BUILD)/c1p9_,$(addsuffix .o,$(CPS1_TEC9))) \
	$(addprefix $(BUILD)/c1pk_,$(addsuffix .o,$(CPS1_ARC2))) \
	$(addprefix $(BUILD)/c1sea_,$(addsuffix .o,$(CPS1_SEAE))) \
	$(addprefix $(BUILD)/c1ssc_,$(addsuffix .o,$(CPS1_SSC))) \
	$(addprefix $(BUILD)/c1d_,$(addsuffix .o,$(CPS1_ARCDD))) \
	$(addprefix $(BUILD)/c1s_,$(addsuffix .o,$(CPS1_ARCPS))) \
	$(addprefix $(BUILD)/c1mu_,$(addsuffix .o,$(CPS1_ARCC))) \
	$(addprefix $(BUILD)/c1ks_,$(addsuffix .o,$(CPS1_KONS))) \
	$(BUILD)/c1cpuk_konami.o $(BUILD)/c1i_konami_intf.o \
	$(CPS1_TUCORE_OBJ) $(BUILD)/c1ads_adsp2100.o $(BUILD)/c1i_adsp2100_intf.o \
	$(BUILD)/c1m_m68kcpu.o $(BUILD)/c1m_m68kops.o \
	$(M68K_IFACE_OBJ) $(BUILD)/c1i_z80_intf.o \
	$(BUILD)/c1x_stubs.o $(BUILD)/c1x_netg.o $(BUILD)/c1x_neostubs.o $(BUILD)/cps1_host.o

HOSTCC ?= gcc
$(BUILD)/m68kmake: $(CPS1)/src/cpu/m68k/m68kmake.c | $(BUILD)
	$(HOSTCC) -O2 -I$(CPS1)/src/cpu/m68k -o $@ $<
# r1741: grouped target (&), иначе -j20 запускает m68kmake дважды параллельно
# на m68kops.c и m68kops.h — гонка портит сгенерированный файл (сборка из
# свежего клона давала другой размер бинарника).
$(BUILD)/m68kops.c $(BUILD)/m68kops.h &: $(BUILD)/m68kmake $(CPS1)/src/cpu/m68k/m68k_in.c
	$(BUILD)/m68kmake $(BUILD)/ $(CPS1)/src/cpu/m68k/m68k_in.c

# Паттерн-правила: C++ core-файлы -> c1*.o + cps1_rename.sh (objcopy)
$(BUILD)/c1b_%.o: $(CPS1)/src/burn/%.cpp | $(BUILD)
	$(CXX) $(CPS1_CXXFLAGS) $(CPS1_INC) -c -o $@.tmp $<
	$(TOP)h3_bare/cores/cps1_rename.sh $@.tmp && mv $@.tmp $@
$(BUILD)/c1c_%.o: $(CPS1)/src/burn/drv/capcom/%.cpp | $(BUILD)
	$(CXX) $(CPS1_CXXFLAGS) $(CPS1_INC) -c -o $@.tmp $<
	$(TOP)h3_bare/cores/cps1_rename.sh $@.tmp && mv $@.tmp $@
$(BUILD)/c1d_%.o: $(CPS1)/src/burn/devices/%.cpp | $(BUILD)
	$(CXX) $(CPS1_CXXFLAGS) $(CPS1_INC) -c -o $@.tmp $<
	$(TOP)h3_bare/cores/cps1_rename.sh $@.tmp && mv $@.tmp $@
$(BUILD)/c1s_%.o: $(CPS1)/src/burn/snd/%.cpp | $(BUILD)
	$(CXX) $(CPS1_CXXFLAGS) $(CPS1_INC) -c -o $@.tmp $<
	$(TOP)h3_bare/cores/cps1_rename.sh $@.tmp && mv $@.tmp $@
# C-файлы звука (fm.c — ОБЯЗАТЕЛЬНО как C, иначе YM* имена C++)
$(BUILD)/c1sc_ay8910.o: $(CPS1)/src/burn/snd/ay8910.c | $(BUILD)
	$(CC) $(CPS1_CFLAGS) $(CPS1_INC) -c -o $@.tmp $<
	$(TOP)h3_bare/cores/cps1_rename.sh $@.tmp && mv $@.tmp $@
$(BUILD)/c1sc_fm.o: $(CPS1)/src/burn/snd/fm.c | $(BUILD)
	$(CC) $(CPS1_CFLAGS) $(CPS1_INC) -c -o $@.tmp $<
	$(TOP)h3_bare/cores/cps1_rename.sh $@.tmp && mv $@.tmp $@
$(BUILD)/c1sc_ym2151.o: $(CPS1)/src/burn/snd/ym2151.c | $(BUILD)
	$(CC) $(CPS1_CFLAGS) $(CPS1_INC) -c -o $@.tmp $<
	$(TOP)h3_bare/cores/cps1_rename.sh $@.tmp && mv $@.tmp $@
$(BUILD)/c1sc_fmopl.o: $(CPS1)/src/burn/snd/fmopl.c | $(BUILD)
	$(CC) $(CPS1_CFLAGS) $(CPS1_INC) -c -o $@.tmp $<
	$(TOP)h3_bare/cores/cps1_rename.sh $@.tmp && mv $@.tmp $@
$(BUILD)/c1sc_ym2413.o: $(CPS1)/src/burn/snd/ym2413.c | $(BUILD)
	$(CC) $(CPS1_CFLAGS) $(CPS1_INC) -c -o $@.tmp $<
	$(TOP)h3_bare/cores/cps1_rename.sh $@.tmp && mv $@.tmp $@
$(BUILD)/c1sc_ym2612.o: $(CPS1)/src/burn/snd/ym2612.c | $(BUILD)
	$(CC) $(CPS1_CFLAGS) $(CPS1_INC) -c -o $@.tmp $<
	$(TOP)h3_bare/cores/cps1_rename.sh $@.tmp && mv $@.tmp $@

# добор звука из FBNeo (r0.305): ym3812 (Toaplan), upd7759 (NeoGeo), msm5232
# не в текущем линке (msm5232 требует C++ tr1); правило c1sd_ не нужно.
# Musashi CPU (C): m68kcpu/m68kops включают m68kops.h, ждём генерации.
# r1699: m68kdasm (отладочный дизассемблер) из линка исключён — без
# FBNEO_DEBUG он тянет SekDbgFetchWordDisassembler, которого в сборке нет,
# и на ходу он всё равно не нужен.
# r1792: Musashi — A/B флагов (как Z80_OPT): по умолчанию -O2 -mthumb.
# Причина: 2×68000 @ 10 МГц (System 24) упираются в интерпретатор, а не в
# число вызовов (r1791 дал ~5%); Thumb-2 у Musashi сокращает код и промахи
# L1I. Откат: `make M68K_OPT=-O3` (после смены флага — make clean).
M68K_OPT ?= -O2 -mthumb
$(BUILD)/c1m_%.o: CPS1_CFLAGS := $(filter-out -O3,$(CPS1_CFLAGS)) $(M68K_OPT)
$(BUILD)/c1m_%.o: $(CPS1)/src/cpu/m68k/%.c | $(BUILD)
	$(CC) $(CPS1_CFLAGS) $(CPS1_INC) -c -o $@.tmp $<
	$(TOP)h3_bare/cores/cps1_rename.sh $@.tmp && mv $@.tmp $@
$(BUILD)/c1m_m68kcpu.o: $(BUILD)/m68kops.h
$(BUILD)/c1m_m68kops.o: $(BUILD)/m68kops.c | $(BUILD)
	$(CC) $(CPS1_CFLAGS) $(CPS1_INC) -c -o $@.tmp $<
	$(TOP)h3_bare/cores/cps1_rename.sh $@.tmp && mv $@.tmp $@
# Z80 (C++)
# r1774: после чистого отката ядро Z80 собиралось ARM -O3 (125 КБ кода при
# L1I 32 КБ). Thumb-2 + -Os даёт ~57 КБ и меньше промахов I-кэша (r1753).
# A/B: `make Z80_OPT=-O2` (или -O3) — после смены флага нужен make clean.
Z80_OPT ?= -Os
$(BUILD)/c1z_%.o: CPS1_CXXFLAGS += -mthumb $(Z80_OPT)
$(BUILD)/c1z_%.o: $(CPS1)/src/cpu/z80/%.cpp | $(BUILD)
	$(CXX) $(CPS1_CXXFLAGS) $(CPS1_INC) -c -o $@.tmp $<
	$(TOP)h3_bare/cores/cps1_rename.sh $@.tmp && mv $@.tmp $@
# CPU-интерфейсы (m68000_intf/z80_intf)
$(BUILD)/c1i_%.o: $(CPS1)/src/cpu/%.cpp | $(BUILD)
	$(CXX) $(CPS1_CXXFLAGS) $(CPS1_INC) -c -o $@.tmp $<
	$(TOP)h3_bare/cores/cps1_rename.sh $@.tmp && mv $@.tmp $@
# glue-стабы
$(BUILD)/c1x_stubs.o: $(CPS1)/src/cps1_stubs.cpp | $(BUILD)
	$(CXX) $(CPS1_CXXFLAGS) $(CPS1_INC) -c -o $@.tmp $<
	$(TOP)h3_bare/cores/cps1_rename.sh $@.tmp && mv $@.tmp $@
$(BUILD)/c1x_netg.o: $(CPS1)/src/cps1_netg.cpp | $(BUILD)
	$(CXX) $(CPS1_CXXFLAGS) $(CPS1_INC) -c -o $@.tmp $<
	$(TOP)h3_bare/cores/cps1_rename.sh $@.tmp && mv $@.tmp $@
$(BUILD)/c1x_neostubs.o: $(CPS1)/src/neostubs.cpp | $(BUILD)
	$(CXX) $(CPS1_CXXFLAGS) $(CPS1_INC) -c -o $@.tmp $<
	$(TOP)h3_bare/cores/cps1_rename.sh $@.tmp && mv $@.tmp $@
# host-слой (C++: с burnint.h и joyprocess, как вендор; без переименований)

# NEOGEO / Cave / Toaplan (добор из FBNeo, r0.305): те же флаги CPS, свои
# каталоги и префиксы объектов (c1n_/c1v_/c1t_).
CPS1_NEO := $(notdir $(wildcard $(CPS1)/src/burn/drv/neogeo/*.cpp))
OBJ += $(addprefix $(BUILD)/c1n_,$(patsubst %.cpp,%.o,$(CPS1_NEO)))
# Cave (r0.377): ранняя эра на 68K (Donpachi/DoDonPachi/Esp.Ra.De/Guwange/Feveron).
# SH-4 (d_cv1k и CV-1000) и поздно-Cave НЕ включаем.
CPS1_CAV := cave cave_palette cave_sprite cave_tile \
            d_donpachi d_dodonpachi d_esprade d_guwange d_feversos \
            d_uopoko d_korokoro d_gaia d_sailormn d_pwrinst2 d_mazinger \
            d_hotdogst d_metmqstr
OBJ += $(addprefix $(BUILD)/c1v_,$(addsuffix .o,$(CPS1_CAV)))
# Toaplan (r0.330): подключены 68K/Z80-игры (truxton2, batrider, bgaregga,
# snowbro2, tekipaki, pipibibs, enmadaio, mahoudai, shippumd, kbash2, bbakraid,
# sstriker, клоны) и NEC V25/V30-игры (batsugun, twincobr, wardner…, см. c1nec_).
CPS1_TOA  := toaplan toaplan1 toa_gp9001 toa_palette toa_extratext \
             d_batrider d_battleg d_bbakraid d_enmadaio d_kbash2 \
             d_mahoudai d_pipibibs d_shippumd d_snowbro2 d_tekipaki d_truxton2 \
             d_batsugun d_dogyuun d_fixeight d_kbash d_vfive \
             d_toaplan1 d_twincobr d_wardner d_ghox d_slapfght
OBJ += $(addprefix $(BUILD)/c1t_,$(addsuffix .o,$(CPS1_TOA)))
# NEC CPU (r0.337): ядро + инструкции; API Vez*.
OBJ += $(BUILD)/c1nec_nec_intf.o $(BUILD)/c1nec_nec.o $(BUILD)/c1nec_v25.o
$(BUILD)/c1n_%.o: $(CPS1)/src/burn/drv/neogeo/%.cpp | $(BUILD)
	$(CXX) $(CPS1_CXXFLAGS) $(CPS1_INC) -c -o $@.tmp $<
	$(TOP)h3_bare/cores/cps1_rename.sh $@.tmp && mv $@.tmp $@
$(BUILD)/c1v_%.o: $(CPS1)/src/burn/drv/cave/%.cpp | $(BUILD)
	$(CXX) $(CPS1_CXXFLAGS) $(CPS1_INC) -c -o $@.tmp $<
	$(TOP)h3_bare/cores/cps1_rename.sh $@.tmp && mv $@.tmp $@
$(BUILD)/c1t_%.o: $(CPS1)/src/burn/drv/toaplan/%.cpp | $(BUILD)
	$(CXX) $(CPS1_CXXFLAGS) $(CPS1_INC) -c -o $@.tmp $<
	$(TOP)h3_bare/cores/cps1_rename.sh $@.tmp && mv $@.tmp $@
# Sega System 16 (r0.383, V2 семейств): 16A/16B драйвер + график/ран/FD1094.
CPS1_SEG  := d_sys16a d_sys16b d_sys18 sys16_gfx sys16_run sys16_fd1094 genesis_vid fd1094 fd1094_intf sega_315_5195 fd1089 sega_stubs
OBJ += $(addprefix $(BUILD)/c1sg_,$(addsuffix .o,$(CPS1_SEG)))
$(BUILD)/c1sg_%.o: $(CPS1)/src/burn/drv/sega/%.cpp | $(BUILD)
	$(CXX) $(CPS1_CXXFLAGS) $(CPS1_INC) -c -o $@.tmp $<
	$(TOP)h3_bare/cores/cps1_rename.sh $@.tmp && mv $@.tmp $@
ifeq ($(SEGA_RENDER_OPT),1)
# r1770: sys16_gfx собирается из оптимизированного слоя (эталон не правится).
$(BUILD)/c1sg_sys16_gfx.o: $(TOP)h3_bare/cores/cps1_opt/sys16_gfx_opt.cpp | $(BUILD)
	$(CXX) $(CPS1_CXXFLAGS) $(CPS1_INC) -c -o $@.tmp $<
	$(TOP)h3_bare/cores/cps1_rename.sh $@.tmp && mv $@.tmp $@
endif
# Namco (r1610): Galaxian/Pac-Man/Rally X/Gaplus/Mappy/Namco System 1/86/Super
# System 2 — 25 игр из roms/fbneo. CPU: Z80 (есть), M6809+M6800/HD63701
# (новые), S2650 (galaxian-сеты: s2650, правил 1x); звук namco_snd (WSG),
# SN76496, DAC, YM2151, flt_rc/digitalk (только galaxian).
CPS1_NAM  := d_galaxian gal_gfx gal_run gal_sound gal_stars cclimber_audio \
             d_pacman d_rallyx d_galaga d_gaplus d_mappy d_pacland \
             d_namcos1 d_namcos86 d_skykid d_namcos2
OBJ += $(addprefix $(BUILD)/c1na_,$(addsuffix .o,$(CPS1_NAM)))
$(BUILD)/c1na_%.o: $(CPS1)/src/burn/drv/namco/%.cpp | $(BUILD)
	$(CXX) $(CPS1_CXXFLAGS) $(CPS1_INC) -c -o $@.tmp $<
	$(TOP)h3_bare/cores/cps1_rename.sh $@.tmp && mv $@.tmp $@
ifeq ($(NAMCO_OPT),1)
# r1783: System 2 — оптимизированная копия драйвера (вендорный файл эталонен).
$(BUILD)/c1na_d_namcos2.o: $(TOP)h3_bare/cores/cps1_opt/d_namcos2_opt.cpp | $(BUILD)
	$(CXX) $(CPS1_CXXFLAGS) $(CPS1_INC) -c -o $@.tmp $<
	$(TOP)h3_bare/cores/cps1_rename.sh $@.tmp && mv $@.tmp $@
endif
# Namco звук/устройства (c1nm_): WSG namco_snd, SN76496, flt_rc, digitalk,
# namcoio (ввод), earom. M6809/M6800 (HD63701) — ядра из cpu/m6809|m6800
# (c1cpu_): op-файлы 6809ops.c включаются в m6809.cpp, отдельно не собираются.
CPS1_NAMS := namco_snd sn76496 flt_rc digitalk c140 timeplt_snd
OBJ += $(addprefix $(BUILD)/c1nm_,$(addsuffix .o,$(CPS1_NAMS)))
$(BUILD)/c1nm_%.o: $(CPS1)/src/burn/snd/%.cpp | $(BUILD)
	$(CXX) $(CPS1_CXXFLAGS) $(CPS1_INC) -c -o $@.tmp $<
	$(TOP)h3_bare/cores/cps1_rename.sh $@.tmp && mv $@.tmp $@
OBJ += $(BUILD)/c1nm_namcoio.o $(BUILD)/c1nm_earom.o $(BUILD)/c1nm_c169.o \
       $(BUILD)/c1nm_namco_c45.o $(BUILD)/c1nm_joyprocess.o
$(BUILD)/c1nm_joyprocess.o: $(CPS1)/src/burn/devices/joyprocess.cpp | $(BUILD)
	$(CXX) $(CPS1_CXXFLAGS) $(CPS1_INC) -c -o $@.tmp $<
	$(TOP)h3_bare/cores/cps1_rename.sh $@.tmp && mv $@.tmp $@
$(BUILD)/c1nm_namcoio.o: $(CPS1)/src/burn/devices/namcoio.cpp | $(BUILD)
	$(CXX) $(CPS1_CXXFLAGS) $(CPS1_INC) -c -o $@.tmp $<
	$(TOP)h3_bare/cores/cps1_rename.sh $@.tmp && mv $@.tmp $@
$(BUILD)/c1nm_earom.o: $(CPS1)/src/burn/devices/earom.cpp | $(BUILD)
	$(CXX) $(CPS1_CXXFLAGS) $(CPS1_INC) -c -o $@.tmp $<
	$(TOP)h3_bare/cores/cps1_rename.sh $@.tmp && mv $@.tmp $@
$(BUILD)/c1nm_c169.o: $(CPS1)/src/burn/devices/c169.cpp | $(BUILD)
	$(CXX) $(CPS1_CXXFLAGS) $(CPS1_INC) -c -o $@.tmp $<
	$(TOP)h3_bare/cores/cps1_rename.sh $@.tmp && mv $@.tmp $@
$(BUILD)/c1nm_namco_c45.o: $(CPS1)/src/burn/devices/namco_c45.cpp | $(BUILD)
	$(CXX) $(CPS1_CXXFLAGS) $(CPS1_INC) -c -o $@.tmp $<
	$(TOP)h3_bare/cores/cps1_rename.sh $@.tmp && mv $@.tmp $@
OBJ += $(BUILD)/c1cpu_m6809_intf.o $(BUILD)/c1cpu_m6809.o \
       $(BUILD)/c1cpu_hd6309_intf.o $(BUILD)/c1cpu_hd6309.o \
       $(BUILD)/c1cpu_m6800_intf.o $(BUILD)/c1cpu_m6800.o \
       $(BUILD)/c1cpu_s2650_intf.o $(BUILD)/c1cpu_s2650.o \
       $(BUILD)/c1cpu_t11_intf.o $(BUILD)/c1cpu_t11.o
$(BUILD)/c1cpu_m6809_intf.o: $(CPS1)/src/cpu/m6809_intf.cpp | $(BUILD)
	$(CXX) $(CPS1_CXXFLAGS) $(CPS1_INC) -I$(CPS1)/src/cpu/m6809 -c -o $@.tmp $<
	$(TOP)h3_bare/cores/cps1_rename.sh $@.tmp && mv $@.tmp $@
$(BUILD)/c1cpu_m6809.o: $(CPS1)/src/cpu/m6809/m6809.cpp | $(BUILD)
	$(CXX) $(CPS1_CXXFLAGS) $(CPS1_INC) -c -o $@.tmp $<
	$(TOP)h3_bare/cores/cps1_rename.sh $@.tmp && mv $@.tmp $@
# r1852: HD6309 (Contra) — 6309ops.c/6309tbl.c подключаются внутрь hd6309.cpp.
$(BUILD)/c1cpu_hd6309_intf.o: $(CPS1)/src/cpu/hd6309_intf.cpp | $(BUILD)
	$(CXX) $(CPS1_CXXFLAGS) $(CPS1_INC) -I$(CPS1)/src/cpu/hd6309 -c -o $@.tmp $<
	$(TOP)h3_bare/cores/cps1_rename.sh $@.tmp && mv $@.tmp $@
$(BUILD)/c1cpu_hd6309.o: $(CPS1)/src/cpu/hd6309/hd6309.cpp | $(BUILD)
	$(CXX) $(CPS1_CXXFLAGS) $(CPS1_INC) -c -o $@.tmp $<
	$(TOP)h3_bare/cores/cps1_rename.sh $@.tmp && mv $@.tmp $@
$(BUILD)/c1cpu_m6800_intf.o: $(CPS1)/src/cpu/m6800_intf.cpp | $(BUILD)
	$(CXX) $(CPS1_CXXFLAGS) $(CPS1_INC) -I$(CPS1)/src/cpu/m6800 -c -o $@.tmp $<
	$(TOP)h3_bare/cores/cps1_rename.sh $@.tmp && mv $@.tmp $@
$(BUILD)/c1cpu_m6800.o: $(CPS1)/src/cpu/m6800/m6800.cpp | $(BUILD)
	$(CXX) $(CPS1_CXXFLAGS) $(CPS1_INC) -c -o $@.tmp $<
	$(TOP)h3_bare/cores/cps1_rename.sh $@.tmp && mv $@.tmp $@
$(BUILD)/c1cpu_s2650_intf.o: $(CPS1)/src/cpu/s2650_intf.cpp | $(BUILD)
	$(CXX) $(CPS1_CXXFLAGS) $(CPS1_INC) -I$(CPS1)/src/cpu/s2650 -c -o $@.tmp $<
	$(TOP)h3_bare/cores/cps1_rename.sh $@.tmp && mv $@.tmp $@
# r1839: PDP-11 (T11) — CPU Atari System 2 (paperboy/720/ssprint/csprint/apb).
# t11ops.c и t11table.c подключаются внутрь t11.cpp (#include), отдельно не
# собираются; t11_intf — интерфейс FBNeo.
$(BUILD)/c1cpu_t11_intf.o: $(CPS1)/src/cpu/t11_intf.cpp | $(BUILD)
	$(CXX) $(CPS1_CXXFLAGS) $(CPS1_INC) -I$(CPS1)/src/cpu/t11 -c -o $@.tmp $<
	$(TOP)h3_bare/cores/cps1_rename.sh $@.tmp && mv $@.tmp $@
$(BUILD)/c1cpu_t11.o: $(CPS1)/src/cpu/t11/t11.cpp | $(BUILD)
	$(CXX) $(CPS1_CXXFLAGS) $(CPS1_INC) -I$(CPS1)/src/cpu/t11 -c -o $@.tmp $<
	$(TOP)h3_bare/cores/cps1_rename.sh $@.tmp && mv $@.tmp $@
$(BUILD)/c1cpu_s2650.o: $(CPS1)/src/cpu/s2650/s2650.cpp | $(BUILD)
	$(CXX) $(CPS1_CXXFLAGS) $(CPS1_INC) -c -o $@.tmp $<
	$(TOP)h3_bare/cores/cps1_rename.sh $@.tmp && mv $@.tmp $@
# NEC uPD7810: MCU «C-Chip» в Taito (Rainbow Islands и др.). Интерфейс
# upd7810Init/Run живёт прямо в upd7810.cpp; 7810ops/7810tbl включаются в него.
# r1866: NEC V60 (Sega System 32). am/op/v60d/v60mem включаются внутрь v60.cpp.
OBJ += $(BUILD)/c1cpu_v60.o
$(BUILD)/c1cpu_v60.o: $(CPS1)/src/cpu/v60/v60.cpp | $(BUILD)
	$(CXX) $(CPS1_CXXFLAGS) $(CPS1_INC) -I$(CPS1)/src/cpu/v60 -c -o $@.tmp $<
	$(TOP)h3_bare/cores/cps1_rename.sh $@.tmp && mv $@.tmp $@
OBJ += $(BUILD)/c1cpu_upd7810.o
$(BUILD)/c1cpu_upd7810.o: $(CPS1)/src/cpu/upd7810/upd7810.cpp | $(BUILD)
	$(CXX) $(CPS1_CXXFLAGS) $(CPS1_INC) -I$(CPS1)/src/cpu/upd7810 -c -o $@.tmp $<
	$(TOP)h3_bare/cores/cps1_rename.sh $@.tmp && mv $@.tmp $@
# Taito (r1623): d_taitomisc (Rastan, Rainbow Islands, Volfied) + d_bublbobl +
# d_arkanoid. IC-модули Taito (taito_ic/cchip/tc*) — общие для всех плат этой
# ветки; звук YM3526 (только bublbobl). CPU: M68K/Z80/M6805 — уже в дереве.
CPS1_TAI := d_taitomisc d_bublbobl d_arkanoid d_taitosj d_chaknpop d_lkage d_tnzs d_qix d_asuka d_taitof2 d_taitoz d_taitof3 taitof3_snd tnzs_prot taito taito_ic cchip pc080sn \
            pc090oj tc0100scn tc0110pcr tc0140syt tc0150rod tc0180vcu \
            tc0220ioc tc0280grd tc0360pri tc0480scp tc0510nio tc0640fio
# r1826: Taito F3 — профиль/оптимизация видео в opt-копии
# (h3_bare/cores/cps1_opt/taitof3_video_opt.cpp); вендор не правится.
# Откат: `make F3_OPT=0` (после смены флага — make clean).
F3_OPT ?= 1
# r1868: perf-логи аркадного хоста (FPS/run/draw/snd) — только для диагностики,
# в релизе 0. Включение: make ARC_PERF=1 (после смены — clean или touch host).
ARC_PERF ?= 0
ifeq ($(F3_OPT),1)
CPS1_TAI += taitof3_video
$(BUILD)/c1ta_taitof3_video.o: $(TOP)h3_bare/cores/cps1_opt/taitof3_video_opt.cpp | $(BUILD)
	$(CXX) $(CPS1_CXXFLAGS) $(CPS1_INC) -c -o $@.tmp $<
	$(TOP)h3_bare/cores/cps1_rename.sh $@.tmp && mv $@.tmp $@
else
CPS1_TAI += taitof3_video
endif
OBJ += $(addprefix $(BUILD)/c1ta_,$(addsuffix .o,$(CPS1_TAI)))
$(BUILD)/c1ta_%.o: $(CPS1)/src/burn/drv/taito/%.cpp | $(BUILD)
	$(CXX) $(CPS1_CXXFLAGS) $(CPS1_INC) -c -o $@.tmp $<
	$(TOP)h3_bare/cores/cps1_rename.sh $@.tmp && mv $@.tmp $@
CPS1_TAIS := burn_ym3526 es5506
OBJ += $(addprefix $(BUILD)/c1tas_,$(addsuffix .o,$(CPS1_TAIS)))
$(BUILD)/c1tas_%.o: $(CPS1)/src/burn/snd/%.cpp | $(BUILD)
	$(CXX) $(CPS1_CXXFLAGS) $(CPS1_INC) -c -o $@.tmp $<
	$(TOP)h3_bare/cores/cps1_rename.sh $@.tmp && mv $@.tmp $@
# Data East (r1626): DEC0 (robocop/baddudes/hbarrel) + Karnov. Видео у DEC0
# своё (общий deco16ic не нужен), из нового — только CPU 6502 и HuC6280;
# MSM6295/YM2203/YM3812/YM3526 и mcs51 (i8051) уже в сборке.
CPS1_DE := d_dec0 d_karnov d_tumblep d_boogwing d_funkyjet d_cninja d_rohga d_actfancr d_brkthru d_darkseal d_dassault d_cbuster decobac06 deco16ic deco146
OBJ += $(addprefix $(BUILD)/c1de_,$(addsuffix .o,$(CPS1_DE)))
$(BUILD)/c1de_%.o: $(CPS1)/src/burn/drv/dataeast/%.cpp | $(BUILD)
	$(CXX) $(CPS1_CXXFLAGS) $(CPS1_INC) -c -o $@.tmp $<
	$(TOP)h3_bare/cores/cps1_rename.sh $@.tmp && mv $@.tmp $@
# Konami 68000 (r1787): TMNT, X-Men, The Simpsons, Vendetta, G.I. Joe,
# Sunset Riders. Общие модули платы — drv/konami: konamiic (спрайты
# K053246/47), k052109 (тайлы), k053251 (приоритеты). Звук: k053260
# (TMNT/Simpsons/Vendetta), k054539 (X-Men/G.I.Joe); upd7759 уже в
# CPS1_SND, k007232 нужен MIA/Detatwin из того же d_tmnt.cpp.
# CPU: 68000 (Musashi), Z80, KONAMI_CPU (konami_intf + cpu/konami —
# 6809-совместимое ядро Simpsons/Vendetta), YM2151 — уже в дереве.
OBJ += $(addprefix $(BUILD)/c1ko_,$(addsuffix .o,$(CPS1_KON)))
$(BUILD)/c1ko_%.o: $(CPS1)/src/burn/drv/konami/%.cpp | $(BUILD)
	$(CXX) $(CPS1_CXXFLAGS) $(CPS1_INC) -c -o $@.tmp $<
	$(TOP)h3_bare/cores/cps1_rename.sh $@.tmp && mv $@.tmp $@
OBJ += $(addprefix $(BUILD)/c1kd_,$(addsuffix .o,$(CPS1_KOND)))
$(BUILD)/c1kd_%.o: $(CPS1)/src/burn/devices/%.cpp | $(BUILD)
	$(CXX) $(CPS1_CXXFLAGS) $(CPS1_INC) -c -o $@.tmp $<
	$(TOP)h3_bare/cores/cps1_rename.sh $@.tmp && mv $@.tmp $@
OBJ += $(addprefix $(BUILD)/c1ks_,$(addsuffix .o,$(CPS1_KONS)))
$(BUILD)/c1ks_%.o: $(CPS1)/src/burn/snd/%.cpp | $(BUILD)
	$(CXX) $(CPS1_CXXFLAGS) $(CPS1_INC) -c -o $@.tmp $<
	$(TOP)h3_bare/cores/cps1_rename.sh $@.tmp && mv $@.tmp $@
OBJ += $(BUILD)/c1cpuk_konami.o $(BUILD)/c1i_konami_intf.o
$(BUILD)/c1cpuk_konami.o: $(CPS1)/src/cpu/konami/konami.cpp | $(BUILD)
	$(CXX) $(CPS1_CXXFLAGS) $(CPS1_INC) -c -o $@.tmp $<
	$(TOP)h3_bare/cores/cps1_rename.sh $@.tmp && mv $@.tmp $@
# Sega System C2 / System 24 (r1788): d_segac2 (Columns, Puyo Puyo 1/2) и
# d_sys24 (Gain Ground, Hot Rod, Bonanza Bros). CPU 68000+Z80 — в дереве;
# звук YM2612/SN76496/upd7759 (C2) и YM2151+DAC (S24); FD1094-декриптор
# для S24 уже собран в CPS1_SEG.
OBJ += $(addprefix $(BUILD)/c1c2_,$(addsuffix .o,$(CPS1_SEGC2)))
$(BUILD)/c1c2_%.o: $(CPS1)/src/burn/drv/sega/%.cpp | $(BUILD)
	$(CXX) $(CPS1_CXXFLAGS) $(CPS1_INC) -c -o $@.tmp $<
	$(TOP)h3_bare/cores/cps1_rename.sh $@.tmp && mv $@.tmp $@
# Sega System 1 / Zaxxon (r1799): drv/sega/d_sys1.cpp и d_zaxxon.cpp.
$(BUILD)/c1s1_%.o: $(CPS1)/src/burn/drv/sega/%.cpp | $(BUILD)
	$(CXX) $(CPS1_CXXFLAGS) $(CPS1_INC) -c -o $@.tmp $<
	$(TOP)h3_bare/cores/cps1_rename.sh $@.tmp && mv $@.tmp $@
# Arcade-классика (r1800): drv/pre90s (d_dkong, d_invaders) и CPU i8x41.
$(BUILD)/c1pk_%.o: $(CPS1)/src/burn/drv/pre90s/%.cpp | $(BUILD)
	$(CXX) $(CPS1_CXXFLAGS) $(CPS1_INC) -c -o $@.tmp $<
	$(TOP)h3_bare/cores/cps1_rename.sh $@.tmp && mv $@.tmp $@
# Technos pst90s (r1853): d_ddragon3, d_wwfwfest (drv/pst90s).
$(BUILD)/c1p9_%.o: $(CPS1)/src/burn/drv/pst90s/%.cpp | $(BUILD)
	$(CXX) $(CPS1_CXXFLAGS) $(CPS1_INC) -c -o $@.tmp $<
	$(TOP)h3_bare/cores/cps1_rename.sh $@.tmp && mv $@.tmp $@
# Sega System E (r1859): d_segae (drv/sega) — отдельно от c1c2_ System C2/24.
$(BUILD)/c1sea_%.o: $(CPS1)/src/burn/drv/sega/%.cpp | $(BUILD)
	$(CXX) $(CPS1_CXXFLAGS) $(CPS1_INC) -c -o $@.tmp $<
	$(TOP)h3_bare/cores/cps1_rename.sh $@.tmp && mv $@.tmp $@
# Sega Super Scaler (r1861): d_hangon/d_outrun (drv/sega).
$(BUILD)/c1ssc_%.o: $(CPS1)/src/burn/drv/sega/%.cpp | $(BUILD)
	$(CXX) $(CPS1_CXXFLAGS) $(CPS1_INC) -c -o $@.tmp $<
	$(TOP)h3_bare/cores/cps1_rename.sh $@.tmp && mv $@.tmp $@
$(BUILD)/c1mu_%.o: $(CPS1)/src/cpu/i8x41/%.cpp | $(BUILD)
	$(CXX) $(CPS1_CXXFLAGS) $(CPS1_INC) -c -o $@.tmp $<
	$(TOP)h3_bare/cores/cps1_rename.sh $@.tmp && mv $@.tmp $@
ifeq ($(SEGAC2_OPT),1)
# r1791: System 24 — оптимизированная копия драйвера (вендорный файл эталонен).
$(BUILD)/c1c2_d_sys24.o: $(TOP)h3_bare/cores/cps1_opt/d_sys24_opt.cpp | $(BUILD)
	$(CXX) $(CPS1_CXXFLAGS) $(CPS1_INC) -c -o $@.tmp $<
	$(TOP)h3_bare/cores/cps1_rename.sh $@.tmp && mv $@.tmp $@
endif
ifeq ($(M92_OPT),1)
# r1794: Irem M92/M107 — opt-копии драйверов (квант 2048→256 вызовов Vez).
$(BUILD)/c1ir_d_m92.o: $(TOP)h3_bare/cores/cps1_opt/d_m92_opt.cpp | $(BUILD)
	$(CXX) $(CPS1_CXXFLAGS) $(CPS1_INC) -c -o $@.tmp $<
	$(TOP)h3_bare/cores/cps1_rename.sh $@.tmp && mv $@.tmp $@
$(BUILD)/c1ir_d_m107.o: $(TOP)h3_bare/cores/cps1_opt/d_m107_opt.cpp | $(BUILD)
	$(CXX) $(CPS1_CXXFLAGS) $(CPS1_INC) -c -o $@.tmp $<
	$(TOP)h3_bare/cores/cps1_rename.sh $@.tmp && mv $@.tmp $@
endif
# CPU Data East: 6502 и HuC6280. t*.c/ops*.h включаются внутрь m6502.cpp,
# tblh6280.c — внутрь h6280.cpp: отдельными единицами НЕ собирать.
# Интерфейсы — src/cpu/*_intf.cpp (правило c1i_ выше).
OBJ += $(BUILD)/c1cpu_m6502.o $(BUILD)/c1cpu_h6280.o \
       $(BUILD)/c1i_m6502_intf.o $(BUILD)/c1i_h6280_intf.o
$(BUILD)/c1cpu_m6502.o: $(CPS1)/src/cpu/m6502/m6502.cpp | $(BUILD)
	$(CXX) $(CPS1_CXXFLAGS) $(CPS1_INC) -c -o $@.tmp $<
	$(TOP)h3_bare/cores/cps1_rename.sh $@.tmp && mv $@.tmp $@
$(BUILD)/c1cpu_h6280.o: $(CPS1)/src/cpu/h6280/h6280.cpp | $(BUILD)
	$(CXX) $(CPS1_CXXFLAGS) $(CPS1_INC) -c -o $@.tmp $<
	$(TOP)h3_bare/cores/cps1_rename.sh $@.tmp && mv $@.tmp $@
# Psikyo (r1627): PS3 (68EC020 + Z80 + YM2610/AY8910) — s1945, tengai.
# psikyo_tile_func.h в апстриме НЕ лежит: meson генерит его скриптом
# src/dep/scripts/psikyo_tile_func.pl. Файл сгенерирован один раз и лежит
# рядом с psikyo_tile.cpp (перегенерация: perl psikyo_tile_func.pl -o …).
CPS1_PS := d_psikyo psikyo_sprite psikyo_tile psikyo_palette
OBJ += $(addprefix $(BUILD)/c1ps_,$(addsuffix .o,$(CPS1_PS)))
$(BUILD)/c1ps_%.o: $(CPS1)/src/burn/drv/psikyo/%.cpp | $(BUILD)
	$(CXX) $(CPS1_CXXFLAGS) $(CPS1_INC) -c -o $@.tmp $<
	$(TOP)h3_bare/cores/cps1_rename.sh $@.tmp && mv $@.tmp $@
# Звук: YM2610 (OPNB через fm.c) и YMF278B (ymf278b.c — отдельная C-единица).
CPS1_PSS := burn_ym2610 burn_ymf278b
OBJ += $(addprefix $(BUILD)/c1pss_,$(addsuffix .o,$(CPS1_PSS)))
OBJ += $(BUILD)/c1pss_ymf278b_c.o
$(BUILD)/c1pss_%.o: $(CPS1)/src/burn/snd/%.cpp | $(BUILD)
	$(CXX) $(CPS1_CXXFLAGS) $(CPS1_INC) -c -o $@.tmp $<
	$(TOP)h3_bare/cores/cps1_rename.sh $@.tmp && mv $@.tmp $@
$(BUILD)/c1pss_ymf278b_c.o: $(CPS1)/src/burn/snd/ymf278b.c | $(BUILD)
	$(CC) $(CPS1_CFLAGS) $(CPS1_INC) -c -o $@.tmp $<
	$(TOP)h3_bare/cores/cps1_rename.sh $@.tmp && mv $@.tmp $@
# Звук toaplan: YM3812 (OPL2, pipibibs/tekipaki), YMZ280B (PCM, bbakraid).
# Файлы в snd/; c1se_ — отдельный префикс от игровых c1t_.
CPS1_SND3 := burn_ym3812 ymz280b
OBJ += $(addprefix $(BUILD)/c1se_,$(addsuffix .o,$(CPS1_SND3)))
$(BUILD)/c1se_%.o: $(CPS1)/src/burn/snd/%.cpp | $(BUILD)
	$(CXX) $(CPS1_CXXFLAGS) $(CPS1_INC) -c -o $@.tmp $<
	$(TOP)h3_bare/cores/cps1_rename.sh $@.tmp && mv $@.tmp $@
# NEC V20/V25/V30/V33 — Toaplan б/з nec (r0.337): batsugun, dogyuun, fixeight,
# kbash, vfive. API nek-intf.: Vez*. Ядро — nec.cpp/v25.cpp (C++) + несинструкции
# necinstr/v25instr/v25sfr (.c); o`.c`-файлы #include внутрь nec.cpp/v25.cpp —
# отдельными единицами компиляции НЕ собирать (см. docs, аудит r0.337).
$(BUILD)/c1nec_nec_intf.o: $(CPS1)/src/cpu/nec_intf.cpp | $(BUILD)
	$(CXX) $(CPS1_CXXFLAGS) $(CPS1_INC) -c -o $@.tmp $<
	$(TOP)h3_bare/cores/cps1_rename.sh $@.tmp && mv $@.tmp $@
# r1794: NEC V33/V30 — A/B Thumb-2 (как Z80/M68K); смена флага — make clean.
NEC_OPT ?= -O3 -mthumb
$(BUILD)/c1nec_nec.o: $(CPS1)/src/cpu/nec/nec.cpp | $(BUILD)
	$(CXX) $(CPS1_CXXFLAGS) $(NEC_OPT) $(CPS1_INC) -c -o $@.tmp $<
	$(TOP)h3_bare/cores/cps1_rename.sh $@.tmp && mv $@.tmp $@
$(BUILD)/c1nec_v25.o: $(CPS1)/src/cpu/nec/v25.cpp | $(BUILD)
	$(CXX) $(CPS1_CXXFLAGS) -O3 $(CPS1_INC) -c -o $@.tmp $<
	$(TOP)h3_bare/cores/cps1_rename.sh $@.tmp && mv $@.tmp $@
# Прочие CPU Toaplan (r0.338): TMS32010 (twincobr/wardner/toaplan1-сеты),
# Z180 (ghox), M6805 (slapfght). z180 — те же op-файлы #include в z180.cpp,
# m6805 — 6805ops.c #include в m6805.cpp; тайто-протектор — корезис taito_m68705.
OBJ += $(BUILD)/c1cpu_tms32010.o $(BUILD)/c1cpu_z180_intf.o $(BUILD)/c1cpu_z180.o \
       $(BUILD)/c1cpu_m6805_intf.o $(BUILD)/c1cpu_m6805.o $(BUILD)/c1cpu_mcs51.o \
       $(BUILD)/c1cpu_i8039.o
$(BUILD)/c1cpu_tms32010.o: $(CPS1)/src/cpu/tms32010/tms32010.cpp | $(BUILD)
	$(CXX) $(CPS1_CXXFLAGS) $(CPS1_INC) -c -o $@.tmp $<
	$(TOP)h3_bare/cores/cps1_rename.sh $@.tmp && mv $@.tmp $@
$(BUILD)/c1cpu_z180_intf.o: $(CPS1)/src/cpu/z180_intf.cpp | $(BUILD)
	$(CXX) $(CPS1_CXXFLAGS) $(CPS1_INC) -c -o $@.tmp $<
	$(TOP)h3_bare/cores/cps1_rename.sh $@.tmp && mv $@.tmp $@
$(BUILD)/c1cpu_z180.o: $(CPS1)/src/cpu/z180/z180.cpp | $(BUILD)
	$(CXX) $(CPS1_CXXFLAGS) $(CPS1_INC) -c -o $@.tmp $<
	$(TOP)h3_bare/cores/cps1_rename.sh $@.tmp && mv $@.tmp $@
$(BUILD)/c1cpu_m6805_intf.o: $(CPS1)/src/cpu/m6805_intf.cpp | $(BUILD)
	$(CXX) $(CPS1_CXXFLAGS) $(CPS1_INC) -c -o $@.tmp $<
	$(TOP)h3_bare/cores/cps1_rename.sh $@.tmp && mv $@.tmp $@
$(BUILD)/c1cpu_m6805.o: $(CPS1)/src/cpu/m6805/m6805.cpp | $(BUILD)
	$(CXX) $(CPS1_CXXFLAGS) $(CPS1_INC) -c -o $@.tmp $<
	$(TOP)h3_bare/cores/cps1_rename.sh $@.tmp && mv $@.tmp $@
$(BUILD)/c1cpu_mcs51.o: $(CPS1)/src/cpu/i8051/mcs51.cpp | $(BUILD)
	$(CXX) $(CPS1_CXXFLAGS) $(CPS1_INC) -c -o $@.tmp $<
	$(TOP)h3_bare/cores/cps1_rename.sh $@.tmp && mv $@.tmp $@
$(BUILD)/c1cpu_i8039.o: $(CPS1)/src/cpu/i8039/i8039.cpp | $(BUILD)
	$(CXX) $(CPS1_CXXFLAGS) $(CPS1_INC) -c -o $@.tmp $<
	$(TOP)h3_bare/cores/cps1_rename.sh $@.tmp && mv $@.tmp $@
# Midway T-unit (r1660): TMS34010 — 34010tbl/fld/ops/gfx .c #include внутрь
# tms34010.cpp, 2100ops.c — внутрь adsp2100.cpp: отдельными единицами НЕ
# собирать (двойные определения). DCS (MK2) — отдельный CPU ADSP2100.
$(BUILD)/c1mw_%.o: $(CPS1)/src/burn/drv/midway/%.cpp | $(BUILD)
	$(CXX) $(CPS1_CXXFLAGS) -O3 $(CPS1_INC) -c -o $@.tmp $<
	$(TOP)h3_bare/cores/cps1_rename.sh $@.tmp && mv $@.tmp $@
# Atari System 1 (r1834): драйвер в drv/atari, объект c1at_.
$(BUILD)/c1at_%.o: $(CPS1)/src/burn/drv/atari/%.cpp | $(BUILD)
	$(CXX) $(CPS1_CXXFLAGS) $(CPS1_INC) -c -o $@.tmp $<
	$(TOP)h3_bare/cores/cps1_rename.sh $@.tmp && mv $@.tmp $@
# Irem M72 (r1670): драйвер и таблицы расшифровки защитного MCU.
$(BUILD)/c1ir_%.o: $(CPS1)/src/burn/drv/irem/%.cpp | $(BUILD)
	$(CXX) $(CPS1_CXXFLAGS) $(CPS1_INC) -c -o $@.tmp $<
	$(TOP)h3_bare/cores/cps1_rename.sh $@.tmp && mv $@.tmp $@
# r1666: ядро TMS34010 (src/cpu/tms34010) — объекты c1t34n_*
$(BUILD)/c1t34n_%.o: $(CPS1)/src/cpu/tms34010/%.cpp | $(BUILD)
	$(CXX) $(CPS1_CXXFLAGS) -O3 $(CPS1_INC) -c -o $@.tmp $<
	$(TOP)h3_bare/cores/cps1_rename.sh $@.tmp && mv $@.tmp $@
$(BUILD)/c1ads_%.o: $(CPS1)/src/cpu/adsp2100/%.cpp | $(BUILD)
	$(CXX) $(CPS1_CXXFLAGS) -O3 $(CPS1_INC) -c -o $@.tmp $<
	$(TOP)h3_bare/cores/cps1_rename.sh $@.tmp && mv $@.tmp $@
$(BUILD)/cps1_host.o: $(TOP)h3_bare/cores/cps1_host.cpp | $(BUILD)
	$(CXX) $(CPS1_CXXFLAGS) $(CPS1_INC) -DARC_PERF_LOG=$(ARC_PERF) -c -o $@ $<
.PHONY: cps1-obj
cps1-obj: $(CPS1_OBJ)

# ---- PicoDrive (Sega 32X) ----
# Вендор ядра — h3_bare/cores/picodrive (pico/ + cpu/{musashi,cz80,sh2}).
# Голое ядро БЕЗ libretro-обвязки: CPU 68000 -> Musashi (EMU_M68K),
# Z80 -> cz80 (_USE_CZ80), SH2 (32X) -> интерпретатор cpu/sh2 + mame/sh2pico.
# Карман CD/карты (pico/cd) и картриджи carthw НЕ входят в линк — для 32X-рома
# они не нужны, а имена Pico* всё равно присутствуют в других ядрах.
# rename-скрипт picodrive_rename.sh (objcopy --redefine-sym -> pd_*) снимает
# коллизии с gpgx (Musashi m68k*, звук YM2612/SN76496), cps1 (m68k),
# msx/ngp (opll/OPLL*) и прочими под --allow-multiple-definition.
PICO := $(TOP)h3_bare/cores/picodrive
PICO_INC := -I$(PICO) -I$(PICO)/pico -I$(PICO)/cpu/musashi -I$(PICO)/cpu/cz80 \
	-I$(PICO)/zlib -I$(PICO)/platform/common
PICO_CFLAGS := -mcpu=cortex-a7 -mfpu=neon -mfloat-abi=softfp -marm -ffreestanding $(DEPFLAGS) \
	-Wall -Wextra -O2 \
	-DORANGE_PI_ONE -DALLWINNER_BARE_METAL -DNDEBUG \
	-DEMU_M68K -D_USE_CZ80 -DLSB_FIRST -DBYTE_ORDER=LITTLE_ENDIAN \
	-DFRONTEND_SUPPORTS_RGB565 -DUSE_16BPP_RENDERING \
	-Wno-incompatible-pointer-types -Wno-implicit-function-declaration
# r1822: вендор PicoDrive — стилевые сравнения и неиспользуемые параметры.
PICO_CFLAGS += -Wno-sign-compare -Wno-unused-parameter -Wno-unused-variable

# SH2 DRC (динкомпилятор): включён по умолчанию, как в эталонном PicoDrive
# (defaultConfig.s_PicoOpt |= POPT_EN_DRC). Без DRC 32X на A7 исполняется
# интерпретатором и не держит 60 fps. Выключить: make clean && make PICO_DRC=0
PICO_DRC ?= 1
ifeq ($(PICO_DRC),1)
PICO_CFLAGS += -DDRC_SH2
PICO_DRC_OBJ := $(BUILD)/pico_sh2_compiler.o $(BUILD)/pico_drc_cmn.o
else
PICO_DRC_OBJ :=
endif

PICO_CORE := pico cart memory state sek z80if videoport draw draw2 mode4 misc eeprom patch debug media sms carthw_cfg
PICO_32X  := 32x memory draw sh2soc pwm
PICO_CD   := mcd memory sek cdc cdd cd_image cd_parse gfx gfx_dma misc pcm megasd
PICO_PICO := pico memory xpcm
PICO_CARTHW := carthw eeprom_spi
PICO_SOUND := sound resampler sn76496 ym2612 ym2413 vgm mix
PICO_OBJ := $(addprefix $(BUILD)/pico_core_,$(addsuffix .o,$(PICO_CORE))) \
	$(addprefix $(BUILD)/pico_32x_,$(addsuffix .o,$(PICO_32X))) \
	$(addprefix $(BUILD)/pico_cd_,$(addsuffix .o,$(PICO_CD))) \
	$(addprefix $(BUILD)/pico_pico_,$(addsuffix .o,$(PICO_PICO))) \
	$(addprefix $(BUILD)/pico_carthw_,$(addsuffix .o,$(PICO_CARTHW))) \
	$(addprefix $(BUILD)/pico_sound_,$(addsuffix .o,$(PICO_SOUND))) \
	$(BUILD)/pico_carthw_svp.o $(BUILD)/pico_carthw_svp_memory.o $(BUILD)/pico_carthw_svp_ssp16.o \
	$(BUILD)/pico_unzip.o \
	$(BUILD)/pico_m68kcpu.o $(BUILD)/pico_m68kops.o \
	$(BUILD)/pico_cz80.o \
	$(BUILD)/pico_sh2_sh2.o $(BUILD)/pico_sh2_sh2dasm.o $(BUILD)/pico_sh2_sh2pico.o \
	$(PICO_DRC_OBJ) \
	$(BUILD)/pico_host.o
OBJ += $(PICO_OBJ)

# r1378: диалог Apple II+ — ПОСЛЕДНИМ объектом. Вставка в main.c сдвигала
# literal pools/адреса .text и на стенде совпала с отказом USB-энумерации
# (r1376/r1377). Новый объект в конце не сдвигает существующие адреса.
OBJ += $(BUILD)/apple2_dialog.o
# r1427: меню PC/XT-286 — тоже в конец: вставка в main.c сдвигала .text и
# ломала USB-клавиатуру (как r1378 для Apple II).
OBJ += $(BUILD)/pxt_dialog.o
# r1388: слой Apple II на ядре POM2. Объект добавляется В КОНЕЦ списка:
# вставка в середину сдвигает .text и ломает USB-клавиатуру на стенде.
OBJ += $(BUILD)/pom2_host.o

# Паттерн-правила по каталогам + rename-скрипт (как cps1)
$(BUILD)/pico_core_%.o: $(PICO)/pico/%.c | $(BUILD)
	$(CC) $(PICO_CFLAGS) $(PICO_INC) -c -o $@.tmp $<
	$(TOP)h3_bare/cores/picodrive_rename.sh $@.tmp && mv $@.tmp $@
$(BUILD)/pico_32x_%.o: $(PICO)/pico/32x/%.c | $(BUILD)
	$(CC) $(PICO_CFLAGS) $(PICO_INC) -c -o $@.tmp $<
	$(TOP)h3_bare/cores/picodrive_rename.sh $@.tmp && mv $@.tmp $@
$(BUILD)/pico_cd_%.o: $(PICO)/pico/cd/%.c | $(BUILD)
	$(CC) $(PICO_CFLAGS) $(PICO_INC) -c -o $@.tmp $<
	$(TOP)h3_bare/cores/picodrive_rename.sh $@.tmp && mv $@.tmp $@
$(BUILD)/pico_pico_%.o: $(PICO)/pico/pico/%.c | $(BUILD)
	$(CC) $(PICO_CFLAGS) $(PICO_INC) -c -o $@.tmp $<
	$(TOP)h3_bare/cores/picodrive_rename.sh $@.tmp && mv $@.tmp $@
$(BUILD)/pico_carthw_%.o: $(PICO)/pico/carthw/%.c | $(BUILD)
	$(CC) $(PICO_CFLAGS) $(PICO_INC) -c -o $@.tmp $<
	$(TOP)h3_bare/cores/picodrive_rename.sh $@.tmp && mv $@.tmp $@
$(BUILD)/pico_carthw_svp.o: $(PICO)/pico/carthw/svp/svp.c | $(BUILD)
	$(CC) $(PICO_CFLAGS) $(PICO_INC) -c -o $@.tmp $<
	$(TOP)h3_bare/cores/picodrive_rename.sh $@.tmp && mv $@.tmp $@
$(BUILD)/pico_carthw_svp_memory.o: $(PICO)/pico/carthw/svp/memory.c | $(BUILD)
	$(CC) $(PICO_CFLAGS) $(PICO_INC) -c -o $@.tmp $<
	$(TOP)h3_bare/cores/picodrive_rename.sh $@.tmp && mv $@.tmp $@
$(BUILD)/pico_carthw_svp_ssp16.o: $(PICO)/pico/carthw/svp/ssp16.c | $(BUILD)
	$(CC) $(PICO_CFLAGS) $(PICO_INC) -c -o $@.tmp $<
	$(TOP)h3_bare/cores/picodrive_rename.sh $@.tmp && mv $@.tmp $@
$(BUILD)/pico_sound_%.o: $(PICO)/pico/sound/%.c | $(BUILD)
	$(CC) $(PICO_CFLAGS) $(PICO_INC) -c -o $@.tmp $<
	$(TOP)h3_bare/cores/picodrive_rename.sh $@.tmp && mv $@.tmp $@
$(BUILD)/pico_unzip.o: $(PICO)/unzip/unzip.c | $(BUILD)
	$(CC) $(PICO_CFLAGS) $(PICO_INC) -c -o $@.tmp $<
	$(TOP)h3_bare/cores/picodrive_rename.sh $@.tmp && mv $@.tmp $@
$(BUILD)/pico_m68kcpu.o: $(PICO)/cpu/musashi/m68kcpu.c | $(BUILD)
	$(CC) $(PICO_CFLAGS) $(PICO_INC) -c -o $@.tmp $<
	$(TOP)h3_bare/cores/picodrive_rename.sh $@.tmp && mv $@.tmp $@
$(BUILD)/pico_m68kops.o: $(PICO)/cpu/musashi/m68kops.c | $(BUILD)
	$(CC) $(PICO_CFLAGS) $(PICO_INC) -c -o $@.tmp $<
	$(TOP)h3_bare/cores/picodrive_rename.sh $@.tmp && mv $@.tmp $@
$(BUILD)/pico_cz80.o: $(PICO)/cpu/cz80/cz80.c | $(BUILD)
	$(CC) $(PICO_CFLAGS) $(PICO_INC) -c -o $@.tmp $<
	$(TOP)h3_bare/cores/picodrive_rename.sh $@.tmp && mv $@.tmp $@
$(BUILD)/pico_sh2_sh2.o: $(PICO)/cpu/sh2/sh2.c | $(BUILD)
	$(CC) $(PICO_CFLAGS) $(PICO_INC) -c -o $@.tmp $<
	$(TOP)h3_bare/cores/picodrive_rename.sh $@.tmp && mv $@.tmp $@
$(BUILD)/pico_sh2_sh2dasm.o: $(PICO)/cpu/sh2/mame/sh2dasm.c | $(BUILD)
	$(CC) $(PICO_CFLAGS) $(PICO_INC) -c -o $@.tmp $<
	$(TOP)h3_bare/cores/picodrive_rename.sh $@.tmp && mv $@.tmp $@
$(BUILD)/pico_sh2_sh2pico.o: $(PICO)/cpu/sh2/mame/sh2pico.c | $(BUILD)
	$(CC) $(PICO_CFLAGS) $(PICO_INC) -c -o $@.tmp $<
	$(TOP)h3_bare/cores/picodrive_rename.sh $@.tmp && mv $@.tmp $@
$(BUILD)/pico_host.o: $(PICO)/32x_host.c | $(BUILD)
	$(CC) $(PICO_CFLAGS) $(PICO_INC) -I$(TOP)h3_bare/src -I$(TOP)h3_bare/platform/fb -c -o $@.tmp $<
	$(TOP)h3_bare/cores/picodrive_rename.sh $@.tmp && mv $@.tmp $@

# SH2 DRC (только при PICO_DRC=1): компилятор SH2 + общий DRC-слой.
# emit_arm.c отдельно НЕ компилируется — его #include-ит cpu/sh2/compiler.c:481.
# r1172: он же — обязательная зависимость объекта. Без неё правки эмиттера
# (is_offset_24, дальний переход) не пересобирались: make видел только
# compiler.c и оставлял старый pico_sh2_compiler.o с прежним кодом.
$(BUILD)/pico_sh2_compiler.o: $(PICO)/cpu/sh2/compiler.c \
                               $(PICO)/cpu/drc/emit_arm.c \
                               $(PICO)/cpu/drc/cmn.h | $(BUILD)
	$(CC) $(PICO_CFLAGS) $(PICO_INC) -c -o $@.tmp $<
	$(TOP)h3_bare/cores/picodrive_rename.sh $@.tmp && mv $@.tmp $@

$(BUILD)/pico_drc_cmn.o: $(PICO)/cpu/drc/cmn.c | $(BUILD)
	$(CC) $(PICO_CFLAGS) $(PICO_INC) -c -o $@.tmp $<
	$(TOP)h3_bare/cores/picodrive_rename.sh $@.tmp && mv $@.tmp $@
.PHONY: pico-obj
pico-obj: $(PICO_OBJ)

# ---- Правила компиляции ----
$(BUILD):
	mkdir -p $(BUILD)

$(BUILD)/startup.o: $(TOP)h3_bare/platform/startup.S | $(BUILD)
	$(AS) $(CFLAGS) -x assembler-with-cpp -c -o $@ $<

# r795: прошивка WiFi-чипа RTL8189 (вшивается через .incbin в fw_blob.S)
$(BUILD)/fw_blob.o: $(TOP)h3_bare/platform/fw_blob.S | $(BUILD)
	$(AS) $(CFLAGS) -x assembler-with-cpp -c -o $@ $<

$(BUILD)/%.o: $(TOP)h3_bare/src/%.c | $(BUILD)
	$(CC) $(CFLAGS) -Wno-array-bounds $(INCLUDES) -c -o $@ $<

$(BUILD)/%.o: $(TOP)h3_bare/src/%.cpp | $(BUILD)
	$(CXX) $(CXXFLAGS) $(INCLUDES) -c -o $@ $<

$(BUILD)/%.o: $(TOP)h3_bare/platform/%.c | $(BUILD)
	$(CC) $(CFLAGS) -Wno-array-bounds $(INCLUDES) -c -o $@ $<

$(BUILD)/%.o: $(TOP)h3_bare/platform/fb/%.c | $(BUILD)
	$(CC) $(CFLAGS) $(INCLUDES) -c -o $@ $<

# ---- POM2 (Apple II): порт ядра, ОТДЕЛЬНАЯ цель ----
# Срез POM2 (GPL-3.0, см. h3_bare/ports/pom2/COPYING) собирается в
# build/libpom2port.a. В $(OBJ) намеренно НЕ входит: подключение к слою
# Apple II — отдельный шаг, чтобы сборка прошивки оставалась зелёной, а
# адреса USB-символов на стенде не сдвигались. Объекты лежат в
# build/pom2/, поэтому в общий build/deps.mk (там только build/*.d) не
# попадают.
# Шим h3_bare/ports/pom2/shim/mutex обязателен: в libstdc++ для
# arm-none-eabi std::mutex отсутствует (собран без gthreads).
# ВНИМАНИЕ: -ffreestanding здесь НЕЛЬЗЯ. Он выставляет __STDC_HOSTED__=0,
# libstdc++ уходит в freestanding-режим (_GLIBCXX_HOSTED=0) и перестаёт
# объявлять __throw_length_error/__throw_bad_alloc — падает на первом же
# std::vector::resize / string::append. Остальные C++-ядра проекта
# собираются с -ffreestanding только потому, что не используют STL.
# RTTI включён (по умолчанию): MemoryCpuView.cpp приводит cross-cast
# dynamic_cast<const LcInhibitor*>(slots.peripheral(slot)), а LcInhibitor —
# самостоятельный базовый тип (Memory.h), сравнение указателей неверно.
AR := $(PREFIX)ar
POM2_PORT_DIR  := $(TOP)h3_bare/ports/pom2
POM2_PORT_SRCS := $(wildcard $(POM2_PORT_DIR)/src/*.cpp)
POM2_PORT_SRCS += $(POM2_PORT_DIR)/pom2_h3.cpp
# Объекты: src/*.cpp → build/pom2/<имя>.o, файлы слоя из корня →
# build/pom2/<имя>.o. Две подстановки, потому что patsubst по шаблону
# src/%.cpp файл из корня не ловит и молча оставил бы .cpp в архиве.
POM2_PORT_OBJS := $(patsubst $(POM2_PORT_DIR)/src/%.cpp,$(BUILD)/pom2/%.o,\
	$(filter $(POM2_PORT_DIR)/src/%.cpp,$(POM2_PORT_SRCS)))
POM2_PORT_OBJS += $(patsubst $(POM2_PORT_DIR)/%.cpp,$(BUILD)/pom2/%.o,\
	$(filter-out $(POM2_PORT_DIR)/src/%.cpp,$(POM2_PORT_SRCS)))
POM2_PORT_CXXFLAGS := -mcpu=cortex-a7 -mfpu=neon -mfloat-abi=softfp -marm $(DEPFLAGS) \
	-O2 -std=gnu++17 -fno-exceptions -fno-threadsafe-statics \
	-ffunction-sections -fdata-sections -DNDEBUG \
	-I$(POM2_PORT_DIR)/shim -I$(POM2_PORT_DIR)/src

# r1402: ПЗУ Apple //e (16 КБ) — вшивается отдельным .S в конце $(OBJ),
# чтобы новые байты .text не сдвигали раскладку USB на стенде.
POM2_ROM_APPLE2E := $(TOP)h3_bare/cores/agat/rom/apple2e.rom
OBJ += $(BUILD)/pom2_roms.o
# r1410: единый каркас лога сессий. Автономный объект линкуется ПОСЛЕДНИМ —
# правки emulog.c не сдвигают адреса .text остальных ядер (USB-чувствительность).
OBJ += $(BUILD)/emulog.o
$(BUILD)/emulog.o: $(TOP)h3_bare/cores/emulog.c $(TOP)h3_bare/cores/emulog.h | $(BUILD)
	$(CC) $(CFLAGS) $(INCLUDES) -c -o $@ $<

$(BUILD)/pom2_roms.o: $(POM2_PORT_DIR)/pom2_roms.S $(POM2_ROM_APPLE2E) | $(BUILD)
	$(CC) -mcpu=cortex-a7 -marm -I$(TOP) -c -o $@ $<

$(BUILD)/pom2/%.o: $(POM2_PORT_DIR)/src/%.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(POM2_PORT_CXXFLAGS) -c -o $@ $<

# Файлы слоя (pom2_h3.cpp) лежат в корне каталога порта, а не в src/.
$(BUILD)/pom2/%.o: $(POM2_PORT_DIR)/%.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(POM2_PORT_CXXFLAGS) -c -o $@ $<

$(BUILD)/libpom2port.a: $(POM2_PORT_OBJS)
	@mkdir -p $(dir $@)
	$(AR) rcs $@ $^

.PHONY: pom2-port
pom2-port: $(BUILD)/libpom2port.a

# Слой Apple II (C): единственный потребитель порта, видит только C-API.
$(BUILD)/pom2_host.o: $(TOP)h3_bare/cores/pom2_host.c $(POM2_PORT_DIR)/pom2_h3.h | $(BUILD)
	$(CC) $(CFLAGS) -Wno-array-bounds $(INCLUDES) -I$(POM2_PORT_DIR) -c -o $@ $<

# ---- cores/*.c, cores/*.cpp (общие правила по каталогам) ----
$(BUILD)/menu.o: $(TOP)h3_bare/cores/menu.c | $(BUILD)
	$(CC) $(CFLAGS) -Wno-array-bounds $(INCLUDES) -c -o $@ $<
$(BUILD)/rom_browser.o: $(TOP)h3_bare/cores/rom_browser.c | $(BUILD)
	$(CC) $(CFLAGS) -Wno-array-bounds $(INCLUDES) -c -o $@ $<
$(BUILD)/disk_swap.o: $(TOP)h3_bare/cores/disk_swap.c | $(BUILD)
	$(CC) $(CFLAGS) $(INCLUDES) -c -o $@ $<
$(BUILD)/cheatdb.o: $(TOP)h3_bare/cores/cheatdb.c | $(BUILD)
	$(CC) $(CFLAGS) $(INCLUDES) -c -o $@ $<
$(BUILD)/sega_pad.o: $(TOP)h3_bare/cores/sega_pad.c | $(BUILD)
	$(CC) $(CFLAGS) $(INCLUDES) -c -o $@ $<
$(BUILD)/btn_pad.o: $(TOP)h3_bare/cores/btn_pad.c | $(BUILD)
	$(CC) $(CFLAGS) $(INCLUDES) -c -o $@ $<
$(BUILD)/settings.o: $(TOP)h3_bare/cores/settings.c | $(BUILD)
	$(CC) $(CFLAGS) -Wno-array-bounds $(INCLUDES) -c -o $@ $<
$(BUILD)/sd.o: $(TOP)h3_bare/cores/sd.c | $(BUILD)
	$(CC) $(CFLAGS) $(INCLUDES) -c -o $@ $<
$(BUILD)/fat.o: $(TOP)h3_bare/cores/fat.c | $(BUILD)
	$(CC) $(CFLAGS) $(INCLUDES) -c -o $@ $<
$(BUILD)/usb_ohci.o: $(TOP)h3_bare/cores/usb_ohci.c | $(BUILD)
	$(CC) $(CFLAGS) $(INCLUDES) -c -o $@ $<
$(BUILD)/usb_kbd.o: $(TOP)h3_bare/cores/usb_kbd.c | $(BUILD)
	$(CC) $(CFLAGS) $(INCLUDES) -c -o $@ $<
$(BUILD)/usb_msd.o: $(TOP)h3_bare/cores/usb_msd.c | $(BUILD)
	$(CC) $(CFLAGS) $(INCLUDES) -c -o $@ $<
$(BUILD)/usb_hc.o: $(TOP)h3_bare/cores/usb_hc.c | $(BUILD)
	$(CC) $(CFLAGS) $(INCLUDES) -c -o $@ $<
$(BUILD)/wifi_net.o: $(TOP)h3_bare/cores/wifi_net.c | $(BUILD)
	$(CC) $(CFLAGS) $(INCLUDES) -c -o $@ $<
$(BUILD)/wifi_layer.o: $(TOP)h3_bare/cores/wifi_layer.c | $(BUILD)
	$(CC) $(CFLAGS) $(INCLUDES) -c -o $@ $<
$(BUILD)/wpa_crypto.o: $(TOP)h3_bare/cores/wpa_crypto.c | $(BUILD)
	$(CC) $(CFLAGS) $(INCLUDES) -c -o $@ $<
$(BUILD)/net_tcp.o: $(TOP)h3_bare/cores/net_tcp.c | $(BUILD)
	$(CC) $(CFLAGS) $(INCLUDES) -c -o $@ $<
$(BUILD)/net_ftp.o: $(TOP)h3_bare/cores/net_ftp.c | $(BUILD)
	$(CC) $(CFLAGS) $(INCLUDES) -c -o $@ $<
$(BUILD)/fb_text.o: $(TOP)h3_bare/cores/fb_text.c | $(BUILD)
	$(CC) $(CFLAGS) $(INCLUDES) -c -o $@ $<
$(BUILD)/led.o: $(TOP)h3_bare/cores/led.c | $(BUILD)
	$(CC) $(CFLAGS) $(INCLUDES) -c -o $@ $<
$(BUILD)/emu.o: $(TOP)h3_bare/cores/emu.c | $(BUILD)
	$(CC) $(CFLAGS) $(INCLUDES) -c -o $@ $<
$(BUILD)/remap.o: $(TOP)h3_bare/cores/remap.c | $(BUILD)
	$(CC) $(CFLAGS) $(INCLUDES) -c -o $@ $<
$(BUILD)/i2s.o: $(TOP)h3_bare/cores/i2s.c | $(BUILD)
	$(CC) $(CFLAGS) $(INCLUDES) -c -o $@ $<
$(BUILD)/tft_drv.o: $(TOP)h3_bare/cores/tft_drv.c | $(BUILD)
	$(CC) $(CFLAGS) -Wno-array-bounds $(INCLUDES) -c -o $@ $<   # r58: вернул -O2 (r57 -O0 тормозил дисплей)

$(BUILD)/system_atari_h3.o: $(TOP)h3_bare/cores/system_atari_h3.cpp | $(BUILD)
	$(CXX) $(CXXFLAGS) $(INCLUDES) -c -o $@ $<
$(BUILD)/system_a7800_h3.o: $(TOP)h3_bare/cores/system_a7800_h3.cpp | $(BUILD)
	$(CXX) $(CXXFLAGS) $(INCLUDES) -c -o $@ $<
$(BUILD)/system_a5200_h3.o: $(TOP)h3_bare/cores/system_a5200_h3.cpp | $(BUILD)
	$(CXX) $(CXXFLAGS) $(INCLUDES) -c -o $@ $<
$(BUILD)/gameboy_host.o: $(TOP)h3_bare/cores/gameboy_host.cpp | $(BUILD)
	$(CXX) $(CXXFLAGS) $(INCLUDES) -c -o $@ $<
$(BUILD)/gameboy_stubs.o: $(TOP)h3_bare/cores/gameboy_stubs.c | $(BUILD)
	$(CC) $(CFLAGS) $(INCLUDES) -c -o $@ $<
$(BUILD)/lynx_host.o: $(TOP)h3_bare/cores/lynx_host.cpp | $(BUILD)
	$(CXX) $(CXXFLAGS) $(INCLUDES) -c -o $@ $<
$(BUILD)/snes_host.o: $(TOP)h3_bare/cores/snes_host.cpp | $(BUILD)
	$(CXX) $(CXXFLAGS) $(SNES_CFLAGS) $(SNES_INCLUDES) -c -o $@ $<
$(BUILD)/snes_compat.o: $(TOP)h3_bare/cores/snes_compat.c | $(BUILD)
	$(CC) $(CFLAGS) $(SNES_INCLUDES) -c -o $@ $<
$(BUILD)/fceumm_host.o: $(TOP)h3_bare/cores/fceumm/nes_host_fceumm.cpp | $(BUILD)
	$(CXX) $(CXXFLAGS) $(INCLUDES) -c -o $@ $<
$(BUILD)/gpgx_host.o: $(TOP)h3_bare/cores/gpgx/system_gpgx_h3.c | $(BUILD)
	$(CC) $(GPGX_CFLAGS) $(INCLUDES) -c -o $@ $<
$(BUILD)/gpgx_missing.o: $(TOP)h3_bare/cores/gpgx/gpgx_missing.c | $(BUILD)
	$(CC) $(GPGX_CFLAGS) $(INCLUDES) -c -o $@ $<
$(BUILD)/gp_cheats.o: $(TOP)h3_bare/cores/gp_cheats.c | $(BUILD)
	$(CC) $(GPGX_CFLAGS) $(INCLUDES) -c -o $@ $<

$(BUILD)/mcume_%.o: $(TOP)h3_bare/cores/mcume/%.c | $(BUILD)
	$(CC) $(CFLAGS) $(INCLUDES) -std=gnu89 -O0 -c -o $@ $<
$(BUILD)/mcume_Cpu.o: $(TOP)h3_bare/cores/mcume/Cpu.c | $(BUILD)
	$(CC) $(CFLAGS) $(INCLUDES) -std=gnu89 -O2 -c -o $@ $<
$(BUILD)/mcume_Memory.o: $(TOP)h3_bare/cores/mcume/Memory.c | $(BUILD)
	$(CC) $(CFLAGS) $(INCLUDES) -std=gnu89 -O2 -c -o $@ $<

$(BUILD)/a7800_%.o: $(TOP)h3_bare/cores/a7800/%.cpp | $(BUILD)
	$(CXX) $(CXXFLAGS) $(INCLUDES) -c -o $@ $<

$(BUILD)/a5200_atari5200.o: $(TOP)h3_bare/cores/a5200/atari5200.c | $(BUILD)
	$(CC) $(CFLAGS) $(INCLUDES) -std=gnu11 -DHAS_SND=1 -c -o $@ $<
$(BUILD)/a5200_%.o: $(TOP)h3_bare/cores/a5200/%.c | $(BUILD)
	$(CC) $(CFLAGS) $(INCLUDES) -std=gnu89 -c -o $@ $<

$(BUILD)/portfolio_system.o: $(TOP)h3_bare/cores/portfolio/system_portfolio.cpp | $(BUILD)
	$(CXX) $(CXXFLAGS) $(INCLUDES) -c -o $@ $<
$(BUILD)/portfolio_%.o: $(TOP)h3_bare/cores/portfolio/%.cpp | $(BUILD)
	$(CXX) $(CXXFLAGS) $(INCLUDES) -c -o $@ $<

$(BUILD)/gb_%.o: $(TOP)h3_bare/cores/gameboy/%.c | $(BUILD)
	$(CC) $(GBFLAGS) $(INCLUDES) -c -o $@ $<

$(BUILD)/lynx_%.o: $(TOP)h3_bare/cores/lynx/%.cpp | $(BUILD)
	$(CXX) $(CXXFLAGS) $(INCLUDES) -c -o $@ $<
$(BUILD)/lynx_blip_buffer.o: $(TOP)h3_bare/cores/lynx/blip/Blip_Buffer.cpp | $(BUILD)
	$(CXX) $(CXXFLAGS) $(INCLUDES) -fhosted -c -o $@ $<
$(BUILD)/lynx_blip_stereo.o: $(TOP)h3_bare/cores/lynx/blip/Stereo_Buffer.cpp | $(BUILD)
	$(CXX) $(CXXFLAGS) $(INCLUDES) -fhosted -c -o $@ $<

$(BUILD)/ngp_host.o: $(TOP)h3_bare/cores/ngp/ngp_host.cpp | $(BUILD)
	$(CXX) $(CXXFLAGS) $(INCLUDES) -c -o $@ $<
$(BUILD)/ngp_main.o: $(TOP)h3_bare/cores/ngp/main.cpp | $(BUILD)
	$(CXX) $(CXXFLAGS) $(INCLUDES) -c -o $@ $<
$(BUILD)/ngp_memory.o: $(TOP)h3_bare/cores/ngp/memory.cpp | $(BUILD)
	$(CXX) $(CXXFLAGS) $(INCLUDES) -c -o $@ $<
$(BUILD)/ngp_graphics.o: $(TOP)h3_bare/cores/ngp/graphics.cpp | $(BUILD)
	$(CXX) $(CXXFLAGS) $(INCLUDES) -c -o $@ $<
$(BUILD)/ngp_tlcs900h.o: $(TOP)h3_bare/cores/ngp/tlcs900h.cpp | $(BUILD)
	$(CXX) $(CXXFLAGS) $(INCLUDES) -c -o $@ $<
$(BUILD)/ngp_z80.o: $(TOP)h3_bare/cores/ngp/z80.cpp | $(BUILD)
	$(CXX) $(CXXFLAGS) $(INCLUDES) -c -o $@ $<
$(BUILD)/ngp_flash.o: $(TOP)h3_bare/cores/ngp/flash.cpp | $(BUILD)
	$(CXX) $(CXXFLAGS) $(INCLUDES) -c -o $@ $<
$(BUILD)/ngp_neopopsound.o: $(TOP)h3_bare/cores/ngp/neopopsound.c | $(BUILD)
	$(CC) $(CFLAGS) $(INCLUDES) -c -o $@ $<
$(BUILD)/ngp_sound.o: $(TOP)h3_bare/cores/ngp/sound.cpp | $(BUILD)
	$(CXX) $(CXXFLAGS) $(INCLUDES) -c -o $@ $<
$(BUILD)/ngp_ngpBios.o: $(TOP)h3_bare/cores/ngp/ngpBios.cpp | $(BUILD)
	$(CXX) $(CXXFLAGS) $(INCLUDES) -c -o $@ $<
$(BUILD)/ngp_input.o: $(TOP)h3_bare/cores/ngp/input.cpp | $(BUILD)
	$(CXX) $(CXXFLAGS) $(INCLUDES) -c -o $@ $<
# NGP blip-путь (band-limited, как эталон libretro/race): Blip_Buffer из
# PCE mednafen (та же C-версия 0.4.1). Символы Blip_Buffer_* коллизируют с PCE,
# но линковка идёт с --allow-multiple-definition; gc-sections уберёт неиспользуемые.
$(BUILD)/ngp_neopop_blip.o: $(TOP)h3_bare/cores/ngp/neopop_blip.c | $(BUILD)
	$(CC) $(CFLAGS) $(INCLUDES) -DINLINE=inline -I$(TOP)h3_bare/cores/pce_fast/mednafen/include/blip -c -o $@ $<

# r725: sound_init/sound_update в NGP (RACE) имеют ДРУГУЮ сигнатуру, чем в GPGX
# (см. ngp_rename.sh). После сборки ВСЕХ ngp-объектов батч-переименователь
# переименовывает их в ngp_sound_init/ngp_sound_update (согласованно: определения
# neopopsound и ссылки ngp_host) — убирает коллизию с Genesis Plus GX.
NGP_OBJS := $(addprefix $(BUILD)/,ngp_host.o ngp_main.o ngp_memory.o ngp_graphics.o ngp_tlcs900h.o ngp_z80.o ngp_flash.o ngp_neopopsound.o ngp_sound.o ngp_ngpBios.o ngp_input.o ngp_neopop_blip.o)
$(BUILD)/ngp_renamed.stamp: $(NGP_OBJS)
	$(TOP)h3_bare/cores/ngp_rename.sh $(NGP_OBJS)
	touch $@

# Game & Watch / Электроника (murmulator SM5xx core, r1544) — правила сборки.
# Ядро — C (murmulator), host — C++ (gw_host.cpp). Глобальных коллизий с
# проектом нет, objcopy-переименование не требуется.
$(BUILD)/gw_host.o: $(TOP)h3_bare/cores/gw_host.cpp | $(BUILD)
	$(CXX) $(CXXFLAGS) $(GW_INC) $(INCLUDES) -c -o $@ $<
$(BUILD)/gw_sm500core.o: $(GW)/cpus/sm500core.c | $(BUILD)
	$(CC) $(CFLAGS) $(GW_INC) -c -o $@ $<
$(BUILD)/gw_sm500op.o: $(GW)/cpus/sm500op.c | $(BUILD)
	$(CC) $(CFLAGS) $(GW_INC) -c -o $@ $<
$(BUILD)/gw_sm510base.o: $(GW)/cpus/sm510base.c | $(BUILD)
	$(CC) $(CFLAGS) $(GW_INC) -c -o $@ $<
$(BUILD)/gw_sm510core.o: $(GW)/cpus/sm510core.c | $(BUILD)
	$(CC) $(CFLAGS) $(GW_INC) -c -o $@ $<
$(BUILD)/gw_sm510op.o: $(GW)/cpus/sm510op.c | $(BUILD)
	$(CC) $(CFLAGS) $(GW_INC) -c -o $@ $<
$(BUILD)/gw_sm511core.o: $(GW)/cpus/sm511core.c | $(BUILD)
	$(CC) $(CFLAGS) $(GW_INC) -c -o $@ $<
$(BUILD)/gw_sm5acore.o: $(GW)/cpus/sm5acore.c | $(BUILD)
	$(CC) $(CFLAGS) $(GW_INC) -c -o $@ $<
$(BUILD)/gw_system.o: $(GW)/system/gw_system.c | $(BUILD)
	$(CC) $(CFLAGS) $(GW_INC) -c -o $@ $<
$(BUILD)/gw_graphic.o: $(GW)/system/gw_graphic.c | $(BUILD)
	$(CC) $(CFLAGS) $(GW_INC) -c -o $@ $<
$(BUILD)/gw_romloader.o: $(GW)/system/gw_romloader.c | $(BUILD)
	$(CC) $(CFLAGS) $(GW_INC) -c -o $@ $<

# r1575: старое ядро Atari ST (Hatari/WinUAE) удалено — см. atari_st_cw (Castaway).

# r1575: правила ast_* удалены вместе со старым ядром.

# r1566: ядро Atari ST на Castaway (замена WinUAE, PITFALLS §22).
# Точка входа cw_run (cw_host.c); символы ядра переименовываются в cw_*
# (cw_rename.sh), чтобы не пересекаться с другими C-ядрами.
CW := $(TOP)h3_bare/cores/atari_st_cw
CW_INC := -I$(CW) -I$(CW)/cpu -I$(CW)/st -I$(CW)/sound
CW_CFLAGS := $(CFLAGS) $(CW_INC) $(INCLUDES) -fno-strict-aliasing
# r1576: логи cw_run — только при отладке (make CW_DEBUG=1); релиз молчит.
CW_DEBUG ?= 0
CW_DEBUG_FLAGS := $(if $(filter 1,$(CW_DEBUG)),-DCW_DEBUG,)
# op68000.c/op68010.c — фрагменты таблиц, включает сам 68000.c (не отдельные TU).
CW_CPU := 68000 debug nf nfglue op68kadd op68karith op68klogop \
          op68kmisc op68kmove op68kshift op68ksub
# file.c — утилиты имён файлов хоста (floppy.h/memAlloc.h отсутствуют, вызовов нет).
CW_ST  := st blitter cfg fdc ikbd init mem
CW_SND := AY8910 cw_sound
CW_OBJS := $(addprefix $(BUILD)/cw_cpu_,$(addsuffix .o,$(CW_CPU))) \
           $(addprefix $(BUILD)/cw_st_,$(addsuffix .o,$(CW_ST))) \
           $(addprefix $(BUILD)/cw_snd_,$(addsuffix .o,$(CW_SND))) \
           $(BUILD)/cw_host.o $(BUILD)/cw_input.o $(BUILD)/cw_tos_data.o
# До запуска на стенде ядро не в образе: компиляция проверяется отдельно.
CW_ENABLE ?= 1
ifeq ($(CW_ENABLE),1)
OBJ += $(CW_OBJS)
CW_LINK_DEP := $(BUILD)/cw_renamed.stamp
endif

$(BUILD)/cw_cpu_%.o: $(CW)/cpu/%.c | $(BUILD)
	$(CC) $(CW_CFLAGS) -c -o $@ $<
$(BUILD)/cw_st_%.o: $(CW)/st/%.c | $(BUILD)
	$(CC) $(CW_CFLAGS) $(CW_DEBUG_FLAGS) -c -o $@ $<
$(BUILD)/cw_snd_%.o: $(CW)/sound/%.c | $(BUILD)
	$(CC) $(CW_CFLAGS) -c -o $@ $<
$(BUILD)/cw_host.o: $(CW)/cw_host.c | $(BUILD)
	$(CC) $(CFLAGS) $(CW_INC) $(INCLUDES) $(CW_DEBUG_FLAGS) -c -o $@ $<
$(BUILD)/cw_input.o: $(CW)/cw_input.c | $(BUILD)
	$(CC) $(CFLAGS) $(CW_INC) $(INCLUDES) -c -o $@ $<
$(BUILD)/cw_tos_data.o: $(CW)/tos_data.S $(CW)/bios/etos192us.img | $(BUILD)
	$(CC) $(CW_CFLAGS) -c -o $@ $<

$(BUILD)/cw_renamed.stamp: $(CW_OBJS) $(TOP)h3_bare/cores/cw_rename.sh
	$(TOP)h3_bare/cores/cw_rename.sh $(CW_OBJS)
	touch $@

# r1575: генератор таблиц 68000 старого ядра удалён (Castaway таблиц не генерирует).

# ---- GBA ядро mGBA: переименование коллизий crc32/strlcpy (r1132) ----
MGBA_OBJS := $(filter $(addprefix $(BUILD)/,mgba_%),$(OBJ))
$(BUILD)/mgba_renamed.stamp: $(MGBA_OBJS)
	$(TOP)h3_bare/cores/mgba_rename.sh $(MGBA_OBJS)
	touch $@

# ---- GBA ядро mGBA: изолированная компиляция mGBA-core (gba+arm+core+util+gb+inih).
# r1132: полная замена gpsp. У mGBA-core почти все глобалы под уникальными
# префиксами (GBA*/mCore*/mTiming*), поэтому GBA_RENAME не нужен; единственные
# коллизии с другими ядрами — crc32 и strlcpy (mgba_util_*), переименовываются
# скриптом mgba_rename.sh (см. mgba_renamed.stamp). malloc/calloc/free берётся
# из gameboy_stubs.c (bump-аллокатор).
MGBA_DIR := $(TOP)h3_bare/cores/gba_mgba
# r1136: оптимизация СКОРОСТИ интерпретатора mGBA только флагами компилятора
# (логика ядра не тронута). -O3 поверх -O2 из $(CFLAGS) (последний -O-уровень
# побеждает) + -fomit-frame-pointer: для ARMTDMI-декодера/_shift*/load memory это
# меньше прологов и агрессивнее инлайнинг → быстрее диспетчер _armTable/_thumbTable.
# NDEBUG уже отключил assert'ы; frame-pointer не нужен (отладка ядра не ведётся).
MGBA_SPEED := -O3 -fomit-frame-pointer
MGBA_CFLAGS := $(CFLAGS) -DNDEBUG -DMINIMAL_CORE -DM_CORE_GBA -DCOLOR_16_BIT -DCOLOR_5_6_5 -D_BSD_SOURCE -D_DEFAULT_SOURCE -DHAVE_LOCALE $(MGBA_SPEED) -fno-strict-aliasing
MGBA_INC := -I$(MGBA_DIR) -I$(MGBA_DIR)/include $(INCLUDES)

$(BUILD)/gba_mgba_host.o: $(TOP)h3_bare/cores/gba_mgba_host.c | $(BUILD)
	$(CC) $(MGBA_CFLAGS) $(MGBA_INC) -c -o $@ $<
$(BUILD)/gba_bios_data.o: $(TOP)h3_bare/cores/gba_sp/bios_data.S | $(BUILD)
	$(AS) $(MGBA_CFLAGS) -I$(TOP)h3_bare/cores/gba_sp -x assembler-with-cpp -c -o $@ $<

$(BUILD)/mgba_gba_audio.o: $(MGBA_DIR)/gba/audio.c | $(BUILD)
	$(CC) $(MGBA_CFLAGS) $(MGBA_INC) -c -o $@ $<
$(BUILD)/mgba_gba_bios.o: $(MGBA_DIR)/gba/bios.c | $(BUILD)
	$(CC) $(MGBA_CFLAGS) $(MGBA_INC) -c -o $@ $<
$(BUILD)/mgba_gba_cheats.o: $(MGBA_DIR)/gba/cheats.c | $(BUILD)
	$(CC) $(MGBA_CFLAGS) $(MGBA_INC) -c -o $@ $<
$(BUILD)/mgba_gba_core.o: $(MGBA_DIR)/gba/core.c | $(BUILD)
	$(CC) $(MGBA_CFLAGS) $(MGBA_INC) -c -o $@ $<
$(BUILD)/mgba_gba_dma.o: $(MGBA_DIR)/gba/dma.c | $(BUILD)
	$(CC) $(MGBA_CFLAGS) $(MGBA_INC) -c -o $@ $<
$(BUILD)/mgba_gba_gba.o: $(MGBA_DIR)/gba/gba.c | $(BUILD)
	$(CC) $(MGBA_CFLAGS) $(MGBA_INC) -c -o $@ $<
$(BUILD)/mgba_gba_hle-bios.o: $(MGBA_DIR)/gba/hle-bios.c | $(BUILD)
	$(CC) $(MGBA_CFLAGS) $(MGBA_INC) -c -o $@ $<
$(BUILD)/mgba_gba_input.o: $(MGBA_DIR)/gba/input.c | $(BUILD)
	$(CC) $(MGBA_CFLAGS) $(MGBA_INC) -c -o $@ $<
$(BUILD)/mgba_gba_io.o: $(MGBA_DIR)/gba/io.c | $(BUILD)
	$(CC) $(MGBA_CFLAGS) $(MGBA_INC) -c -o $@ $<
$(BUILD)/mgba_gba_memory.o: $(MGBA_DIR)/gba/memory.c | $(BUILD)
	$(CC) $(MGBA_CFLAGS) $(MGBA_INC) -c -o $@ $<
$(BUILD)/mgba_gba_overrides.o: $(MGBA_DIR)/gba/overrides.c | $(BUILD)
	$(CC) $(MGBA_CFLAGS) $(MGBA_INC) -c -o $@ $<
$(BUILD)/mgba_gba_savedata.o: $(MGBA_DIR)/gba/savedata.c | $(BUILD)
	$(CC) $(MGBA_CFLAGS) $(MGBA_INC) -c -o $@ $<
$(BUILD)/mgba_gba_serialize.o: $(MGBA_DIR)/gba/serialize.c | $(BUILD)
	$(CC) $(MGBA_CFLAGS) $(MGBA_INC) -c -o $@ $<
$(BUILD)/mgba_gba_sharkport.o: $(MGBA_DIR)/gba/sharkport.c | $(BUILD)
	$(CC) $(MGBA_CFLAGS) $(MGBA_INC) -c -o $@ $<
$(BUILD)/mgba_gba_sio.o: $(MGBA_DIR)/gba/sio.c | $(BUILD)
	$(CC) $(MGBA_CFLAGS) $(MGBA_INC) -c -o $@ $<
$(BUILD)/mgba_gba_timer.o: $(MGBA_DIR)/gba/timer.c | $(BUILD)
	$(CC) $(MGBA_CFLAGS) $(MGBA_INC) -c -o $@ $<
$(BUILD)/mgba_gba_video.o: $(MGBA_DIR)/gba/video.c | $(BUILD)
	$(CC) $(MGBA_CFLAGS) $(MGBA_INC) -c -o $@ $<
$(BUILD)/mgba_gba_cart_ereader.o: $(MGBA_DIR)/gba/cart/ereader.c | $(BUILD)
	$(CC) $(MGBA_CFLAGS) $(MGBA_INC) -c -o $@ $<
$(BUILD)/mgba_gba_cart_gpio.o: $(MGBA_DIR)/gba/cart/gpio.c | $(BUILD)
	$(CC) $(MGBA_CFLAGS) $(MGBA_INC) -c -o $@ $<
$(BUILD)/mgba_gba_cart_matrix.o: $(MGBA_DIR)/gba/cart/matrix.c | $(BUILD)
	$(CC) $(MGBA_CFLAGS) $(MGBA_INC) -c -o $@ $<
$(BUILD)/mgba_gba_cart_unlicensed.o: $(MGBA_DIR)/gba/cart/unlicensed.c | $(BUILD)
	$(CC) $(MGBA_CFLAGS) $(MGBA_INC) -c -o $@ $<
$(BUILD)/mgba_gba_cart_vfame.o: $(MGBA_DIR)/gba/cart/vfame.c | $(BUILD)
	$(CC) $(MGBA_CFLAGS) $(MGBA_INC) -c -o $@ $<
$(BUILD)/mgba_gba_cheats_codebreaker.o: $(MGBA_DIR)/gba/cheats/codebreaker.c | $(BUILD)
	$(CC) $(MGBA_CFLAGS) $(MGBA_INC) -c -o $@ $<
$(BUILD)/mgba_gba_cheats_gameshark.o: $(MGBA_DIR)/gba/cheats/gameshark.c | $(BUILD)
	$(CC) $(MGBA_CFLAGS) $(MGBA_INC) -c -o $@ $<
$(BUILD)/mgba_gba_cheats_parv3.o: $(MGBA_DIR)/gba/cheats/parv3.c | $(BUILD)
	$(CC) $(MGBA_CFLAGS) $(MGBA_INC) -c -o $@ $<
$(BUILD)/mgba_gba_renderers_cache-set.o: $(MGBA_DIR)/gba/renderers/cache-set.c | $(BUILD)
	$(CC) $(MGBA_CFLAGS) $(MGBA_INC) -c -o $@ $<
$(BUILD)/mgba_gba_renderers_common.o: $(MGBA_DIR)/gba/renderers/common.c | $(BUILD)
	$(CC) $(MGBA_CFLAGS) $(MGBA_INC) -c -o $@ $<
$(BUILD)/mgba_gba_renderers_gl.o: $(MGBA_DIR)/gba/renderers/gl.c | $(BUILD)
	$(CC) $(MGBA_CFLAGS) $(MGBA_INC) -c -o $@ $<
$(BUILD)/mgba_gba_renderers_software-bg.o: $(MGBA_DIR)/gba/renderers/software-bg.c | $(BUILD)
	$(CC) $(MGBA_CFLAGS) $(MGBA_INC) -c -o $@ $<
$(BUILD)/mgba_gba_renderers_software-mode0.o: $(MGBA_DIR)/gba/renderers/software-mode0.c | $(BUILD)
	$(CC) $(MGBA_CFLAGS) $(MGBA_INC) -c -o $@ $<
$(BUILD)/mgba_gba_renderers_software-obj.o: $(MGBA_DIR)/gba/renderers/software-obj.c | $(BUILD)
	$(CC) $(MGBA_CFLAGS) $(MGBA_INC) -c -o $@ $<
$(BUILD)/mgba_gba_renderers_video-software.o: $(MGBA_DIR)/gba/renderers/video-software.c | $(BUILD)
	$(CC) $(MGBA_CFLAGS) $(MGBA_INC) -c -o $@ $<
$(BUILD)/mgba_gba_sio_gbp.o: $(MGBA_DIR)/gba/sio/gbp.c | $(BUILD)
	$(CC) $(MGBA_CFLAGS) $(MGBA_INC) -c -o $@ $<
$(BUILD)/mgba_arm_arm.o: $(MGBA_DIR)/arm/arm.c | $(BUILD)
	$(CC) $(MGBA_CFLAGS) $(MGBA_INC) -c -o $@ $<
$(BUILD)/mgba_arm_decoder-arm.o: $(MGBA_DIR)/arm/decoder-arm.c | $(BUILD)
	$(CC) $(MGBA_CFLAGS) $(MGBA_INC) -c -o $@ $<
$(BUILD)/mgba_arm_decoder-thumb.o: $(MGBA_DIR)/arm/decoder-thumb.c | $(BUILD)
	$(CC) $(MGBA_CFLAGS) $(MGBA_INC) -c -o $@ $<
$(BUILD)/mgba_arm_decoder.o: $(MGBA_DIR)/arm/decoder.c | $(BUILD)
	$(CC) $(MGBA_CFLAGS) $(MGBA_INC) -c -o $@ $<
$(BUILD)/mgba_arm_isa-arm.o: $(MGBA_DIR)/arm/isa-arm.c | $(BUILD)
	$(CC) $(MGBA_CFLAGS) $(MGBA_INC) -c -o $@ $<
$(BUILD)/mgba_arm_isa-thumb.o: $(MGBA_DIR)/arm/isa-thumb.c | $(BUILD)
	$(CC) $(MGBA_CFLAGS) $(MGBA_INC) -c -o $@ $<
$(BUILD)/mgba_core_bitmap-cache.o: $(MGBA_DIR)/core/bitmap-cache.c | $(BUILD)
	$(CC) $(MGBA_CFLAGS) $(MGBA_INC) -c -o $@ $<
$(BUILD)/mgba_core_cache-set.o: $(MGBA_DIR)/core/cache-set.c | $(BUILD)
	$(CC) $(MGBA_CFLAGS) $(MGBA_INC) -c -o $@ $<
$(BUILD)/mgba_core_cheats.o: $(MGBA_DIR)/core/cheats.c | $(BUILD)
	$(CC) $(MGBA_CFLAGS) $(MGBA_INC) -c -o $@ $<
$(BUILD)/mgba_core_config.o: $(MGBA_DIR)/core/config.c | $(BUILD)
	$(CC) $(MGBA_CFLAGS) $(MGBA_INC) -c -o $@ $<
$(BUILD)/mgba_core_core.o: $(MGBA_DIR)/core/core.c | $(BUILD)
	$(CC) $(MGBA_CFLAGS) $(MGBA_INC) -c -o $@ $<
$(BUILD)/mgba_core_directories.o: $(MGBA_DIR)/core/directories.c | $(BUILD)
	$(CC) $(MGBA_CFLAGS) $(MGBA_INC) -c -o $@ $<
$(BUILD)/mgba_core_input.o: $(MGBA_DIR)/core/input.c | $(BUILD)
	$(CC) $(MGBA_CFLAGS) $(MGBA_INC) -c -o $@ $<
$(BUILD)/mgba_core_interface.o: $(MGBA_DIR)/core/interface.c | $(BUILD)
	$(CC) $(MGBA_CFLAGS) $(MGBA_INC) -c -o $@ $<
$(BUILD)/mgba_core_library.o: $(MGBA_DIR)/core/library.c | $(BUILD)
	$(CC) $(MGBA_CFLAGS) $(MGBA_INC) -c -o $@ $<
$(BUILD)/mgba_core_lockstep.o: $(MGBA_DIR)/core/lockstep.c | $(BUILD)
	$(CC) $(MGBA_CFLAGS) $(MGBA_INC) -c -o $@ $<
$(BUILD)/mgba_core_log.o: $(MGBA_DIR)/core/log.c | $(BUILD)
	$(CC) $(MGBA_CFLAGS) $(MGBA_INC) -c -o $@ $<
$(BUILD)/mgba_core_map-cache.o: $(MGBA_DIR)/core/map-cache.c | $(BUILD)
	$(CC) $(MGBA_CFLAGS) $(MGBA_INC) -c -o $@ $<
$(BUILD)/mgba_core_mem-search.o: $(MGBA_DIR)/core/mem-search.c | $(BUILD)
	$(CC) $(MGBA_CFLAGS) $(MGBA_INC) -c -o $@ $<
$(BUILD)/mgba_core_rewind.o: $(MGBA_DIR)/core/rewind.c | $(BUILD)
	$(CC) $(MGBA_CFLAGS) $(MGBA_INC) -c -o $@ $<
$(BUILD)/mgba_core_serialize.o: $(MGBA_DIR)/core/serialize.c | $(BUILD)
	$(CC) $(MGBA_CFLAGS) $(MGBA_INC) -c -o $@ $<
$(BUILD)/mgba_core_sync.o: $(MGBA_DIR)/core/sync.c | $(BUILD)
	$(CC) $(MGBA_CFLAGS) $(MGBA_INC) -c -o $@ $<
$(BUILD)/mgba_core_thread.o: $(MGBA_DIR)/core/thread.c | $(BUILD)
	$(CC) $(MGBA_CFLAGS) $(MGBA_INC) -c -o $@ $<
$(BUILD)/mgba_core_tile-cache.o: $(MGBA_DIR)/core/tile-cache.c | $(BUILD)
	$(CC) $(MGBA_CFLAGS) $(MGBA_INC) -c -o $@ $<
$(BUILD)/mgba_core_timing.o: $(MGBA_DIR)/core/timing.c | $(BUILD)
	$(CC) $(MGBA_CFLAGS) $(MGBA_INC) -c -o $@ $<
$(BUILD)/mgba_util_audio-buffer.o: $(MGBA_DIR)/util/audio-buffer.c | $(BUILD)
	$(CC) $(MGBA_CFLAGS) $(MGBA_INC) -c -o $@ $<
$(BUILD)/mgba_util_audio-resampler.o: $(MGBA_DIR)/util/audio-resampler.c | $(BUILD)
	$(CC) $(MGBA_CFLAGS) $(MGBA_INC) -c -o $@ $<
$(BUILD)/mgba_util_circle-buffer.o: $(MGBA_DIR)/util/circle-buffer.c | $(BUILD)
	$(CC) $(MGBA_CFLAGS) $(MGBA_INC) -c -o $@ $<
$(BUILD)/mgba_util_configuration.o: $(MGBA_DIR)/util/configuration.c | $(BUILD)
	$(CC) $(MGBA_CFLAGS) $(MGBA_INC) -c -o $@ $<
$(BUILD)/mgba_util_convolve.o: $(MGBA_DIR)/util/convolve.c | $(BUILD)
	$(CC) $(MGBA_CFLAGS) $(MGBA_INC) -c -o $@ $<
$(BUILD)/mgba_util_crc32.o: $(MGBA_DIR)/util/crc32.c | $(BUILD)
	$(CC) $(MGBA_CFLAGS) $(MGBA_INC) -c -o $@ $<
$(BUILD)/mgba_util_elf-read.o: $(MGBA_DIR)/util/elf-read.c | $(BUILD)
	$(CC) $(MGBA_CFLAGS) $(MGBA_INC) -c -o $@ $<
$(BUILD)/mgba_util_formatting.o: $(MGBA_DIR)/util/formatting.c | $(BUILD)
	$(CC) $(MGBA_CFLAGS) $(MGBA_INC) -c -o $@ $<
$(BUILD)/mgba_util_gbk-table.o: $(MGBA_DIR)/util/gbk-table.c | $(BUILD)
	$(CC) $(MGBA_CFLAGS) $(MGBA_INC) -c -o $@ $<
$(BUILD)/mgba_util_geometry.o: $(MGBA_DIR)/util/geometry.c | $(BUILD)
	$(CC) $(MGBA_CFLAGS) $(MGBA_INC) -c -o $@ $<
$(BUILD)/mgba_util_gui.o: $(MGBA_DIR)/util/gui.c | $(BUILD)
	$(CC) $(MGBA_CFLAGS) $(MGBA_INC) -c -o $@ $<
$(BUILD)/mgba_util_hash.o: $(MGBA_DIR)/util/hash.c | $(BUILD)
	$(CC) $(MGBA_CFLAGS) $(MGBA_INC) -c -o $@ $<
$(BUILD)/mgba_util_image.o: $(MGBA_DIR)/util/image.c | $(BUILD)
	$(CC) $(MGBA_CFLAGS) $(MGBA_INC) -c -o $@ $<
$(BUILD)/mgba_util_interpolator.o: $(MGBA_DIR)/util/interpolator.c | $(BUILD)
	$(CC) $(MGBA_CFLAGS) $(MGBA_INC) -c -o $@ $<
$(BUILD)/mgba_util_md5.o: $(MGBA_DIR)/util/md5.c | $(BUILD)
	$(CC) $(MGBA_CFLAGS) $(MGBA_INC) -c -o $@ $<
$(BUILD)/mgba_util_memory.o: $(MGBA_DIR)/util/memory.c | $(BUILD)
	$(CC) $(MGBA_CFLAGS) $(MGBA_INC) -c -o $@ $<
$(BUILD)/mgba_util_patch-fast.o: $(MGBA_DIR)/util/patch-fast.c | $(BUILD)
	$(CC) $(MGBA_CFLAGS) $(MGBA_INC) -c -o $@ $<
$(BUILD)/mgba_util_patch-ips.o: $(MGBA_DIR)/util/patch-ips.c | $(BUILD)
	$(CC) $(MGBA_CFLAGS) $(MGBA_INC) -c -o $@ $<
$(BUILD)/mgba_util_patch-ups.o: $(MGBA_DIR)/util/patch-ups.c | $(BUILD)
	$(CC) $(MGBA_CFLAGS) $(MGBA_INC) -c -o $@ $<
$(BUILD)/mgba_util_patch.o: $(MGBA_DIR)/util/patch.c | $(BUILD)
	$(CC) $(MGBA_CFLAGS) $(MGBA_INC) -c -o $@ $<
$(BUILD)/mgba_util_ring-fifo.o: $(MGBA_DIR)/util/ring-fifo.c | $(BUILD)
	$(CC) $(MGBA_CFLAGS) $(MGBA_INC) -c -o $@ $<
$(BUILD)/mgba_util_sfo.o: $(MGBA_DIR)/util/sfo.c | $(BUILD)
	$(CC) $(MGBA_CFLAGS) $(MGBA_INC) -c -o $@ $<
$(BUILD)/mgba_util_sha1.o: $(MGBA_DIR)/util/sha1.c | $(BUILD)
	$(CC) $(MGBA_CFLAGS) $(MGBA_INC) -c -o $@ $<
$(BUILD)/mgba_util_string.o: $(MGBA_DIR)/util/string.c | $(BUILD)
	$(CC) $(MGBA_CFLAGS) $(MGBA_INC) -c -o $@ $<
$(BUILD)/mgba_util_table.o: $(MGBA_DIR)/util/table.c | $(BUILD)
	$(CC) $(MGBA_CFLAGS) $(MGBA_INC) -c -o $@ $<
$(BUILD)/mgba_util_text-codec.o: $(MGBA_DIR)/util/text-codec.c | $(BUILD)
	$(CC) $(MGBA_CFLAGS) $(MGBA_INC) -c -o $@ $<
$(BUILD)/mgba_util_vector.o: $(MGBA_DIR)/util/vector.c | $(BUILD)
	$(CC) $(MGBA_CFLAGS) $(MGBA_INC) -c -o $@ $<
$(BUILD)/mgba_util_vfs.o: $(MGBA_DIR)/util/vfs.c | $(BUILD)
	$(CC) $(MGBA_CFLAGS) $(MGBA_INC) -c -o $@ $<
$(BUILD)/mgba_util_vfs_vfs-fifo.o: $(MGBA_DIR)/util/vfs/vfs-fifo.c | $(BUILD)
	$(CC) $(MGBA_CFLAGS) $(MGBA_INC) -c -o $@ $<
$(BUILD)/mgba_util_vfs_vfs-lzma.o: $(MGBA_DIR)/util/vfs/vfs-lzma.c | $(BUILD)
	$(CC) $(MGBA_CFLAGS) $(MGBA_INC) -c -o $@ $<
$(BUILD)/mgba_util_vfs_vfs-mem.o: $(MGBA_DIR)/util/vfs/vfs-mem.c | $(BUILD)
	$(CC) $(MGBA_CFLAGS) $(MGBA_INC) -c -o $@ $<
$(BUILD)/mgba_gb_audio.o: $(MGBA_DIR)/gb/audio.c | $(BUILD)
	$(CC) $(MGBA_CFLAGS) $(MGBA_INC) -c -o $@ $<
$(BUILD)/mgba_third-party_inih_ini.o: $(MGBA_DIR)/third-party/inih/ini.c | $(BUILD)
	$(CC) $(MGBA_CFLAGS) $(MGBA_INC) -c -o $@ $<

$(BUILD)/fceumm_%.o: $(TOP)h3_bare/cores/fceumm/%.c | $(BUILD)
	$(CC) $(FCEUMM_CFLAGS) $(INCLUDES) -c -o $@ $<
$(BUILD)/fceumm_in_%.o: $(TOP)h3_bare/cores/fceumm/input/%.c | $(BUILD)
	$(CC) $(FCEUMM_CFLAGS) $(INCLUDES) -c -o $@ $<
$(BUILD)/fceumm_b_%.o: $(TOP)h3_bare/cores/fceumm/boards/%.c | $(BUILD)
	$(CC) $(FCEUMM_CFLAGS) $(INCLUDES) -c -o $@ $<
$(BUILD)/fceumm_libretro_compat.o: $(TOP)h3_bare/cores/fceumm/libretro_compat.c | $(BUILD)
	$(CC) $(FCEUMM_CFLAGS) $(INCLUDES) -c -o $@ $<

# SNES: PPU дублируется между FCEUmm и Snes9x — переименовываем во ВСЕХ snes_*.o
# (build.sh применял objcopy --redefine-sym PPU=snes_PPU ко всем объектам SNES),
# иначе другие файлы ядра остаются со ссылками на общий PPU.
$(BUILD)/snes_%.o: $(TOP)h3_bare/cores/snes/%.c | $(BUILD)
	$(CC) $(SNES_CFLAGS) $(SNES_INCLUDES) -c -o $@.tmp $<
	$(OBJCOPY) --redefine-sym PPU=snes_PPU $@.tmp $@
	rm -f $@.tmp

# ---- GPGX (Mega Drive / SMS) — паттерн-правила по подкаталогам ----
$(BUILD)/gpgx_core_%.o: $(TOP)h3_bare/cores/gpgx/core/%.c | $(BUILD)
	$(CC) $(GPGX_CFLAGS) $(INCLUDES) -c -o $@ $<
$(BUILD)/gpgx_z80_%.o: $(TOP)h3_bare/cores/gpgx/core/z80/%.c | $(BUILD)
	$(CC) $(GPGX_CFLAGS) $(INCLUDES) -c -o $@ $<
$(BUILD)/gpgx_m68k_%.o: $(TOP)h3_bare/cores/gpgx/core/m68k/%.c | $(BUILD)
	$(CC) $(GPGX_CFLAGS) $(INCLUDES) -c -o $@ $<
$(BUILD)/gpgx_ntsc_%.o: $(TOP)h3_bare/cores/gpgx/core/ntsc/%.c | $(BUILD)
	$(CC) $(GPGX_CFLAGS) $(INCLUDES) -c -o $@ $<
$(BUILD)/gpgx_sound_%.o: $(TOP)h3_bare/cores/gpgx/core/sound/%.c | $(BUILD)
	$(CC) $(GPGX_CFLAGS) $(INCLUDES) -c -o $@ $<
$(BUILD)/gpgx_input_hw_%.o: $(TOP)h3_bare/cores/gpgx/core/input_hw/%.c | $(BUILD)
	$(CC) $(GPGX_CFLAGS) $(INCLUDES) -c -o $@ $<
$(BUILD)/gpgx_cart_hw_%.o: $(TOP)h3_bare/cores/gpgx/core/cart_hw/%.c | $(BUILD)
	$(CC) $(GPGX_CFLAGS) $(INCLUDES) -c -o $@ $<
$(BUILD)/gpgx_cd_hw_%.o: $(TOP)h3_bare/cores/gpgx/core/cd_hw/%.c | $(BUILD)
	$(CC) $(GPGX_CFLAGS) $(INCLUDES) -c -o $@ $<
$(BUILD)/gpgx_svp_%.o: $(TOP)h3_bare/cores/gpgx/core/cart_hw/svp/%.c | $(BUILD)
	$(CC) $(GPGX_CFLAGS) $(INCLUDES) -c -o $@ $<

# ---- Линковка ----
# Линкуем через response-файл linker.rsp: список объектов (~1300 шт.) не
# влезает в командную строку Windows (~32K), а длинный printf в рецепте
# обрезался — часть объектов (mcume_Collision.o) молча терялась и линковка
# падала с «undefined reference to col_state».
# r965: rsp пишется make-функцией $(file) — без внешних процессов и без
# ограничения длины; пути для нативного линкера переводятся в Windows-вид
# ОДНИМ вызовом cygpath (cygpath -m $(CURDIR)), дальше — $(subst).
ifeq ($(shell command -v cygpath 2>/dev/null),)
WINPATH = $1
else
WINROOT := $(shell cygpath -m $(CURDIR))
WINPATH = $(subst //,/,$(subst $(CURDIR)/,$(WINROOT)/,$(1)))
endif
$(ELF): $(OBJ) $(TOP)h3_bare/platform/linker.ld $(BUILD)/ms1504_renamed.stamp $(BUILD)/pxt_renamed.stamp $(BUILD)/ngp_renamed.stamp $(BUILD)/mgba_renamed.stamp $(BUILD)/a8_host.o $(BUILD)/a8_fs.o $(BUILD)/a8_renamed.stamp $(BUILD)/cpc_renamed.stamp $(BUILD)/frodo_renamed.stamp $(BUILD)/u4a_renamed.stamp $(CW_LINK_DEP) $(BUILD)/libpom2port.a
	$(file >$(BUILD)/linker.rsp)
	$(foreach o,$(OBJ),$(file >>$(BUILD)/linker.rsp,$(call WINPATH,$(o))))
	$(file >>$(BUILD)/linker.rsp,$(call WINPATH,$(BUILD)/libpom2port.a))
	$(file >>$(BUILD)/linker.rsp,-lstdc++ -lgcc -lc -lm -lgcc)
	$(LD) -T $(TOP)h3_bare/platform/linker.ld -nostdlib -Wl,-gc-sections \
	    -Wl,--allow-multiple-definition \
	    -o $@ @$(BUILD)/linker.rsp

$(BIN): $(ELF) $(BUILD)/linkcheck.stamp
	$(OBJCOPY) -O binary $(ELF) $@
	cp -f $@ $(TOP)h3_bare.bin
	@echo "--- h3_bare.bin: $$(stat -c%s $@) байт (build/ и корень) ---"

# r703 (C6): проверка целостности линковки обособленным шагом.
# Bare-metal образ самодостаточен: не должно быть НЕопределённых символов
# (undefined refs) в итоговом ELF. Дополнительно ловим «тихие» коллизии objcopy-
# переименований (gc-blargg/msx/bk/gba/cps1): повторное определение одних и тех же
# blargg-символов (Blip_Buffer и т.п. БЕЗ суффикса _gc) означало бы, что gc-объект
# не был переименован и склеился с Lynx-версией (краш Coleco, r0.193).
$(BUILD)/linkcheck.stamp: $(ELF) $(OBJ)
	@echo "linkcheck: undefined symbols + межобъектные дубли глобалов..."
	@if arm-none-eabi-nm $(ELF) | awk '$$1=="U" || $$1=="w" || $$1=="v" {print}' | grep -q .; then \
	    echo "ОШИБКА: в h3_bare.elf есть неразрешённые символы:"; \
	    arm-none-eabi-nm $(ELF) | awk '$$1=="U" || $$1=="w" || $$1=="v" {print "  "$$0}'; \
	    exit 1; \
	fi
	@if printf '%s\n' $(OBJ) | xargs -n 1 arm-none-eabi-nm 2>/dev/null | \
	    awk '$$2=="T"||$$2=="D"||$$2=="B" {print $$3}' | sort | uniq -d | \
	    grep -vE '^(emu_sndInit|BurnYM2612UpdateRequest|emu_sndPlaySound|emu_sndPlayBuzz|emu_FileRead|SndSave_|_Z18system18_io_chip_r[ij]$$|_Z18system18_io_chip_w[ij]t$$|_Z19HamawayGfxBankWritejt$$|_Z20System18GfxBankWritejt$$)$$' | \
	    grep -q .; then \
	    echo "ОШИБКА: межобъектные дубли глобальных символов (T/D/B, >1 .o):"; \
	    printf '%s\n' $(OBJ) | xargs -n 1 arm-none-eabi-nm 2>/dev/null | \
	        awk '$$2=="T"||$$2=="D"||$$2=="B" {print $$3}' | sort | uniq -d | \
	        grep -vE '^(emu_sndInit|BurnYM2612UpdateRequest|emu_sndPlaySound|emu_sndPlayBuzz|emu_FileRead|SndSave_|_Z18system18_io_chip_r[ij]$$|_Z18system18_io_chip_w[ij]t$$|_Z19HamawayGfxBankWritejt$$|_Z20System18GfxBankWritejt$$)$$' | \
	        while read s; do echo "  дубль: $$s"; done; \
	    exit 1; \
	fi
	@touch $@
	@echo "linkcheck: OK"

.PHONY: all clean sd fel help
all: $(BIN)

clean:
	rm -rf $(BUILD) $(TOP)h3_bare.bin

# ---- SD-образ (опционально) ----
sd: $(BIN)
	@mkdir -p $(BUILD)/u-boot
	@if [ ! -f $(BUILD)/u-boot/u-boot-sunxi-with-spl.bin ]; then \
	    echo "Файл build/u-boot/u-boot-sunxi-with-spl.bin не найден."; \
	    echo "Соберите U-Boot вручную (см. docs/BUILD.md)."; \
	    exit 1; \
	fi
	@printf 'fatload mmc 0 0x40000000 h3_bare.bin\ngo 0x40000000\n' > $(BUILD)/boot.cmd
	@mkimage -A arm -T script -C none -n "pico-retro" -d $(BUILD)/boot.cmd $(BUILD)/boot.scr
	@dd if=/dev/zero bs=1M count=64 of=$(IMG) 2>/dev/null
	@dd if=$(BUILD)/u-boot/u-boot-sunxi-with-spl.bin of=$(IMG) bs=1k seek=8 conv=notrunc 2>/dev/null
	@dd if=/dev/zero bs=1M count=48 of=$(BUILD)/fatpart.bin 2>/dev/null
	@mkfs.vfat -F 32 -n H3_RETRO $(BUILD)/fatpart.bin >/dev/null 2>&1
	@export MTOOLS_SKIP_CHECK=1; \
	    mcopy -i $(BUILD)/fatpart.bin $(BUILD)/boot.scr ::boot.scr; \
	    mcopy -i $(BUILD)/fatpart.bin $(BIN) ::h3_bare.bin; \
	    mmd -i $(BUILD)/fatpart.bin ::roms; \
	    for d in $(TOP)roms/*/; do mmd -i $(BUILD)/fatpart.bin "::roms/$$(basename $$d)"; done; \
	    for f in $(TOP)roms/*/*; do [ -f "$$f" ] && mcopy -i $(BUILD)/fatpart.bin "$$f" "::roms/$$(basename $$(dirname $$f))/$$(basename $$f)"; done
	@dd if=$(BUILD)/fatpart.bin of=$(IMG) bs=1M seek=16 conv=notrunc 2>/dev/null
	@python3 -c 'import struct,sys; img=open(sys.argv[1],"r+b"); img.seek(446); img.write(b"\x00"*64); img.seek(446); img.write(b"\x80\x01\x01\x00\x0c\xfe\xff\xff"+struct.pack("<II",32768,98304)); img.seek(510); img.write(b"\x55\xaa"); img.close()' $(IMG)
	@rm -f $(BUILD)/fatpart.bin
	@echo "--- h3_bare.img: $$(stat -c%s $(IMG)) байт ---"

fel: $(BIN)
	sudo sunxi-fel write 0x40000000 $(BIN) execute 0x40000000

help:
	@echo "make            — собрать build/h3_bare.bin (+ копия в корень)"
	@echo "make -j\$$(nproc) — параллельная сборка (все ядра)"
	@echo "make clean      — удалить build/"
	@echo "make sd         — SD-образ (нужен U-Boot SPL)"
	@echo "make fel        — заливка через sunxi-fel"
# Coleco OS-7 BIOS (вшитый, сборка из bios_data.S)
$(BUILD)/coleco_bios.o: $(TOP)h3_bare/cores/gearcoleco/bios_data.S | $(BUILD)
	$(AS) $(CFLAGS) -I$(TOP)h3_bare/cores/gearcoleco -x assembler-with-cpp -c -o $@ $<

# r1155 (E10): зависимости от .h (см. DEPFLAGS). Нативный gcc пишет в .d
# виндовые пути (E:/...), а MSYS-make внутри работает с /e/... — цели не
# совпали бы, поэтому .d сводятся в build/deps.mk с конвертацией буквы диска.
# r1611: компиляция идёт в `-o $@.tmp`, поэтому -MMD пишет цель `<obj>.o.tmp`,
# а не `<obj>.o` — объект оставался без зависимостей, и правка .h его НЕ
# пересобирала (стенд: nBurnDrvCount=1992 при массиве pDriver на 1962 →
# выход за массив и Data Abort в BurnDrvGetIndex). Переименовываем цель в sed.
# -include молчит, если deps.mk ещё нет (первая сборка после make clean).
DEPS_D  := $(sort $(wildcard $(BUILD)/*.d))
DEPS_MK := $(BUILD)/deps.mk
ifneq ($(DEPS_D),)
$(DEPS_MK): $(DEPS_D)
	@sed -E -e 's#([A-Za-z]):/#/\L\1/#g' -e 's#\.o\.tmp:#.o:#' $(DEPS_D) > $@
-include $(DEPS_MK)
endif
