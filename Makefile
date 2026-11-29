# karabas-audius: TS-Conf .spg (SDCC 4.2, sdasz80) + host tests.
#   make            build/audius.spg
#   make test       host tests (seconds)
#   make emu        build/emu.png: the spg in unreal-ng TS-Conf + VDAC2, headless (emu-shot)
SDCC    ?= sdcc
SDAS    ?= sdasz80
PY      ?= python3 -I
HOSTCC  ?= gcc
VERSION := $(shell cat VERSION)
CFLAGS  := -mz80 --std-sdcc11 --opt-code-size -Isrc -DAPP_VERSION=\"$(VERSION)\"
LDFLAGS := -mz80 --no-std-crt0 --code-loc 0x0100 --data-loc 0x2000 -Wl-b_BANK1=0x14000

# Memory map in src/bank.h: common code in window 0, banks of 32 KB at #4000-#BFFF.
COMMON  := main.c ft.c fmt.c
BANK1   := kbd.c kbd_hw.c
SRCS    := $(COMMON) $(BANK1)
OBJS    := $(addprefix build/,$(SRCS:.c=.rel))
$(addprefix build/,$(BANK1:.c=.rel)): BANKFLAGS = --codeseg BANK1 --constseg BANK1
HOST_TESTS := kbd fmt
EMU_SD  ?= $(HOME)/.local/share/emu-shot/tsconf-sd.img

all: build/audius.spg

build:
	mkdir -p build

build/crt0.rel: src/crt0.s | build
	$(SDAS) -plosgff -o $@ $<

build/%.rel: src/%.c src/*.h Makefile VERSION | build
	$(SDCC) $(CFLAGS) $(BANKFLAGS) -c $< -o $@

build/audius.ihx: build/crt0.rel $(OBJS)
	$(SDCC) $(LDFLAGS) $^ -o $@

build/pages.stamp: build/audius.ihx tools/ihxsplit.py
	$(PY) tools/ihxsplit.py $< build/audius.map build/pages
	touch $@

# every page image of build/pages is a block at #C000 of its page; the code starts at #C000 of #20
# + the test JPEG of the skeleton in page #24 (2 bytes of length first; src/main.c)
build/audius.spg: VERSION build/pages.stamp build/testjpg.bin tools/mkspg.py
	$(PY) tools/mkspg.py $@ --page 0x20 --desc "karabas-audius $(VERSION)" \
	  $$(for f in build/pages/page*.bin; do p=$${f##*/page}; echo --block 0x$${p%.bin}:$$f; done) \
	  --block 0x24:build/testjpg.bin

build/testjpg.bin: res/test.jpg | build
	$(PY) -c "import sys,struct; d=open(sys.argv[1],'rb').read(); open(sys.argv[2],'wb').write(struct.pack('<H',len(d))+d)" $< $@

# res/test.jpg is committed; `make testjpg` draws it again (Pillow)
testjpg:
	$(PY) tools/mktestjpg.py res/test.jpg

test: | build
	@for t in $(HOST_TESTS); do $(HOSTCC) -std=c11 -Wall -Wextra -O1 -o build/test_$$t tests/host/test_$$t.c src/$$t.c \
	  && ./build/test_$$t || exit 1; done
	$(PY) -m unittest discover -s tests -p 'test_*.py'

emu: build/audius.spg
	emu-shot unreal --machine TSL-VDAC2 --sd $(EMU_SD) --file build/audius.spg wait:6 shot:build/emu.png

clean:
	rm -rf build

.PHONY: all test emu testjpg clean
