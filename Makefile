# DOS player for the Terratec EWS64S (Dream SAM9407). Cross build with DJGPP on Linux.
#   make                  -> build/NGDREAM.EXE, SAMCAL.EXE, SAMRAW.EXE
#   make mock             -> native test build with a fake card (see tools/mock)
# DJGPP: https://github.com/andrewwutw/build-djgpp (set DJGPP_CC if it is not in PATH)
DJGPP_CC ?= i586-pc-msdosdjgpp-gcc
CFLAGS   ?= -O2 -march=k6 -w -Icore
CORE      = core/it_load.c core/it_unpack.c core/it_replay.c core/period.c core/replay.c core/xm_replay.c core/mod_load.c core/s3m_load.c core/xm_load.c core/s669_load.c core/stm_load.c core/ptm_load.c core/mtm_load.c core/far_load.c core/ult_load.c core/sfx_load.c core/dsm_load.c core/amf_load.c core/psm_load.c core/asylum_load.c core/dbm_load.c core/mdl_load.c core/opl/opl3.c core/tfmx_load.c core/tfmx_replay.c src/xadapt.c
SAM       = src/sam9407.c

all: build/PORTSCAN.EXE build/GFXDEMO.EXE build/NGDREAM.EXE build/SAMCAL.EXE build/SAMRAW.EXE build/TFTEST.EXE build/TFUP.EXE build/GLIDETST.EXE build/GLIDEINI.EXE

GFX       = src/gfx_glide.c src/ews3d.c src/le.c src/flat.c src/flat_thunk.S

build/NGDREAM.EXE: src/itplay.c src/stubs.c src/gfx.h $(SAM) $(CORE) $(GFX) | build
	$(DJGPP_CC) $(CFLAGS) -o $@ src/itplay.c src/stubs.c $(SAM) $(CORE) $(GFX) -lm
build/TFTEST.EXE: src/tftest.c $(SAM) | build
	$(DJGPP_CC) $(CFLAGS) -o $@ src/tftest.c $(SAM) -lm
build/TFUP.EXE: src/tfup.c $(SAM) | build
	$(DJGPP_CC) $(CFLAGS) -o $@ src/tfup.c $(SAM) -lm

build/SAMCAL.EXE: src/samcal.c $(SAM) | build
	$(DJGPP_CC) $(CFLAGS) -o $@ src/samcal.c $(SAM)
build/SAMRAW.EXE: src/samraw.c $(SAM) | build
	$(DJGPP_CC) $(CFLAGS) -o $@ src/samraw.c $(SAM)
build/GLIDETST.EXE: src/glidetest.c src/le.c | build
	$(DJGPP_CC) $(CFLAGS) -o $@ src/glidetest.c src/le.c
build/GLIDEINI.EXE: src/glideini.c src/le.c src/flat.c src/flat_thunk.S | build
	$(DJGPP_CC) $(CFLAGS) -o $@ src/glideini.c src/le.c src/flat.c src/flat_thunk.S
build/GFXDEMO.EXE: src/gfxdemo.c src/gfx.h $(GFX) | build
	$(DJGPP_CC) $(CFLAGS) -o $@ src/gfxdemo.c $(GFX) -lm
build/PORTSCAN.EXE: src/portscan.c | build
	$(DJGPP_CC) $(CFLAGS) -o $@ src/portscan.c
# display test in DOSBox: a card that does nothing (run with port 0)
build/ITPNULL.EXE: src/itplay.c src/stubs.c src/samnull.c src/gfx.h $(CORE) $(GFX) | build
	$(DJGPP_CC) $(CFLAGS) -o $@ src/itplay.c src/stubs.c src/samnull.c $(CORE) $(GFX) -lm
build:
	mkdir -p build

# native build against a fake card: checks every card command (addresses, parameters, start order) without hardware
mock: | build
	gcc -O1 -g -w -DMAXTICKS=3000 -Itools/mock -Isrc -Icore -o build/itplay_mock src/itplay.c tools/mock/mocksam.c src/stubs.c $(CORE) -lm
	@echo "run: MOCKKEYS=q build/itplay_mock file.it 320 55 0.5"

clean:
	rm -rf build
sim: | build
	gcc -O1 -g -w -DSIMCARD -DMAXTICKS=1500 -Itools/mock -Isrc -Icore -o build/itplay_sim src/itplay.c tools/mock/simsam.c src/stubs.c $(CORE) -lm
	@echo "run: MOCKKEYS=q SIMWAV=out.wav [TFSUB=n] [SIMJITTER=40] build/itplay_sim file.tfx nocard 55 0.5   (a simulated card that really plays; compare out.wav with ngPlayer)"

.PHONY: all mock sim clean
