PS3DEV ?= /usr/local/ps3dev
PSL1GHT ?= $(PS3DEV)
export PSL1GHT
PS3_TOOLS ?= $(PS3DEV)/bin
PPU ?= $(PS3DEV)/ppu/bin/ppu-
HOST_CC ?= cc
PYTHON ?= python3
BUILD := build
PACKAGE := Phosphor-PS3-v1.0.0.pkg
CONTENT_ID := UP0001-PHSP00001_00-PHOSPHORPS300000
PKGROOT := $(BUILD)/pkg
PS3_FLAGS := -std=gnu11 -O2 -Wall -Wextra -Werror -mcpu=cell -mhard-float \
             -ffunction-sections -fdata-sections -Isrc -Iassets -I$(PSL1GHT)/ppu/include
HOST_FLAGS := -std=c11 -O2 -Wall -Wextra -Werror -Isrc -Iassets
# Pull librt before libc so the allocator lock exists when the file initializer calls strdup.
LIBS := -lrsx -lgcm_sys -lio -lsysutil -lrt -llv2 -lm
OBJECTS := $(BUILD)/main.o $(BUILD)/registry.o $(BUILD)/ui.o $(BUILD)/notices.o

.PHONY: all clean test validate
all: $(PACKAGE)

$(BUILD):
	mkdir -p $@

$(BUILD)/%.o: src/%.c | $(BUILD)
	$(PPU)gcc $(PS3_FLAGS) -MMD -MP -c $< -o $@

-include $(OBJECTS:.o=.d)

# Preserve the dependency notices in the executable as well as in the source.
$(BUILD)/notices.o: src/notices.S licenses/PSL1GHT-MIT.txt licenses/Phosphor-Bitmap-Font-OFL.txt licenses/Newlib-1.20.0.txt | $(BUILD)
	$(PPU)gcc -c $< -o $@

$(BUILD)/phosphor.elf: $(OBJECTS)
	$(PPU)gcc -Wl,--wrap=_init $^ -L$(PSL1GHT)/ppu/lib $(LIBS) -o $@

$(PKGROOT)/USRDIR/EBOOT.BIN: $(BUILD)/phosphor.elf
	mkdir -p $(@D)
	$(PPU)strip --strip-unneeded $< -o $(BUILD)/phosphor-stripped.elf
	$(PS3_TOOLS)/sprxlinker $(BUILD)/phosphor-stripped.elf
	$(PS3_TOOLS)/make_self_npdrm $(BUILD)/phosphor-stripped.elf $@ $(CONTENT_ID)

$(PKGROOT)/PARAM.SFO: assets/sfo.xml
	mkdir -p $(@D)
	$(PS3_TOOLS)/sfo --fromxml $< $@

$(PKGROOT)/ICON0.PNG: assets/ICON0.PNG
	mkdir -p $(@D)
	cp $< $@

$(PACKAGE): $(PKGROOT)/USRDIR/EBOOT.BIN $(PKGROOT)/PARAM.SFO $(PKGROOT)/ICON0.PNG
	$(PS3_TOOLS)/pkg --contentid=$(CONTENT_ID) $(PKGROOT)/ $(BUILD)/$(PACKAGE)
	cp $(BUILD)/$(PACKAGE) $@

$(BUILD)/test_registry: tests/test_registry.c src/registry.c src/registry.h | $(BUILD)
	$(HOST_CC) $(HOST_FLAGS) -D_POSIX_C_SOURCE=200809L tests/test_registry.c src/registry.c -o $@

test: $(BUILD)/test_registry
	./$(BUILD)/test_registry

$(BUILD)/render_ui: tools/render_ui.c src/ui.c src/ui.h assets/font_data.h | $(BUILD)
	$(HOST_CC) $(HOST_FLAGS) tools/render_ui.c src/ui.c -lm -o $@

validate: $(PACKAGE)
	$(PYTHON) tools/check_startup.py $(PPU) $(BUILD)
	$(PYTHON) tools/validate_package.py $(PACKAGE) $(PS3_TOOLS)/pkg $(PKGROOT)

clean:
	rm -rf $(BUILD) $(PACKAGE)
