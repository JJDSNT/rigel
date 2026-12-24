---
id: ISSUE-0019
title: "Serial port: lost bytes, no time per byte, and flags that do not follow INTREQ"
status: open
priority: medium
type: enhancement
owner: unassigned
created_at: 2026-12-24
updated_at: 2026-12-24
tags:
  - paula
  - serial
  - api
  - host-integration
related_files:
  - include/rigel/rigel_serial.h
  - src/chipset/paula/serial.c
  - src/chipset/paula/serial.h
---

## Why it matters

The serial port is enough for diagnostic output read after every step. A host that
reads it once per video frame, and any use that depends on rhythm, needs more. MIDI is
the clearest case: 31250 baud makes about 63 bytes per PAL frame.

Rigel needs no knowledge of MIDI for this. Everything below is ordinary Paula behaviour
or a generic stream.

## What was found

Measured with a small program on `144faf3`, PAL, SERPER 112 (10 bits of 113 colour
clocks: 1130 a byte), unless marked *read in the source*.

1. **Bytes are lost in silence.** The output holds 16 bytes. Of 300 sent, 80 arrived
   when read once per frame. `tx_overflow` is set internally and the API does not
   report it.
2. **Bytes have no time.** The host learns that a byte was sent, not when.
3. **A long step loses the remainder.** `serial_step()` sets the time left to zero when a
   byte ends, so the next one starts at the end of the step. With steps of 700 colour
   clocks a byte takes 1393 instead of 1130. Stepping after every instruction is right.
4. **The end of a byte is not a deadline.** A host that sleeps until the next event is
   not told about TBE. (*read in the source*)
5. **Reading SERDATR clears the received byte and RBF** (`$6955`, then `$2800`). The
   Hardware Reference Manual says that RBF mirrors INTREQ and is cleared there, so a
   program that reads the register twice fails.
6. **Not modelled:** nine-bit words (SERPER bit 15), break (ADKCON UARTBRK), and the time
   a received byte takes: an injected byte is there at once, and a second one overruns
   it. (*read in the source*)

## What a solution could look like

- A stream of `{time in colour clocks, 9-bit word}`, as the audio stream already has a
  place on the emulated clock, with a count of what was lost. The present functions can
  stay on top of it.
- Carry the remainder over when a byte ends within a step, and complete several bytes in
  one step if they fit.
- Add the end of the current byte to the deadline.
- RBF and OVRUN follow INTREQ. Check against the manual before changing it, and against
  the programs that work today.
- A queue for received bytes, delivered at the rate of SERPER.

## Done when

- 60 seconds at 31250 baud, read once per frame, arrive complete, with times that agree
  with SERPER at any step size.
- Reading SERDATR twice gives the same byte until RBF is cleared in INTREQ.
- The serial output of the existing timing test does not change.
