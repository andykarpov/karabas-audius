# karabas_audius: TS-Conf .spg (SDCC 4.2, sdasz80) + host tests.
#   make            build/release/karabas_audius.spg (verified FIFO recovery, no UART)
#   make test       host tests (seconds)
#   make emu        build/emu.png: the spg in unreal-ng TS-Conf + VDAC2, headless (emu-shot)
#   make emujson    the parser on the Z80 in unreal-ng: a JSON (JSON=file, default a synthetic one)
#                   in SPG pages instead of the ZiFi32 -> build/tj/emu.png
SDCC    ?= sdcc
SDAS    ?= sdasz80
PY      ?= python3 -I
HOSTCC  ?= gcc
ESP_TC  ?=
VERSION := $(shell cat VERSION)
B       ?= build
CFLAGS  := -mz80 --std-sdcc11 --opt-code-size -Isrc -DAPP_VERSION=\"$(VERSION)\" $(EXTRA)
LDFLAGS := -mz80 --no-std-crt0 --code-loc 0x0100 --data-loc 0x2000 -Wl-b_BANK1=0x14000 -Wl-b_BANK2=0x24000 -Wl-b_BANK3=0x34000

# Memory map in src/bank.h: common code in window 0, banks of 32 KB at #4000-#BFFF.
COMMON  := main.c ft.c fmt.c store.c
BANK1   := kbd.c kbd_hw.c ui.c font.c cp.c seek.c vis.c dlcache.c
BANK2   := zifi32.c net.c json.c audius.c hosts.c
BANK3   := sd.c config.c ini.c video.c fatfs/ff.c
SRCS    := $(COMMON) $(BANK1) $(BANK2) $(BANK3)
OBJS    := $(addprefix $(B)/,$(SRCS:.c=.rel))
$(addprefix $(B)/,$(BANK1:.c=.rel)): BANKFLAGS = --codeseg BANK1 --constseg BANK1
$(addprefix $(B)/,$(BANK2:.c=.rel)): BANKFLAGS = --codeseg BANK2 --constseg BANK2
$(addprefix $(B)/,$(BANK3:.c=.rel)): BANKFLAGS = --codeseg BANK3 --constseg BANK3
# the parser runs over every byte of a response: speed over size
$(B)/json.rel $(B)/audius.rel: BANKFLAGS += --opt-code-speed
HOST_TESTS := kbd fmt ini cp hosts seek vis dlcache
EMU_SD  ?= $(HOME)/.local/share/emu-shot/tsconf-sd.img

all:
	$(PY) tools/build.py --out $(B)/release $(if $(ESP_TC),--esp-bin "$(ESP_TC)")

$(B):
	mkdir -p $(B)

$(B)/crt0.rel: src/crt0.s | $(B)
	$(SDAS) -plosgff -o $@ $<

# the screens: UTF-8 strings -> the code page of the fonts
$(B)/ui.cp.c: src/ui.c tools/cpsrc.py tools/codepage.py | $(B)
	$(PY) tools/cpsrc.py $< $@

$(B)/ui.rel: $(B)/ui.cp.c src/*.h Makefile VERSION
	$(SDCC) $(CFLAGS) -Isrc $(BANKFLAGS) -c $< -o $@

$(B)/%.rel: src/%.c src/*.h src/fatfs/*.h Makefile VERSION | $(B)
	@mkdir -p $(dir $@)
	$(SDCC) $(CFLAGS) $(BANKFLAGS) -c $< -o $@

$(B)/jsrun.rel: src/jsrun.s | $(B)
	$(SDAS) -plosgff -o $@ $<

$(B)/audius.ihx: $(B)/crt0.rel $(B)/jsrun.rel $(OBJS)
	$(SDCC) $(LDFLAGS) $^ -o $@

$(B)/pages.stamp: $(B)/audius.ihx tools/ihxsplit.py
	$(PY) tools/ihxsplit.py $< $(B)/audius.map $(B)/pages
	touch $@

# every page image of $(B)/pages is a block at #C000 of its page; the code starts at #C000 of #20
# (+ $(B)/json/page*.bin of emujson)
$(B)/audius.spg: VERSION $(B)/pages.stamp tools/mkspg.py $(JSONSTAMP) $(B)/res.stamp
	$(PY) tools/mkspg.py $@ --page 0x20 --desc "karabas-audius $(VERSION)" \
	  $$(for f in $(B)/pages/page*.bin $(B)/res/page*.bin $(if $(JSONSTAMP),$(B)/json/page*.bin); do \
	     p=$${f##*/page}; echo --block 0x$${p%.bin}:$$f; done)

