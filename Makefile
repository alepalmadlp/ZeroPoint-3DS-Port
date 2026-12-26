#---------------------------------------------------------------------------------
.SUFFIXES:
#---------------------------------------------------------------------------------

ifeq ($(strip $(DEVKITPRO)),)
$(error "Please set DEVKITPRO in your environment. export DEVKITPRO=<path to>devkitPro")
endif

ifeq ($(strip $(DEVKITARM)),)
$(error "Please set DEVKITARM in your environment. export DEVKITARM=<path to>devkitARM")
endif

export PATH := $(DEVKITPRO)/tools/bin:$(DEVKITARM)/bin:tools/bin:../tools/bin:$(PATH)

#---------------------------------------------------------------------------------
# Metadata & Project Layout
#---------------------------------------------------------------------------------
TARGET          := ZeroPoint
APP_TITLE       := Zero Point
APP_DESCRIPTION := Zero Point (1998, Unico) - Native 1:1 Arcade Port
APP_AUTHOR      := Unico / 3DS Port
ICON            := meta/icon.png

ifdef IN_BUILD
APP_ICON        := ../$(ICON)
else
APP_ICON        := $(ICON)
endif

include $(DEVKITARM)/3ds_rules

BUILD           := build
SOURCES         := source source/input source/video source/core source/audio source/audio/ymfm source/cpu/musashi
INCLUDES        := source source/cpu/musashi source/audio/ymfm
ROMFS           := romfs

PYTHON          ?= python
BANNERTOOL      ?= $(shell which bannertool 2>/dev/null)
MAKEROM         ?= $(shell which makerom 2>/dev/null)

#---------------------------------------------------------------------------------
# Code Generation Flags (ARM11 MPCore / VFPv2 hard-float)
#---------------------------------------------------------------------------------
ARCH     := -march=armv6k -mtune=mpcore -mfloat-abi=hard -mtp=soft

COMMON_FLAGS := -g -Wall -Wextra -O3 -ffast-math -fno-strict-aliasing \
                -mword-relocations -ffunction-sections -fdata-sections \
                $(ARCH) $(INCLUDE) -D__3DS__

CFLAGS   := $(COMMON_FLAGS) -std=gnu11 -Wno-unused-parameter -Wno-unused-variable -Wno-sign-compare -Wno-old-style-definition -Wno-implicit-fallthrough -Wno-unused-but-set-variable
CXXFLAGS := $(COMMON_FLAGS) -fno-rtti -fno-exceptions -std=gnu++17 -Wno-unused-parameter
ASFLAGS  := -g $(ARCH)
LDFLAGS   = -specs=3dsx.specs -g $(ARCH) -Wl,--gc-sections -Wl,-Map,$(notdir $*.map)

LIBS     := -lcitro2d -lcitro3d -lctru -lm
LIBDIRS  := $(CTRULIB)

#---------------------------------------------------------------------------------
ifndef IN_BUILD
#---------------------------------------------------------------------------------

# Use space-safe `..` relative paths inside $(BUILD) so parent directories with spaces work cleanly
export OUTPUT   := ../$(TARGET)
export DEPSDIR  := .
export VPATH    := $(foreach dir,$(SOURCES),../$(dir))

export INCLUDE  := $(foreach dir,$(INCLUDES),-I../$(dir)) \
                   $(foreach dir,$(LIBDIRS),-I$(dir)/include) \
                   -I.

export LIBPATHS := $(foreach dir,$(LIBDIRS),-L$(dir)/lib)

export APP_ICON   := ../$(ICON)
export _3DSXDEPS  := $(OUTPUT).smdh
export _3DSXFLAGS := --smdh=../$(TARGET).smdh --romfs=../$(ROMFS)

.PHONY: all cia extract meta clean clean-assets

#---------------------------------------------------------------------------------
all: source/cpu/musashi/m68kcpu.c $(ROMFS)/rom/cpu_68k.bin $(ICON) $(BUILD)
	@$(MAKE) --no-print-directory -C $(BUILD) -f ../Makefile IN_BUILD=1

source/cpu/musashi/m68kcpu.c:
	@echo "[CORES] Descargando Musashi v3.4 y ymfm..."
	@$(PYTHON) tools/fetch_cores.py

$(BUILD):
	@mkdir -p $@

$(ICON) meta/banner.png meta/banner_jingle.wav:
	@echo "[META] Generando icon.png, banner.png y banner_jingle.wav..."
	@$(PYTHON) tools/gen_meta_assets.py

$(ROMFS)/rom/cpu_68k.bin:
	@echo "[EXTRACT] Ejecutando pipeline de extraccion desde zeropnt.zip..."
	@$(PYTHON) tools/extract_assets.py

extract: meta
	@$(PYTHON) tools/extract_assets.py

meta:
	@$(PYTHON) tools/gen_meta_assets.py

#---------------------------------------------------------------------------------
cia: all meta/banner.png meta/banner_jingle.wav meta/zeropoint.rsf
ifeq ($(strip $(BANNERTOOL)),)
	$(error "No se encontro 'bannertool' en PATH ni en $(DEVKITPRO)/tools/bin")
endif
ifeq ($(strip $(MAKEROM)),)
	$(error "No se encontro 'makerom' en PATH ni en $(DEVKITPRO)/tools/bin")
endif
	@echo "[CIA] Generando banner.bnr e icon.icn..."
	@"$(BANNERTOOL)" makebanner -i meta/banner.png -a meta/banner_jingle.wav -o $(BUILD)/banner.bnr
	@"$(BANNERTOOL)" makesmdh -s "$(APP_TITLE)" -l "$(APP_DESCRIPTION)" -p "$(APP_AUTHOR)" -i $(ICON) -r regionfree -f visible,allow3d,recordusage -o $(BUILD)/icon.icn
	@echo "[CIA] Empaquetando $(TARGET).cia..."
	@"$(MAKEROM)" -f cia -o $(TARGET).cia -rsf meta/zeropoint.rsf -target t -exefslogo -elf $(TARGET).elf -icon $(BUILD)/icon.icn -banner $(BUILD)/banner.bnr
	@echo "built ... $(TARGET).cia"

#---------------------------------------------------------------------------------
clean:
	@echo clean ...
	@rm -fr $(BUILD) $(TARGET).3dsx $(TARGET).cia $(TARGET).smdh $(TARGET).elf

clean-assets: clean
	@rm -fr assets_gen $(ROMFS)

#---------------------------------------------------------------------------------
else
#---------------------------------------------------------------------------------

# Discover source files in Stage 2 (after tools/fetch_cores.py has populated musashi/ymfm on fresh clones)
CFILES   := $(foreach dir,$(SOURCES),$(notdir $(wildcard ../$(dir)/*.c)))
CPPFILES := $(foreach dir,$(SOURCES),$(notdir $(wildcard ../$(dir)/*.cpp)))
SFILES   := $(foreach dir,$(SOURCES),$(notdir $(wildcard ../$(dir)/*.s)))

ifeq ($(strip $(CPPFILES)),)
    LD := $(CC)
else
    LD := $(CXX)
endif

OFILES := $(CPPFILES:.cpp=.o) $(CFILES:.c=.o) $(SFILES:.s=.o)

$(OUTPUT).3dsx : $(OUTPUT).elf $(_3DSXDEPS)

$(OUTPUT).elf  : $(OFILES)

-include $(DEPSDIR)/*.d

#---------------------------------------------------------------------------------
endif
#---------------------------------------------------------------------------------
