# Overcast v0.9 — as built

*Formerly Poly-4 (v0.4–v0.8). The source tree and internal names keep `poly4`.*

Overcast is replacement firmware for the original Mutable Instruments Clouds (18HP). It turns the module into a four-voice chord synthesizer for lush, non-percussive pads, with a chorus, a stereo delay, a plate reverb and a master section.

- **Flashing:** use the stock Clouds audio bootloader with `Overcast v0.9 firmware.wav` (89 s), or a file built by the setup page. Calibration (sector 1), the bootloader (sector 0) and the saved panel state (sector 11) are never touched.
- **Setup page:** https://almogzach.github.io/overcast/ (also as one offline HTML file). It edits the setup block and builds full or quick flash WAVs in the browser.
- **Signal chain:** 4 voices → Juno-style 24 dB low-pass → envelope → + audio in → chorus → delay → plate reverb → global dry/wet → width → volume → tape → DJ filter → look-ahead limiter → outputs.

v0.9 changes from v0.8:
- **Factory power-up lineup:** each slot starts as a different sound.
  - 1 Strings stab: triggered, m9 inversion 2, 1.2 kHz filter with envelope snap, 5 ms / 0.25 s.
  - 2 Organ: drone, soft 8' + 4', slow rotary, open 6/9, 0.15 s / 1 s.
  - 3 Choir: drone, Just/Drone table (just add9), open, more drift, 2.5 s / 6 s.
  - 4 FM bells: triggered, maj7#11 inversion 3, ratio near 1:7, 5 ms / 1.8 s.
- **Per-slot starting values:** every engine setting (chord, spread, table, filter, timbre, character, attack, release, envelope → filter, drift) starts per slot. Setup format 4.
- **Drone or triggered per slot:** FREEZE hold 1 s switches the current slot. Drone slots ignore TRIG (no more automatic switch).
- **Chord-change triggers:** on a triggered slot, a new chord, root note, table or voicing fires the envelope by itself, unless TRIG had a gate in the last 2 s. Turning POSITION plays stabs; a sequencer's V/OCT alone plays them.
- **Glide:** global, Master page SIZE (Width moves off the panel; the setup page can map it back). Off at 0, then 5 ms to 2 s to 95%, exponential. Default off.
- **PITCH at noon = C1** (was C2), a setup-page setting (C0 to C4). The knob keeps its floor at C0.
- **First boot of the v0.9 file** starts from the factory lineup even over an older save (factory defaults id 0x0900); the first save on the module brings saves back.

v0.8 changes from v0.7:
- **Setup page:** knob map per screen, CV jacks, slot engines and starting timbre/character, the 4 chord tables, starting values, clock and note values, power-on options, output level and light brightness. It builds the flash file in the browser.
- **Quick flash (22 s):** the first 16 KB flash sector now holds only a fixed boot stub and the setup block, so a setup can be flashed alone. It needs v0.8 or later on the module; the first v0.8 flash must be the full file.
- **Starting-values switch:** a setup can make the module start from its values once (a 16-bit id in the setup block; saves record it). Chord-CV calibration is always kept.
- The sound is unchanged from v0.7.

v0.7 changes from v0.6:
- **Relative knobs:** a knob takes over from where the sound is, with no jump and no wait for the stored value.
- **Long attacks in triggered mode:** a new chord on a gate now swells in over the attack, like repeated chords do. It no longer drops in at the envelope's current level.
- Fast sequenced lines stay tight: with attacks under 25 ms, the note-change fade-out shortens to match (down to 3 ms).

v0.6 changes from v0.5:
- All five big knobs change function per screen.
- One steady light per screen.
- New chorus page.
- FREEZE button = reverse delay.
- The filter range no longer chokes the sound.

---

## 1. Panel

**PITCH** (plus the V/OCT jack) is always the chord root on every screen. Noon with 0 V is C1 (a setup-page setting), the knob covers ±2 octaves down to a floor at C0, and V/OCT is quantized to semitones.

### Orange screens: engine slots 1–4 (LOAD tap = next slot)

Each slot is a complete sound: engine, play mode (drone or triggered), chord, spread, chord table, filter, timbre, character and envelope. The factory slots are 1 Strings stab, 2 Organ, 3 Choir and 4 FM bells (see the v0.9 changes).

