# ngDream (repo ngplayer-dos)

**ngDream** is a tracker player for **DOS** (Impulse Tracker `.IT` so far; MOD, S3M and XM are planned) that mixes in **hardware on the Terratec EWS64S** (Dream SAM9407 chip).
The module logic (patterns, effects, envelopes, NNA, filters) is the [ngPlayer](https://github.com/DarkVamp76/ngplayer) IT engine; instead of mixing in software,
it drives the card's wave voices. The CPU of the test machine is a 400 MHz AMD K6-3.

Status: runs on a real EWS64S, sounds good (tested with 64-channel modules, stereo samples, samples larger than one memory bank).

## Features

* up to 55 card voices (see [docs/NOTES.md](docs/NOTES.md)), voice stealing by loudness, NNA background voices take over the card voice of their channel
* samples are uploaded once as 16 bit to the card RAM (8 bit is expanded, stereo samples use two voices, samples over 256K words use cross-bank voices)
* file browser, per-channel volume bars with panning, order skipping with the cursor keys

## Keys

| | browser | player |
|-|-|-|
| Up/Down, PgUp/PgDn, Home/End | move | |
| Enter | play / open directory | |
| Backspace | parent directory | |
| Tab | next drive | |
| Left / Right | | previous / next order |
| + / - | | gain |
| Esc | quit | back to the browser |

## Usage

```
NGDREAM <port>                      e.g. NGDREAM 320: the browser, the card at that port
NGDREAM                             looks for the card itself (ports 300h..340h, read only)
NGDREAM [file | -] [port] [voices=55] [gain=0.5] [text | glide[=path]]
```

`port` is the SAM9407 base port in hex (320 on the EWS64S; 330 is the second MPU-401). The port alone is enough: voices, gain and the screen mode have defaults, and the setup (key `S`) keeps the rest. Port `0` or no port means the same: search the card. `nocard` in place of the port skips all card access (UI test, e.g. in DOSBox with the null-card build).
`gain` scales every voice; lower it if the hardware mix clips.

The card must be initialised by the TerraTec init tool first, with **all effects off** (reverb, chorus, echo, equalizer, surround), e.g. through a `.TTM` file:

```
c:\ews64s\64sinit.exe F V M C:\NET\DOSMOD.TTM
```

Sending effect-configuration commands at runtime silences the card's output until the next init, so the player does not do that.
A 32-bit DOS extender is needed: put `CWSDPMI.EXE` ([delorie.com](http://www.delorie.com/djgpp/)) next to `NGDREAM.EXE`.

## Build

Cross build on Linux with [DJGPP](https://github.com/andrewwutw/build-djgpp):

```
make DJGPP_CC=/path/to/i586-pc-msdosdjgpp-gcc
make mock          # native build against a fake card that checks every card command
```

`SAMCAL.EXE` measures the real sample rate of the voices, `SAMRAW.EXE` dumps raw `GET_POS` answers.

## Layout

* `src/` the player (`itplay.c`), the card library (`sam9407.c/h`), measurement tools
* `core/` copy of the ngPlayer IT engine (GPL-3.0-or-later) with a small hardware-mixing interface (`itp_hw_*` in `it_replay.c`, declared in `it.h`)
* `tools/mock/` a fake card and shim headers for the native test build
* `research/` the early 16-bit assembler experiments (card detection, memory, voices, a mini MOD player)
* `docs/NOTES.md` what was measured on the real card

## License

GPL-3.0-or-later (see `LICENSE`).
