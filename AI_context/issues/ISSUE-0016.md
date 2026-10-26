---
id: ISSUE-0016
title: "rigel_keyboard_inject() has no queue and no handshake"
status: open
priority: medium
type: bug
owner: unassigned
created_at: 2026-10-26
updated_at: 2026-10-26
tags:
  - keyboard
  - cia
  - input
  - host-integration
related_files:
  - include/rigel/rigel_keyboard.h
  - src/core/rigel_cia_api.c
  - src/cia/cia_serial.c
---

## What

`rigel_keyboard_inject()` encodes the key and calls `cia_receive_sdr()` at
once. There is no model of the keyboard's microcontroller:

- two injections before the program reads CIA-A `SDR` overwrite each other,
  so a fast key-down/key-up pair, or two keys from one host event batch,
  lose the first byte;
- the keyboard never waits for the computer's acknowledge (the `SPMODE`
  pulse on CIA-A `CRA`), never retries, and never sends the
  lost-sync / power-up sequences;
- the byte appears instantly instead of after the ~8 bit times of serial
  transfer.

A real keyboard holds the next byte until the previous one is acknowledged,
or resynchronises after about 143 ms without one. Programs that read the
keyboard themselves (games, demos, AmigaOS's `keyboard.device`) rely on
that.

## Impact

Every host has to queue and pace key events itself. The AROS m68kemu
bridge queues them and injects at most one per frame, which avoids loss for
human typing but is not the hardware protocol, and it cannot see the
acknowledge without shadowing CIA register writes, which [[ISSUE-0009]]
argues hosts should not do.

## What would fix it

Own the keyboard side of the protocol in Rigel, where the CIA state lives:

- a small event queue behind `rigel_keyboard_inject()`;
- deliver the next byte when the previous one has been acknowledged
  (`SPMODE` output pulse observed on CIA-A), or after the resync timeout;
- optionally model the serial transfer time and the reset/sync codes.

A test injecting several keys back to back and reading them through a
handshaking 68k-style handler would pin it.

## Notes

`docs/pending.md` already lists "CIA-B keyboard ACK (SPMODE toggle)
unverified" for the harness; this is the same gap seen from a host.