| Knob | Turn | Hold LOAD + turn |
|---|---|---|
| POSITION | Chord (12 per table) | Chord table (4: Lush, Just/Drone, Neo-Riemannian, Maqam) |
| SIZE | Spread: close, inversions 1–3, drop-2, open, wide, bass | Drift (analog detune) |
| DENSITY | Filter cutoff, 250 Hz to 14.4 kHz | Attack, 5 ms to 10 s |
| TEXTURE | Timbre | Release, 50 ms to 10 s |
| BLEND | Character | Envelope → filter (0 = none) |

### Green screens: FX pages 1–4 (MODE tap = next page)

| Knob | 1 Delay | 2 Chorus | 3 Reverb | 4 Master |
|---|---|---|---|---|
| POSITION | Time, 20 ms to 1.2 s (12 note values with a clock) | Rate | Pre-delay, 0 to 120 ms | Volume (noon = unity, full = +6 dB) |
| SIZE | Feedback | Depth | Decay, 0.8 to 20 s | Glide (left = off, 5 ms to 2 s) |
| DENSITY | Tone: more bass ↔ more treble (noon = flat) | Tone: dark ↔ bright | Tone: dark ↔ thin (noon = 8 kHz top) | Filter: LP left, HP right, off at noon |
| TEXTURE | Wow, then flutter | Mode: I, II, I+II, Ensemble | Modulation | Tape (0 = clean) |
| BLEND | Dry/wet | Dry/wet | Dry/wet | Global dry/wet: dry synth ↔ all effects |

### Buttons and jacks

| Control | Function |
|---|---|
| LOAD tap | From green: back to orange. On orange: next slot. |
| LOAD held + knob | Envelope layer (see the orange table). |
| MODE tap | From orange: to green. On green: next page. |
| MODE hold 1.5 s | Octave lock on/off. |
| FREEZE tap | Reverse delay on/off (FREEZE LED on). |
| FREEZE hold 1 s | Drone ↔ triggered, for the current slot. |
| FREEZE + LOAD | Save everything (4 slots, FX, screen). |
| FREEZE jack | Freezes delay and reverb (infinite hold). |
| POSITION jack | Clock input: delay sync from any screen. Clouds wires this jack into the knob, so other CVs move whatever POSITION does on the current screen. |
| DENSITY jack | Wired into the knob in hardware: modulates whatever DENSITY does on the current screen. |
| SIZE / TEXTURE / BLEND CV | Chord (1 V/oct steps), timbre, reverb mix. |
| TRIG | Gate/trigger for triggered slots (drone slots ignore it). A new chord on a gate swells in over the attack. With no gate for 2 s, chord and note changes fire the envelope themselves. |
| Power-on + LOAD / MODE | V/OCT calibration / CPU meter. |

A knob turned while LOAD or MODE is held cancels that button's tap and hold actions.

### Knob takeover (relative)

After any screen, slot or layer change, the knob's position and the stored value usually differ. The first turn moves the value from where it is, in the direction you turn, with no jump.
- The value is scaled so that it reaches the end stop together with the knob. For example, if the knob is at 2 o'clock and the value is at 9 o'clock, turning to fully right takes the value all the way up.
- Once the two meet (or the knob reaches an end stop), the knob sets the value directly again.
- The screen light stays steady throughout: there is no blink.

### Lights

- **Orange screens:**
  - One steady **orange** light shows the slot.
  - One **green** light shows the chord. Its position is the chord within its group of four: steady for chords 1–4, a slow blink for 5–8, a fast blink for 9–12.
  - If the chord and the slot share a light, it alternates orange and green.
  - While LOAD + POSITION is turned, a **red** light shows the chord table.
- **Green screens:** one steady green light for the page.
- **Boot:**
  - Green fill, then green flashes: the firmware is intact and running.
  - Orange flashes: running on defaults.
  - Red blinking for 3 s: the image failed its checksum, so flash again.
- **Save:** four orange blinks.
- **Flashing:** the stock bootloader's lights.
  - While the file plays, a level bar of green, green, orange, red shows the input level. Aim for the orange third light.
  - While each block is written, all four lights are green.
  - On an error, all four blink red. Press FREEZE and replay the file.

---

## 2. Knob curves (7:00 = fully left)

