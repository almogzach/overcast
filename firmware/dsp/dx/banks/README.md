# Built-in DX7 banks

32-voice DX7 bulk dumps (`.syx`, 4104 bytes each). `poly4/tools/gen_dx_banks.py`
turns them into `poly4/dsp/dx/dx_banks.cc`. Voice levels are in
`poly4/dsp/dx/dx_voice_trim.inc`: `poly4/test/headroom_test.cc --calibrate-dx`
sets every voice, then `poly4/tools/fine_tune_dx_levels.py` fine-tunes the banks
that factory slots use on the real module path. Run both after changing a bank.

| # | File | Contents | Factory slot |
|---|------|----------|--------------|
| 1 | `plaits_1_bass_synth.syx` | Mutable Instruments Plaits bank 1: bass and synth | |
| 2 | `plaits_2_keys_percussion.syx` | Plaits bank 2: keys, then mallets and drums | |
| 3 | `plaits_3_organ_pads_strings.syx` | Plaits bank 3: organ, pads, strings and brass | |
| 4 | `overcast_4_orchestra.syx` | Overcast: cellos, strings, horns and brass | 3 |
| 5 | `overcast_5_keys.syx` | Overcast: Plaits bank 2's keys, then electric pianos | 4 |

Banks 1 to 3 are Plaits' 6-operator banks (MIT License, Copyright 2021 Emilie
Gillet), unchanged. Banks 4 and 5 are Yamaha factory voices (DX7 ROM and VRC
cartridges, DX5, DX7II, DX7S) from the Yamaha DX7 patch library collection
(github.com/visualizersdotnl/Yamaha-DX7-patch-library), plus Plaits voices
where noted (byte for byte). Values past the DX7's ranges were clamped, and
Yamaha voices renamed. Every voice was measured before it went in: in tune at
every pitch, no noise (the noisy Plaits strings STRINGS C, FULL STRIN and
SYN-ORCH were left out), even across C2 to C5, and no near-duplicates.

On the module path (chords at C2, C3 and C4, TRIG held, effects on) bank 4's
voices are within 1.5 dB of each other and bank 5's within 3.5 dB; peaks stay
2 dB under the master limiter; every voice is clean (over 55 dB
signal-to-distortion, `headroom_test`).

v1.0 beta 6 had a flutes, pipes, strings and harps bank in slot 4; Zach found
it percussive, and beta 7 replaced it.

## Bank 4: orchestra (slot 3; factory voice STRINGS 2)

Cellos and basses, strings, horns, brass; dark to bright within each group.

| Voice | Name | Source |
|------:|------|--------|
| 1 | CELLO 1 | VRC-103 A #5 |
| 2 | CONTRABASS | VRC-103 A #7 |
| 3 | BOWED BS 2 | VRC-107 B #23 |
| 4 | CELLO 2 | DX7II VRC-1002 B (33-64) #4 |
| 5 | BOWED BASS | DX7S internal A #16 |
| 6 | VIOLAS | DX7 ROM4A #15 |
| 7 | CELLO 3 | DX7II VRC-1002 B (33-64) #5 |
| 8 | SOFT STRGS | VRC-109 B #18 |
| 9 | WARM STRGS | VRC-109 B #19 |
| 10 | QUARTET | VRC-109 B #16 |
| 11 | STRINGS 1 | DX7 ROM1A #4 |
| 12 | STRINGS 2 | Plaits bank 3 #26 |
| 13 | ANALOG STR | VRC-109 B #20 |
| 14 | STRG ENS | DX7 ROM4A #14 |
| 15 | VIOLINS | VRC-103 A #2 |
| 16 | VIOLINS 2 | VRC-103 A #4 |
| 17 | HORN 1 | VRC-102 A #22 |
| 18 | HORN 2 | VRC-102 A #23 |
| 19 | FR HORNS | DX5 A1 #1 |
| 20 | HORN 3 | VRC-102 A #24 |
| 21 | HORN 4 | DX7II VRC-1002 A (1-32) #28 |
| 22 | HORN ENS | VRC-102 B #28 |
| 23 | FLUGELHORN | VRC-102 B #5 |
| 24 | MELLOWHORN | DX7S internal A #1 |
| 25 | SOFT BRASS | VRC-109 B #9 |
| 26 | BRASS 1 | Plaits bank 3 #30 |
| 27 | TROMBONE 2 | VRC-102 B #7 |
| 28 | BRASS 2 | DX7II VRC-1002 A (1-32) #2 |
| 29 | TROMBONE 1 | VRC-102 B #6 |
| 30 | BR TRUMPET | Plaits bank 3 #32 |
| 31 | ORCHESTRA | DX7 ROM1A #7 |
| 32 | BRASS 6 BC | Plaits bank 3 #31 |

## Bank 5: keys (slot 4; factory voice E.PIANO 1)

Voices 1 to 16 are Plaits bank 2's (the slot 4 sounds of betas 1 to 5); its
second half (mallets, bells, drums) is replaced by classic DX7 electric
pianos.

| Voice | Name | Source |
|------:|------|--------|
| 1 | E.PIANO 1 | Plaits bank 2 #1 |
| 2 | FENDER 1 | Plaits bank 2 #2 |
| 3 | WINTRHODES | Plaits bank 2 #3 |
| 4 | RS-EP C | Plaits bank 2 #4 |
| 5 | *Mark III | Plaits bank 2 #5 |
| 6 | CLAV-E.PNO | Plaits bank 2 #6 |
| 7 | SYN-CLAV | Plaits bank 2 #7 |
| 8 | CLAVINET | Plaits bank 2 #8 |
| 9 | PIANO   5 | Plaits bank 2 #9 |
| 10 | GRD PIANO1 | Plaits bank 2 #10 |
| 11 | STEINWAY | Plaits bank 2 #11 |
| 12 | GUIT ACOUS | Plaits bank 2 #12 |
| 13 | SITAR | Plaits bank 2 #13 |
| 14 | KOTO | Plaits bank 2 #14 |
| 15 | HARPSICH 1 | Plaits bank 2 #15 |
| 16 | CLAV    3 | Plaits bank 2 #16 |
| 17 | E.PIANO 3 | DX7 ROM1B #4 |
| 18 | KNOCK ROAD | DX7S internal B #3 |
| 19 | E.PIANO 2 | DX7 ROM1B #3 |
| 20 | POP EP | VRC-107 A #6 |
| 21 | E.GRAND 2 | DX7 ROM3B #3 |
| 22 | BRR EP | VRC-107 A #7 |
| 23 | VIC RHODES | VRC-110 A #4 |
| 24 | SOFT EP | VRC-111 B #3 |
| 25 | DX5 EP | DX5 A1 #22 |
| 26 | KC EP | VRC-110 A #13 |
| 27 | PIANO-CP | VRC-101 A #6 |
| 28 | HARD ROADS | DX7S internal B #5 |
| 29 | RUBBA ROAD | DX7S internal B #4 |
| 30 | HARD TINES | VRC-108 A #25 |
| 31 | DX-CP | VRC-109 A #2 |
| 32 | EP+STRINGS | VRC-110 A #3 |
