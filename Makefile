ifeq ($(strip $(DEVKITARM)),)
$(error "DEVKITARM environment variable is not set")
endif

include $(DEVKITARM)/ds_rules

export TOPDIR      ?= $(CURDIR)
export NITRO_FILES := $(TOPDIR)/nitrofiles

TARGET   := NavalBattleshipDS
BUILD    := build
SOURCES  := source
ARCH     := -march=armv5te -mtune=arm946e-s -mthumb -mthumb-interwork

EXTRA_INC := -I$(LIBNDS)/include $(if $(wildcard $(CALICO)/include),-I$(CALICO)/include)
EXTRA_LIB := -L$(LIBNDS)/lib $(if $(wildcard $(CALICO)/lib),-L$(CALICO)/lib)

CFLAGS   := -O2 -Wall $(ARCH) -D__NDS__ -DARM9 $(EXTRA_INC)
CXXFLAGS := $(CFLAGS) -fno-rtti -fno-exceptions
ASFLAGS  := $(ARCH)
LDFLAGS  := -specs=ds_arm9.specs $(ARCH) -Wl,-Map,$(TOPDIR)/$(TARGET).map
LIBS     := $(if $(wildcard $(LIBNDS)/lib/libfilesystem.a),-lfilesystem) \
            $(if $(wildcard $(LIBNDS)/lib/libfat.a),-lfat) \
            -lnds9 $(if $(wildcard $(CALICO)/lib),-lcalico_ds9) -lm

export OUTPUT   := $(TOPDIR)/$(TARGET)
export LD       := $(CXX)
export OFILES   := main.o
export LIBPATHS := $(EXTRA_LIB)

ifneq ($(BUILD),$(notdir $(CURDIR)))

.PHONY: all $(BUILD) clean

all: $(BUILD)

$(BUILD):
	@mkdir -p $@
	@$(MAKE) --no-print-directory -C $(BUILD) -f $(TOPDIR)/Makefile

clean:
	@rm -rf $(BUILD) $(TARGET).elf $(TARGET).nds $(TARGET).map

else

VPATH := $(TOPDIR)/$(SOURCES)

$(OUTPUT).nds : $(OUTPUT).elf
$(OUTPUT).elf : $(OFILES)

%.o : %.cpp
	@echo Compiling $(notdir $<)...
	$(CXX) $(CXXFLAGS) -c $< -o $@

endif
