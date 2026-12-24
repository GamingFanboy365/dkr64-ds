# Diddy Kong Racing (N64) disassembly.   make help
VERSION  ?= us_v77
VERSIONS := us_v77 pal_v77 jpn_v79 us_v80 pal_v80
ifeq ($(filter $(VERSION),$(VERSIONS)),)
$(error VERSION must be one of: $(VERSIONS))
endif

CROSS   ?= mips-linux-gnu-
AS      := $(CROSS)as
LD      := $(CROSS)ld
OBJCOPY := $(CROSS)objcopy
VENV    ?= .venv
PYTHON  := $(VENV)/bin/python

ASFLAGS := -EB -mips3 -mabi=32 -march=vr4300 -mtune=vr4300 -G0 -Iinclude -I.

BUILD := build/$(VERSION)
ROM   := $(BUILD)/$(VERSION).z64
ELF   := $(BUILD)/$(VERSION).elf
LDS   := linker/$(VERSION).ld
STAMP := $(BUILD)/.split

# The RSP programs and the boot code are linked from the binary files; their listings are for reading.
ASM_O := $(patsubst %.s,$(BUILD)/%.o,$(shell find asm/$(VERSION) -name '*.s' -not -path '*/rsp/*' -not -path '*/boot/*' 2>/dev/null))
BIN_O := $(patsubst %.bin,$(BUILD)/%.o,$(shell find assets/$(VERSION) -maxdepth 1 -name '*.bin' 2>/dev/null))

.PHONY: all help setup roms split build check check-all assets demo-assets early-rom progress docs test clean

all: check

help:
	@echo "make setup                 create the python venv and import ROMs from baseroms/"
	@echo "make [check] VERSION=...   disassemble, reassemble and compare with the original ROM"
	@echo "make check-all             the same for every version"
	@echo "make assets VERSION=...    extract graphics, text, models and audio to assets/<version>/"
	@echo "make demo-assets DEMO=...  extract the leftovers in the Star Fox Adventures demo (disc image or folder)"
	@echo "make early-rom DEMO=...    your ROM with the older graphics and menu text of that demo"
	@echo "make progress              recompute the progress tracker (needs all five ROMs)"
	@echo "make clean                 delete generated files (never touches baseroms/)"
	@echo "versions: $(VERSIONS)"

setup: $(PYTHON) roms

$(PYTHON): requirements.txt
	python3 -m venv $(VENV)
	$(VENV)/bin/pip install -q -r requirements.txt
	@touch $@

roms:
	python3 tools/import_rom.py

$(STAMP): config/$(VERSION).yaml $(wildcard symbols/$(VERSION)/*.txt) tools/rsp.py baseroms/$(VERSION).z64 | $(PYTHON)
	@mkdir -p linker
	rm -rf asm/$(VERSION) $(BUILD)
	$(PYTHON) -m splat split config/$(VERSION).yaml > linker/$(VERSION).log 2>&1 || { tail -40 linker/$(VERSION).log; exit 1; }
	$(PYTHON) tools/rsp.py $(VERSION)
	@mkdir -p $(@D) && touch $@

config/%.yaml: tools/versions.py tools/gen_config.py $(wildcard config/*.splits) $(wildcard symbols/*/*.txt)
	python3 tools/gen_config.py

split: $(STAMP)

# The file lists above are only valid after splitting, so building is a sub-make.
build: $(STAMP)
	@$(MAKE) --no-print-directory $(ROM) VERSION=$(VERSION)

check: build
	@python3 tools/compare.py $(VERSION)

# Independent per version: "make -j4 check-all" runs them side by side.
check-all: $(addprefix check-,$(VERSIONS))
check-%:
	@$(MAKE) --no-print-directory check VERSION=$*

$(BUILD)/%.o: %.s
	@mkdir -p $(@D)
	@$(AS) $(ASFLAGS) -o $@ $<

$(BUILD)/%.o: %.bin
	@mkdir -p $(@D)
	@$(LD) -r -b binary -EB -m elf32btsmip -o $@ $<

$(ELF): $(ASM_O) $(BIN_O) $(LDS)
	@$(LD) -EB -T $(LDS) -T symbols/hardware.ld -T linker/$(VERSION).undefined_funcs.txt -T linker/$(VERSION).undefined_syms.txt \
		--no-check-sections --accept-unknown-input-arch -Map $(BUILD)/$(VERSION).map -o $@

$(ROM): $(ELF)
	@$(OBJCOPY) -O binary --gap-fill=0xFF $< $@

assets: $(PYTHON)
	$(PYTHON) tools/assets.py extract $(VERSION)
	$(PYTHON) tools/models.py extract $(VERSION)
	$(PYTHON) tools/audio.py extract $(VERSION)

demo-assets:
	@test -n "$(DEMO)" || { echo "usage: make demo-assets DEMO=<disc image or folder>"; exit 1; }
	python3 tools/star_fox_demo.py "$(DEMO)" --version $(VERSION)

early-rom:
	@test -n "$(DEMO)" || { echo "usage: make early-rom DEMO=<disc image or folder>"; exit 1; }
	python3 tools/early_rom.py "$(DEMO)" --version $(VERSION)

progress: check-all
	@python3 tools/progress.py

test: $(PYTHON)
	$(PYTHON) -m unittest discover -s tests

clean:
	rm -rf asm assets build linker .splat_cache