| Control | 7:00 | 9:00 | Noon | 3:00 | 5:00 |
|---|---|---|---|---|---|
| Filter cutoff | 250 Hz | 560 Hz | 1.9 kHz | 6.4 kHz | 14.4 kHz |
| Delay time (free) | 20 ms | 55 ms | 250 ms | 640 ms | 1.2 s |
| Feedback (repeats to −24 dB) | 0 | 2 | 6 | endless from 2:00 | runaway, soft-limited |
| Wow / flutter | clean | slight wow | wow ±6 cents | + flutter | ±10 cents + 0.3% flutter |
| Reverb decay | 0.8 s | 1.5 s | 4 s | 10.5 s | 20 s |
| Pre-delay | 0 | 11 ms | 42 ms | 86 ms | 120 ms |
| Volume | silent | −8 dB | 0 dB | +4 dB | +6 dB (limited) |
| Attack | 5 ms | 23 ms | 224 ms | 2.2 s | 10 s |

Feedback in detail: 8:00 gives 1 repeat, 9:00 gives 2, 10:00 gives 3, 11:00 gives 4, noon about 6, 1:00 about 11, and 2:00 is endless. Per-effect mixes are equal-power; the global mix is linear.

---

## 3. Sound

**Engines**

| Engine | TIMBRE | CHARACTER |
|---|---|---|
| Strings | Detune + brightness | Ensemble depth |
| Organ | 8 drawbar registrations | Rotary off/slow/fast |
| Choir | Vowel oo → ee | Chest → head voice |
| FM | Ratio path 1:1 → 1:7 | Brightness, then grit |

Loudness is matched on a 9×9 TIMBRE × CHARACTER grid: the RMS spread is −18.4 to −15.1 dBFS.

**Note changes without glide:** a voice whose note changes fades out (25 ms, or the attack time if shorter, minimum 3 ms), switches pitch while silent, then swells back in over the attack time. Shared notes keep sounding.
- This holds in drone mode and on triggers while the envelope is still sounding.
- A trigger after the envelope has gone silent (below −34 dB) sets the new notes at once, and the envelope does the attack.
- **With glide** (Master SIZE), changed voices slide to their new notes at full level instead, always (also from silence).

**Filter:** Juno-style 4-pole (24 dB/oct) with light resonance; passband gain is compensated, and cutoff changes are smoothed per sample. Fully left is dark but never silent.

**Chorus**
- Modes:
  - I: slow and wide.
  - II: faster and deeper.
  - I+II: fast, shallow vibrato.
  - Ensemble: 3 voices.
- L/R correlation of a mono input at full depth: I 0.04, II −0.03, I+II 0.71, Ensemble −0.37.
- At mix 0 the chorus is bypassed bit-exactly.

**Delay**
- Ping-pong (FREEZE = reverse), stored as 12-bit floats, with a pitchless crossfade on time changes.
- Codec SNR: 70 dB at −6 dBFS, noise floor about −80 dBFS.

**Reverb**
- Dattorro/Lexicon-style plate: tank scaled to 0.72, half-float storage.
- RT60 within 5% of the knob, and the freeze tail holds (0.0 dB change over 27 s).

**Master**
- At neutral settings the master is transparent.
- Tape: soft-clip saturation, head loss from 16 kHz down to 6 kHz, hiss up to −66 dBFS.
- The limiter ceiling is −1 dBFS, which is −2 dBFS at the codec. Even full volume with full tape never clips.

## 4. Levels, CPU, memory

- **Default chain:** peak −2.8 dBFS, RMS −18.2 dBFS. The limiter never acts.
- **Heavy settings** (ensemble chorus, wow, 13 repeats, long reverb, width): peak −1.7 dBFS, no limiting.
- **CPU (Cortex-M4 cycle model):**
  - Default settings: 43–57%, depending on the engine.
  - Worst case: 65.7% (full organ + reverse delay + heavy effects).
- **Memory:** main SRAM 122.2 KB (delay 116.7 KB), CCM 59.9 KB of 64 KB. Image 96.0 KB: sector 2 (16.4 KB: stub + setup) and 79.6 KB of firmware.

## 5. Setup page and quick flash

