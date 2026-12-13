# Rain (working name) — generative firmware for Clouds

Replacement firmware for the original Mutable Instruments Clouds (18HP). A Marbles-style random generator plays four lanes of Overcast's sounds: Strings, Organ, Choir, FM, and the DX7 engine with its five banks. The output goes through Overcast's chorus, delay, plate reverb and master section. Clouds has no CV or gate outputs, so Rain plays its own sounds: random pulses and notes in a scale, clocked from TRIG or by an internal tempo.

It is a sibling of Overcast, on the `rain` branch of the same repository. It reuses Overcast's engines, effects, flash layout and tools unchanged.

## Flashing

Same as Overcast: hold FREEZE while powering on, then play `Rain v0.1-beta2 firmware.wav` into IN L.

- Calibration (sector 1) is shared with stock Clouds and Overcast.
- Overcast's saved sounds are not loaded. Rain starts from its factory sound, and its first save (FREEZE + LOAD) erases Overcast's save sector.
- To go back, flash Overcast's WAV.
- At power-up the lights fill **red**, then flash green. Overcast's fill is green, so you can tell which firmware is running.

## How it plays

- **Clock:** patch a clock into **TRIG**. Each pulse is a tick. With no clock for about two ticks (4 s at most), the internal tempo takes over (8th notes).
- **Lanes:** each lane has its own **rate** (steps per tick, from ÷16 to ×6). On each step the lane plays a note with a chance set by its **density**. The note is drawn at random around the lane's **register**, as far as its **range** allows, and snapped to the **scale**.
- **Root:** PITCH (±2 octaves, in semitones) plus V/OCT, so a sequencer can change the key.
- **Lock (Marbles' DEJA VU):** each lane keeps its last random draws in a loop of LENGTH steps.
  - LOCK fully left: always fresh.
  - Towards noon: more of the loop comes back.
  - Noon: locked.
  - Past noon: the locked notes in shuffled order.
  - FREEZE holds the loop whatever LOCK says.
- **Voices:** one voice per lane. A new note takes over from the previous one: legato on the held engines, a 4 ms fade on the DX7. The delay and reverb carry the tails.

## Panel

**Orange screens: lanes 1–4** (LOAD tap = next lane)

| Knob | Turn | LOAD held + turn |
|---|---|---|
| POSITION | Density: chance per step (fully left = lane off) | Rate: ÷16 ÷8 ÷6 ÷4 ÷3 ÷2 **×1** ×3/2 ×2 ×3 ×4 ×6 |
| SIZE | Range: from one note up to ±2 octaves of the scale | Register: −2 … +2 octaves (noon = C4 with PITCH at noon) |
| DENSITY | Filter cutoff (Juno, 250 Hz – 14.4 kHz) | Attack, 1 ms – 8 s |
| TEXTURE | Timbre (DX7: voice 1–32 of the bank) | Release, 30 ms – 12 s |
| BLEND | Character (DX7: brightness) | Sound (12 steps) |

The 12 sounds, in knob order:

1. Strings
2. Organ
3. Choir
4. FM
5. DX7 bass and synth
6. DX7 keys, mallets, bells
7. DX7 organ, pads, strings
8. DX7 orchestra
9. DX7 electric pianos
10. DX7 user bank 1
11. DX7 user bank 2
12. DX7 user bank 3

**Red screen: the generator** (MODE tap from the lanes)

| Knob | Turn | LOAD held + turn |
|---|---|---|
| POSITION | Scale (12) | Tempo: internal 30–180 BPM, or the external clock's ratio ÷4 … ×4 (noon ×1) |
| SIZE | Lock: random … locked (noon) … shuffled | Dynamics: random loudness per note |
| DENSITY | Steps: thins the scale to its strongest notes, down to the root | Gate: note length (part of the lane's step) |
| TEXTURE | Loop length: 1 2 3 4 5 6 7 8 10 12 14 16 | Scatter: random stereo position per note |
| BLEND | Jitter: notes up to 45% of a step late | Filter envelope: each note opens its lane's filter |

The scales, in knob order:

1. Major
2. Dorian
3. Phrygian
4. Lydian
5. Mixolydian
6. Minor
7. Harmonic minor
8. Major pentatonic
9. Minor pentatonic
10. Hijaz
11. In-sen
12. Whole tone

**Green screens: effects 1–4** (MODE tap, as Overcast). Chorus, reverb and master work on every lane. The delay works on the lanes you send to it: on the delay page, hold LOAD and turn POSITION, SIZE, DENSITY or TEXTURE to set how much of lane 1, 2, 3 or 4 goes into the delay (BLEND does the same for the audio input). While LOAD is held, the lights show the sends: green (brighter = more) for lanes in the delay, dim red for lanes kept out. The delay page's BLEND sets how loud the echoes come back; the sent lanes' dry sound stays as it is. Factory: the piano and the vibraphone (and the input) in the delay, the strings and the choir out of it.

| Knob | 1 Delay | 2 Chorus | 3 Reverb | 4 Master |
|---|---|---|---|---|
| POSITION | Time: ¼ ⅓ ½ ⅔ ¾ 1 1⅓ 1½ 2 3 4 6 ticks | Rate | Pre-delay | Volume |
| SIZE | Feedback | Depth | Decay | Width |
| DENSITY | Tone | Tone | Tone | DJ filter |
| TEXTURE | Wow / flutter | Mode | Modulation | Tape |
| BLEND | Mix | Mix | Mix | Global dry/wet |

**Buttons:**

- MODE: tap to go lanes → generator → FX 1 → 2 → 3 → 4 → generator. Hold 1.5 s to switch PITCH to octaves.
- LOAD: tap to go back to the lanes, or to the next lane.
- FREEZE: tap to hold the loop (FREEZE light on). Hold 1 s to turn the reverse delay on or off.
- FREEZE + LOAD: save.
- Power-on + LOAD: V/OCT calibration, as on Overcast.
- Power-on + MODE: CPU meter.

**Jacks:**

- TRIG: clock in.
- V/OCT: transposes the scale.
- FREEZE jack: holds the delay and reverb.
- SIZE CV: lock (DEJA VU CV).
- TEXTURE CV: density of every lane.
- BLEND CV: range of every lane.
- POSITION and DENSITY CV: added in hardware to their knobs.
- IN L/R: through the effects, as on Overcast.

**Lights:**

- Lane screens: the lane's light is orange, and each lane's light flashes green when it plays.
- Generator screen: the lights glow dim red and flash red on notes.
- Stepped knobs (scale, length, rate, register, sound, delay note, chorus mode, tempo ratio) show their step for a moment: the light gives the step 1–4 of its group, green for steps 1–4, orange for 5–8, red for 9–12.

## Factory sound

C dorian at PITCH noon, 73 BPM internal tempo, LOCK at 10 o'clock (loops come and go).

| Lane | Sound | Register | Rate | Notes |
|---|---|---|---|---|
| 1 | DX7 electric piano (VIC RHODES) | C3 | ×1 | density 0.42 |
| 2 | DX7 vibraphone (VIBE 1) | C4 | ×2 | sparse |
| 3 | Strings, slow attack | C2 | ÷4 | a slow bass line |
| 4 | Choir, 1.5 s attack | C3 | ÷8 | very sparse |

Effects: a dotted delay (1.5 ticks), a long plate at 42%, and a little chorus.

## Under the hood

- `generator.*`: clock, lanes, scales (`scales.h`), lock loop. `state.*`: panel state, factory sound, saved record (magic 0xd5; Overcast's is 0xb7).
- `dsp/lane_engines.h` is generated from Overcast's `poly4/dsp/engines.h` by `tools/fork_engines.py`. It is the same DSP, with one voice per lane, the ensemble/rotary moved after the lane filter, and the Choir's formants on one channel. `dsp/lane_dx.h` is Overcast's DX7 engine for a lane. `dsp/mono_juno_filter.h` is Overcast's Juno filter on one channel.
- `dsp/rain_processor.*`: lanes + input → delay as a send (per-lane amounts; Overcast's tape delay run fully wet, 1.0 s here) → chorus → plate → global dry/wet → master.
- **CPU governor:** past 85% load, the quietest lane fades out (4 ms).
- **CPU estimate** (`test/cpu_estimate.py`, the same emulator model as Overcast):
  - factory sound: 70%;
  - four DX7 lanes: 73–75%;
  - worst case (four organ lanes with every effect heavy): 85%.

Build: `rain/build.sh`. Tests, from `eurorack/`:

- `bash rain/test/build_host.sh rain_test` (109 checks);
- `bash rain/test/build_host.sh render`, then `build/rain_test/render out.wav --demo` (audition);
- `bash rain/test/build_bench.sh && python3 rain/test/cpu_estimate.py $PWD/build/rain_bench/bench.elf`.
