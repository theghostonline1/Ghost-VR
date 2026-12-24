# TGOVR payload (needs the PS5 payload SDK: https://github.com/ps5-payload-dev/sdk)
ifdef PS5_PAYLOAD_SDK
    include $(PS5_PAYLOAD_SDK)/toolchain/prospero.mk
else
    $(error PS5_PAYLOAD_SDK is undefined)
endif
CFLAGS := -O2 -Wall -I../../core
SRCS := main.c pt.c prepare.c live_elf.c selfpager.c fself.c rdna2gcn.c eboot_keep.c kernel_end.c crash_look.c tile_ends.c sensors.c
HDRS := sensors.h standin_srv.c ../../core/standin.h ../../core/perf.h ../../core/vrmenu.h ../../core/vrset.h ../../core/unity_learn.h pt.h prepare.h live_elf.h eboot_keep.h kernel_end.h crash_look.h tile_ends.h selfpager.h fself.h rdna2gcn.h rdna2gcn_tables.h ../../core/engine_scan.h ../../core/fw/firmware.h

tgovr.elf: $(SRCS) $(HDRS) ../agent/build/agent.elf
	$(CC) $(CFLAGS) -o $@ $(SRCS) -lkernel_sys -lpthread

../agent/build/agent.elf: FORCE
	$(MAKE) -C ../agent

FORCE:

clean:
	rm -f tgovr.elf