**Page.** One HTML page plus `poly4_flash.js` and `firmware.json` (the v0.9 image, base64, and the factory setup). Each slot card holds that slot's engine, play mode and starting sound; format 3 setups (v0.8 page) are upgraded on load, keeping noon at C2. The page patches the setup block into the image, re-seals its CRC and encodes the WAV. The JS packer and encoder match `gen_config.py` and `qpsk_wav_encoder.py` byte for byte. Setups are saved privately to the user's account (or in the browser), and export/import as .json. The download is a .zip holding the WAV (the hosted page cannot save .wav directly); the offline HTML saves the .wav itself.

**Flash layout (v0.8):**

| Sector | Address | Contents |
|---|---|---|
| 0 | 0x08000000 | Stock audio bootloader |
| 1 | 0x08004000 | Stock settings record: calibration |
| 2 | 0x08008000 | Boot stub (0x80 bytes) + setup block at 0x08008200 (640 B, format 4), zero fill |
| 3–4 | 0x0800C000 | Firmware: real vector table first, then code and data, image footer |
| 11 | 0x080E0000 | Saved panel state (FREEZE + LOAD) |

**Boot stub.** The bootloader jumps to 0x08008000. The stub checks that sector 3 starts with an Overcast vector table (initial SP 0x20020000), points VTOR at 0x0800C000, loads the real SP and jumps to the real reset handler, with PRIMASK preserved. If sector 3 is not an Overcast table (an older layout, or erased flash), it halts instead of running foreign code. Sector 2 is byte-identical in every build except the setup block, so a quick flash (sector 2 only, one 16 KB block) works with any firmware that reads the same setup format (v0.9+ for format 4). A setup in another format is rejected by the firmware, which then runs its built-in defaults (orange flashes).

**Starting-values switch.** `defaults_id` (config offset 536, 16-bit; the v0.9 factory value is 0x0900) and the same id in the saved record's two spare bytes:
- id 0 (default): the saved panel state loads, as before.
- Any other id: the module starts from the setup's values while the saved record carries a different id. The next save stores the id, so saved sounds load again from then on.
- Chord-CV calibration is kept either way.

## 6. Firmware internals

- **Config block v4** (640 B at 0x08008200): chord tables, note values, slot engines, per-slot starting values (4 × 10) and play modes, 6 layers × 5 knobs, CV map, noon note, 32 global defaults (GLIDE is parameter 31), defaults id, 98 bytes reserved.
- **Saved state:** record v4, 96 B: byte 10 of each slot's record is its play mode. v3 records (v0.6–v0.8) still load, with their one drone flag applied to every slot. Bytes `reserved_2`/`reserved` hold the setup's defaults id.
- **Image footer:** CRC32 of the image, excluding the config block, checked at every boot.
- **Flash WAV encoder:** the 6 kHz carrier comes from an exact 8-step sine/cosine table (48 kHz / 6 kHz), so the Python tool and the browser produce identical bytes on any machine. It differs from the old numpy sin/cos by at most 1 LSB at the peaks.

## 7. Verification

| Check | Result |
|---|---|
| System test (factory lineup and the slot-1 stab, screens, relative knob takeover, lights, envelope layer, per-slot memory and play modes, chord-change triggers and TRIG priority, glide, C1 noon and its setting, swell, boot lights, image check, clock, reverse/freeze, calibration, save/load with v0.8 migration, starting-values switch) | 201/201 |
| Boot stub (Cortex-M4 emulation of the bootloader's jump: reaches the real reset handler with VTOR, MSP and PRIMASK right; halts on erased or v0.7 sector 3; sector 2 identical across two builds) | 15/15 |
| Setup packing (format 4): browser vs Python, factory + 200 random setups, plus a format-3 upgrade; patched images pass the firmware's own image and setup checks | all equal |
| Flash WAV: browser vs Python, full and quick | byte-identical |
| Quick flash end to end (browser WAV → bootloader decode → laid over a different build → firmware checks → boots through the stub) | 6/6 |
| Setup page in headless Chromium (slot cards, play modes, noon setting, glide on Master, builds, WAVs equal the Python ones and decode exactly, phone layout) | 22/22 |
| Chain test (repeats, codec, RT60, freeze, filter, master transparency and ceiling, chorus, whole chain) | all pass |
| WAV demodulation | byte-exact at gain 1.0 / 0.5 / 0.1 with 1 s and 2 s erase times; quick flash at 1.0 / 0.25 / 0.1 |