# the resources in their pages (src/main.c PG_*): the fonts (res/*.bin, `make fonts`)
$(B)/esp-asset/AUDIUS.ELF: esp-asset/asset.c esp-asset/elf_services.h esp-asset/tjpgd_rom.h esp-asset/module.ld tools/build_elf.py | $(B)
	$(PY) tools/build_elf.py --out $(B)/esp-asset $(if $(ESP_TC),--esp-bin "$(ESP_TC)")

$(B)/res.stamp: res/font14.bin res/font16.bin res/font20.bin res/font28.bin $(B)/esp-asset/AUDIUS.ELF tools/mkpages.py | $(B)
	rm -rf $(B)/res
	$(PY) tools/mkpages.py $(B)/res 50 $(B)/esp-asset/AUDIUS.ELF
	$(PY) tools/mkpages.py $(B)/res 80 res/font16.bin
	$(PY) tools/mkpages.py $(B)/res 84 res/font20.bin
	$(PY) tools/mkpages.py $(B)/res 89 res/font28.bin
	$(PY) tools/mkpages.py $(B)/res A1 res/font14.bin
	$(if $(COVERS),$(PY) tools/mkpages.py $(B)/res 70 $(word 1,$(COVERS)))
	$(if $(COVERS),$(PY) tools/mkpages.py $(B)/res 72 $(word 2,$(COVERS)))
	touch $@

NOTO   ?= /usr/share/fonts/truetype/noto/NotoSans-Regular.ttf
DEJAVU ?= /usr/share/fonts/truetype/dejavu/DejaVuSans.ttf
NOTOB  ?= /usr/share/fonts/truetype/noto/NotoSans-Bold.ttf
DEJAVUB ?= /usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf
fonts:
	$(PY) tools/mkfont.py res/font14.bin 14 $(NOTO) $(DEJAVU)
	$(PY) tools/mkfont.py res/font16.bin 16 $(NOTO) $(DEJAVU)
	$(PY) tools/mkfont.py res/font20.bin 20 $(NOTO) $(DEJAVU)
	$(PY) tools/mkfont.py res/font28.bin 28 $(NOTOB) $(DEJAVUB)
	$(PY) tools/mkcp.py > src/cp_table.h

test: | $(B)
	@for t in $(HOST_TESTS); do $(HOSTCC) -std=c11 -Wall -Wextra -O1 -o $(B)/test_$$t tests/host/test_$$t.c src/$$t.c \
	  && ./$(B)/test_$$t || exit 1; done
	$(HOSTCC) -std=c11 -Wall -Wextra -O1 -o $(B)/audius_dump tests/host/audius_dump.c src/audius.c src/json.c
	$(PY) -m unittest discover -s tests -p 'test_*.py'

emu: $(B)/audius.spg
	emu-shot unreal --machine TSL-VDAC2 --sd $(EMU_SD) --file $(B)/audius.spg wait:6 shot:$(B)/emu.png

JSON ?=
$(B)/json.stamp: tools/mkjsonpages.py tests/test_audius.py $(JSON) | $(B)
	$(PY) tools/mkjsonpages.py $(B)/json $(JSON)
	touch $@

# COVERS="c150.jpg c480.jpg": the covers of every track in emujson (pages #70, #72)
emujson:
	$(MAKE) B=build/tj EXTRA=-DTEST_JSON JSONSTAMP=build/tj/json.stamp JSON=$(JSON) COVERS="$(COVERS)" build/tj/audius.spg
	emu-shot unreal --machine TSL-VDAC2 --sd $(EMU_SD) --file build/tj/audius.spg wait:12 shot:build/tj/emu.png

clean:
	rm -rf build

.PHONY: all test emu emujson fonts clean
