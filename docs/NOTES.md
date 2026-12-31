# SAM9407 on a real EWS64S: measured facts

Everything below was measured on one EWS64S (firmware v2.51, 34 MB RAM) unless marked "data sheet". The data sheet is the TerraTec/Dream SAM9407 API reference (not part of this repository).

## Ports and status

* Base port of the synthesizer on the EWS64S: **320h** (330h is the second MPU-401, MIDI-2).
* `base+0` DATA (byte), `base+1` CONTROL (write) / STATUS (read), `base+2/3` DATA16 (word access only; use `rep outsw/insw`).
* Status: bit 7 TE = 0 means an answer byte is pending, bit 6 RF = 0 means ready to accept a byte; bits 5-4 are the ID of the pending answer.
* `3Fh` (UART mode) answers `FEh`. Every general control sends an ack byte that must be drained, otherwise the next command breaks.
  After an `ABh` answer the card stays locked until the init tool runs again.

## Memory

* Addresses are **word** addresses (16 bit). 34 MB = 0x1100000 words. A bank is 256K words (bank = address >> 18).
* The free region used by the player starts at word address 0x100000 (bank 4). `GET_MMT` (03h) answers five bytes; the first is not part of the address.
* `WRT_MEM` (01h) / `RD_MEM` (02h): 4 address bytes (LSB first) + a word count, ack `ACh`, then the data through the DATA16 port.
  A transfer must not cross a 64K-word page.

## Static wave voices

* Commands (no ack): `52h` OPEN, `53h` CLOSE, `54h` START, `55h` STOP, `56h` VOL, `57h` MAIN (right, left), `58h` PITCH (word), `59h` AUX, `5Ah` FILT, `5Bh` MEM, `5Ch` GET_POS.
* `STOP`/`CLOSE` reset all parameters: send MEM, VOL, MAIN, AUX, PITCH again before START.
* **Base rate: pitch 400h = 44.1 kHz** (the data sheet says 37.5 kHz). Pitch is linear (800h plays at 88.3 kHz). Pitch is a 16 bit word.
* Every voice needs a loop. One-shot samples: eight zero samples behind the sample, loop on them.
* `GET_POS` answers **five** bytes: bank, offset low/mid/high, ack `00`.
* VOL and MAIN are linear, 0-FFh each.
* Samples larger than one bank need a **cross-bank voice** (bit 7 of the voice number at OPEN, data sheet); it uses two internal voices and only plays forward loops.
* **At most 55 voices** play at the same time on this card, also with the record path and audio input muted (the 56th START times out and the card must be re-initialised). The data sheet and the Vogons wiki speak of 34 voices with all features on and up to 64 without; the cause of the gap to 64 is unknown.
* Effect configuration commands (reverb, chorus, equalizer, surround, ...) sent at run time leave the output silent. Switch the effects off in the init file instead.

## Tools

* The `research/` directory holds the first 16-bit assembler tools in the order they were written (detection, memory map, write/read test, a tone, a chord, a mini MOD player, the voice-count test).
