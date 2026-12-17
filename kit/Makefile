# make            the sample on a Mac or Linux PC, with the null headset
# make run        runs it: 90 frames, then hello_vr.ppm (what both eyes saw) and hello_vr.txt (its log)
# make ps5        src/ and the sample as objects and a library for a PS5 title: set PS5_PAYLOAD_SDK first
# SPDX-License-Identifier: GPL-3.0-or-later
CFLAGS ?= -O2 -Wall
KIT = src/psvr2.c src/xr_log.c src/gvr_stats.c
KIT_OBJECTS = $(KIT:src/%.c=out/ps5/%.o)
PS5 = $(PS5_PAYLOAD_SDK)/bin/prospero-clang -std=gnu11 -O2 -fPIC -ffunction-sections -fdata-sections -Isrc -DPS5XR_HOSTED=1

out/hello_vr: sample/hello_vr.c mac/psvr2_null.c mac/psvr2_null.h $(wildcard src/*.h)
	@mkdir -p out
	$(CC) -std=gnu11 $(CFLAGS) -D_GNU_SOURCE -Isrc -Imac -o $@ sample/hello_vr.c mac/psvr2_null.c -lm

run: out/hello_vr
	cd out && ./hello_vr && cat hello_vr.txt

ps5: out/ps5/libghostvrkit.a out/ps5/hello_vr.o

out/ps5/libghostvrkit.a: $(KIT_OBJECTS)
	rm -f $@
	$(PS5_PAYLOAD_SDK)/bin/prospero-ar rcs $@ $(KIT_OBJECTS)

out/ps5/%.o: src/%.c $(wildcard src/*.h)
	@mkdir -p out/ps5
	$(PS5) -c $< -o $@

out/ps5/hello_vr.o: sample/hello_vr.c $(wildcard src/*.h)
	@mkdir -p out/ps5
	$(PS5) -DHELLO_VR_NO_MAIN -c $< -o $@

clean:
	rm -rf out

.PHONY: run ps5 clean
