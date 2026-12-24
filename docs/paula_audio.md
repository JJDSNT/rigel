# Paula audio

`src/chipset/paula/audio.c` implements the audio state machine of the *Amiga
Hardware Reference Manual*, chapter 5, "The Audio State Machine" and figure 5-8,
and uses the names of its signals and states.

## What the hardware does, and where it matters

| Behaviour | Source |
| --- | --- |
| Turning DMA on fetches one word from wherever the pointer had stopped and discards it. The pointer then goes to `AUDxLC`, and `AUDxINT` is raised. The block's own first word comes with the next request | Manual, states 001 and 101 |
| `AUDxLC` and `AUDxLEN` are read again with the last word of a block. `AUDxINT` follows when that word starts to play, so the handler has a whole block's time to queue the next one | Manual, `lenfin`, `intreq2` |
| A channel that is playing looks at `DMACON` between words only. Turned off, it stops after a word if `AUDxINT` is pending; a shorter off and on pulse is not noticed | Manual, exits of state 011 |
| `AUDxDAT` written with DMA off plays that word, with an interrupt for each word | Manual, 000 to 010 |
| Requests go to Agnus once a line, and one already sent is served even if DMA was turned off since | Manual (once a line); Copperline and vAmigaTS (served) |
| Period, length and volume: 0 is 65536 periods or words; volume bit 6 is 64 | Manual |
| Attached channels write the next channel's volume or period and are not heard | Manual, `AUDxAV`, `AUDxAP` |
| Channels 0 and 3 go left, 1 and 2 right | Amiberry, Copperline |

The transitions were compared with those of Amiberry (`79055ec4e0`) and Copperline
(`a14e9ee258`). Their code was read, not copied: both are under the GPL.

Where the sources differ, or are silent:

- **Volume.** The manual shows the volume being latched only when output starts.
  Amiberry latches it with every byte and Copperline with every word. Rigel does it
  with every byte, and at once in a channel that is stopped.
- **`DMACON` off and on.** vAmiga stops a playing channel at once; Copperline cites a
  demo that needs the manual's behaviour. Rigel follows the manual.
- Rigel has no adjustment for processors faster than the program expects, as Amiberry
  does. A player whose delay after turning DMA off is a counted loop may miss notes.

Not modelled: the one colour clock delay of `AUDxINT`, volume by pulse width, and the
fixed low-pass filter of some Amiga models.

## Time

The slot scheduler counts colour clocks; the channels catch up whenever something can
see or change them. Results do not depend on the size of the steps, and both test
programs check that.

## Output

`rigel_get_audio_sample()` is the level at this instant. Two channels at full volume are
full scale. Before, one was, and two were clipped.

The stream (`rigel_audio_set_rate()`, `rigel_audio_read()`) averages that level exactly
over quarters of a sample and low-passes the result, in integers. For a 7151 Hz square
wave at 48 kHz, what folds back is below -98 dB, except beside 192 kHz, where it reaches
-50 dB. The gain leaves room for the filter's overshoot, so the loudest signal is not
clipped; that costs 3.6 dB. The queue holds 8192 frames and drops the oldest.

The filter that programs switch with the power LED is second order, 3090 Hz with a Q of
0.66: nominal values, not measured on an Amiga. The manual gives a response that falls
gradually from about 4 kHz, with little to be heard above 7 kHz.
