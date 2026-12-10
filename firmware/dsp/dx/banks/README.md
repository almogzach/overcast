# Built-in DX7 banks

32-voice DX7 bulk dumps (`.syx`, 4104 bytes each). `poly4/tools/gen_dx_banks.py`
turns them into `poly4/dsp/dx/dx_banks.cc`; `poly4/test/headroom_test.cc
--calibrate-dx` measures every voice and writes its level to
`poly4/dsp/dx/dx_voice_trim.inc` (run it again after changing a bank).

| # | File | Contents |
|---|------|----------|
| 1 | `plaits_1_bass_synth.syx` | Mutable Instruments Plaits bank 1: bass and synth |
| 2 | `plaits_2_keys_percussion.syx` | Plaits bank 2: keys and percussion |
| 3 | `plaits_3_organ_pads_strings.syx` | Plaits bank 3: organ, pads, strings and brass |
| 4 | `overcast_4_flutes_strings_harps.syx` | Overcast: flutes, pipes, strings and harps (v1.0) |

Banks 1 to 3 are Plaits' 6-operator banks (MIT License, Copyright 2021 Emilie
Gillet), unchanged.

## Bank 4: flutes, pipes, strings and harps

Chord-friendly voices only: harmonic (in tune at every pitch, no fixed-pitch
carriers), no drums or bells, sustained or ringing. Grouped by family, dark to
bright within each group, so TIMBRE sweeps flutes, pipes, strings, cellos,
then harps. Voices that duplicate one of banks 1 to 3 were left out.

Sources: Yamaha factory voices (DX7 ROM cartridges, VRC-102/103/109
cartridges, DX7II VRC-1001/1002, DX7S internal), and two widely shared harps
(DBL HARP, HARP STRUM), from the Yamaha DX7 patch library collection
(github.com/visualizersdotnl/Yamaha-DX7-patch-library). Values past the DX7's
ranges were clamped, and every voice renamed.

| Voice | Name | Source |
|------:|------|--------|
| 1 | BASS FLUTE | VRC-102 A #7 |
| 2 | ALTO FLUTE | VRC-102 A #6 |
| 3 | SOFT FLUTE | VRC-102 A #4 (factory slot 4) |
| 4 | FLUTE 1 | DX7 ROM1A #24 |
| 5 | FLUTE 2 | VRC-102 A #3 |
| 6 | WIND FLUTE | VRC-109 B #3 |
| 7 | HOLE FLUTE | VRC-109 B #2 |
| 8 | ANDESFLUTE | VRC-109 B #1 |
| 9 | PAN FLUTE | DX7 ROM4A #6 |
| 10 | BAMBOO FL. | VRC-102 B #16 |
| 11 | T.RECORDER | VRC-102 B #13 |
| 12 | RECORDER | VRC-102 B #12 |
| 13 | OCARINA | VRC-102 B #14 |
| 14 | CALLIOPE | DX7 ROM1B #20 |
| 15 | PIPE ORGAN | DX7S internal B #22 |
| 16 | PUFF PIPES | DX7S internal B #24 |
| 17 | PIPE ORG 3 | VRC-103 B #30 |
| 18 | PIPES 2 | DX7 ROM1B #17 |
| 19 | PIPES 4 | DX7 ROM1B #19 |
| 20 | SOFT STRGS | VRC-109 B #18 |
| 21 | STRINGS | VRC-109 B #19 |
| 22 | LOW STRGS | VRC-109 B #22 |
| 23 | ANALOG STR | VRC-109 B #20 |
| 24 | VIOLAS | DX7 ROM4A #15 |
| 25 | CELLO 1 | VRC-103 A #5 |
| 26 | CELLO 2 | DX7II VRC-1002 B (33-64) #4 |
| 27 | CELLO 3 | DX7II VRC-1002 B (33-64) #5 |
| 28 | HARP FLUTE | DX7 ROM2B #17 |
| 29 | DBL HARP | dx7-patches HARP1.SYX #4 |
| 30 | HARP | DX7II VRC-1001 B (33-64) #10 |
| 31 | HARP 3 | DX7 ROM1B #29 |
| 32 | HARP STRUM | Plucked/Harp harp_2.syx |

All 32 measured on the module's code path: within 3.5 dB of each other
(chords held at C3, effects on), clean (over 56 dB signal-to-distortion,
`poly4/test/headroom_test.cc`), no DC.
