# Overcast v1.0: development notes and lessons learned

*Status on 2026-12-11: beta 6, commit 618ce15 on branch `v1.0`. Code name and source tree: `poly4`.*

## 1. Where things are

- **Repository:** `github.com/almogzach/overcast`.
  - `main` is the v0.9 release. Its `docs/` folder is the GitHub Pages site: the setup page at `https://almogzach.github.io/overcast/` and the download page at `/download/` (WAV, manual PDF and the offline setup page).
  - `v1.0` is the current work.
- **Layout:**
  - `firmware/` holds the sources (code name poly4).
  - `eurorack/` is a submodule: `pichenettes/eurorack` @ f4cfa76.
  - `build.sh` creates the `eurorack/poly4 -> ../firmware` link, then builds the WAV and the setup page.
- **Design documents:**
  - `firmware/DESIGN-overcast-v0.9.md` (v0.9 as built; also in the claude.ai project).
  - This file, for v1.0 progress.
  - `firmware/dsp/dx/banks/README.md` (the DX7 banks).

## 2. The v1.0 betas

| Beta | Changes | Zach's feedback |
|---|---|---|
| 1 | DX7 engine (Plaits 6-op port) on slot 4 | Likes the DX7 sounds |
| 2 | Pluck engine, strum, Strings pulse/PWM | Pluck disliked. No slot should sound or drone on entry. Envelope control seemed lost. Too loud (by at least 6 dB). |
| 3 | Pluck removed. Slot 2 = DX7 BRASS 1 (bank 3). Every factory slot is triggered. Switching slots never plays (30 ms release). Delay back to 1.22 s. | A second DX7 with different voices "sounds terrific" |
| 4 | Output 6 dB lower (`output_level` 114/255, limiter ceiling −8 dBFS) | (His loudness feedback had been about beta 2) |
| 5 | DX7 distortion fixed (`kDxGain` 0.04, trim split around the filter). The DX7 key is held until the slot envelope releases, so ATTACK and RELEASE shape DX7 notes. Variant WAV with PITCH noon on C0 for his KB-1. | Piano clean. Slot 4's keys bank is percussive past noon (drums, mallets) and unusable for chords. Asked for the same fix on slot 2 and every engine. |
| 6 | **Bank 4:** flutes, pipes, strings and harps, on slot 4 (SOFT FLUTE). Per-voice DX7 levels. Transparent DX7 clipper. Juno filter drive 0.35 → 0.12 for every engine. DC blockers on DX7 and FM. | (awaiting) |

## 3. Current factory setup (format 5, `defaults_id` 0x0A03)

| Slot | Engine | Sound | Mode |
|---|---|---|---|
| 1 | Strings | Stab: m9, inversion 2, saw | triggered |
| 2 | DX7 bank 3 | BRASS 1, 6/9 open, release 0.8 s, CUTOFF 0.9 | triggered |
| 3 | Choir | Pad: attack 2.5 s, release 6 s | triggered |
| 4 | DX7 bank 4 | SOFT FLUTE, maj9 close, release 2.5 s, CUTOFF 0.95 | triggered |

- PITCH noon = C1 (`root_at_noon` 24).
- Output level 114/255.
- A changed `defaults_id` makes the first boot start from these values. Chord-CV calibration is kept.

## 4. Design decisions (v1.0)

### DX7 engine

- Port of Plaits' 6-op FM (MIT) in `dsp/dx/`, namespace `poly4::fm`.
- 4 voices at a fixed velocity of 0.75. TIMBRE picks a voice (0–31, with hysteresis). CHARACTER sets brightness (noon = as programmed).
- The algorithm table lives in CCM.
- The temp buffer is zeroed before each voice, because carriers accumulate into it.
- **Banks 0–3 are built in:** three Plaits banks plus Overcast bank 4. Each is stored as `.syx` in `dsp/dx/banks/` and turned into `dx_banks.cc` by `tools/gen_dx_banks.py`.
- **Banks 4–6 are user banks** in the setup area: header at 0x600, data at 0x800, 0x1800 and 0x2800. An empty or corrupt user bank falls back to a built-in bank.

### Struck-engine gate

The DX7 key is down while any of these holds:

- drone mode;
- the slot envelope is in attack or sustain;
- it is in release and still above `kSilentLevel` 0.02;
- the 150 ms minimum hold after a strike.

A trigger, a chord change, or a drone starting strikes the voices. Strum orders the strikes from low to high pitch (0–80 ms apart).

### Slot changes

Entering a slot never strikes. A triggered slot releases over 30 ms until its next trigger.

### Strum

A per-slot setting on the setup page only, `slot_strum`. Zach chose not to give it a panel control for now.

### Setup area

0x200 to 0x4000 in sector 2. The image CRC skips the whole area, in `VerifyImage`, `finalize_bin` and the JS.

### Gain staging (beta 6), the rules every engine now follows

- **DX7 levels:**
  - Each built-in voice has its own level in `dx_voice_trim.inc` (quarter dB).
  - The level sets the chord RMS to −10 dB before `kSynthGain`, but is capped so chords stay under 0.7 into the clipper at full CHARACTER.
  - Regenerate the table with `headroom_test --calibrate-dx` after any bank change.
- **DX7 clipper:** `KneeClip(x, 0.9)`, linear below the knee.
- **Juno filter:** input saturator drive 0.12.
- **DC blockers** (10 Hz, `DcBlocker` in `dsp_util.h`) on the DX7 output (before the clipper) and the FM Glass Pad output.
- **Result:** signal-to-distortion is at least 54 dB on every engine and voice. Before, it was 31–40 dB.

## 5. Lessons learned

### Measuring

- **Measure distortion directly.** Render twice, with the saturators linear and as built (`-DPOLY4_PROBES`, `test/headroom_test.cc`), and take the difference. Probes also record the peak into each saturator.
- **Seed the RNG before `Synth::Init` and before every block.** Otherwise A/B renders drift apart, and you measure the drift as "distortion".
- **Compare loudness on held notes.** A 5 ms trigger releases at once, at the slot's release time, so struck slots look 10 dB quieter than drones. With a held gate, the DX7 slots match Strings within 1–2 dB.
- **When one voice's level looks wrong, check for DC.** DX7II "Cello 1" carried DC larger than its own RMS, which made it read 5 dB hot. 1:1 FM also makes DC.
- **Recalibrating `engine_trim.inc` is noisy from run to run** (random phases: up to ±5 dB at single grid points). Only regenerate it when a change really moves levels, and judge by the mean change.
- **Measure on the real module path, not only the synth.** `preview --bank N` renders a bank through controls, processor and effects. It caught the DC case that the synth-only render missed.

### DSP

- **Distortion from DX7 chords:** 4 voices at Plaits' gain of 0.25 summed to peaks of 3–4.5 into a cubic clipper. Fix gain staging first (per-voice levels, headroom), then make the clipper transparent.
- **Pluck (Karplus) pitfalls**, before Zach rejected the engine:
  - int16 delay lines add damping;
  - rounding causes limit cycles;
  - DC gets stuck;
  - an unnormalized DC blocker goes unstable;
  - the excitation burst spikes the CPU, so stream it.
- Plaits ignores the DX7 patch transpose byte.

### DX7 voices for chords

- Zach wants chord voices that are harmonic and sustained or ringing: flutes, soft pipes, strings, cellos, harps. Drums, mallets, bells and percussive keys are "unusable in chord mode".
- **Source:** `git clone` works from the workspace. `visualizersdotnl/Yamaha-DX7-patch-library` holds Yamaha's ROM1–4, VRC-101–112, DX7II VRC-1001/1002, DX7S, DX1 and DX5, plus folders sorted by instrument. Use a sparse checkout.
- **Process:**
  1. Catalog and de-duplicate on bytes 0–117 (stored names often differ from Yamaha's names).
  2. Render each candidate through the real engine.
  3. Test harmonicity at two pitches (catches fixed-frequency carriers).
  4. Check attack, sustain at 1 s and 2 s, and onset click.
  5. Check the level across C2–C5.
  6. Check byte distance against the existing banks.
- **DX7II voices often break in the DX7 format** (they depend on DX7II-only parameters). Shakuhachi 2, Wooflute and the DX7II pan flutes came out inharmonic.
- **Near-duplicates:** ROM4 reorganizes ROM1–3 (STRGS LOW ≈ STRINGS 2), and Plaits bank 3 already has PIPES 1/3 and STRINGS 2.
- **Built-in voices span about 22 dB in level,** so per-voice trims are needed.

### Working with Zach

- "Engine N" in his messages means slot N.
- His feedback can refer to an older beta than the latest one, so confirm which build he means.
- Deliver betas as WAVs for hardware testing:
  - the standard firmware;
  - the PITCH-noon-C0 variant (he plays a Pittsburgh Modular KB-1: one octave, −2..+2 octave switch; C0 puts the default octave on C3);
  - a preview;
  - an audition when sounds change.
- Don't rebuild when he only asks a question ("don't rebuild yet").

### GitHub

- `git push` works.
- API writes (enabling Pages, for example) are blocked, so Zach changes repo settings himself.
- Commit with `-c user.name="almogzach" -c user.email="almogzach@users.noreply.github.com"`.

## 6. Build, test and deliver

Run everything from `eurorack/` with the `poly4` link in place.

| Step | Command |
|---|---|
| Firmware and WAV | `make -f poly4/makefile wav` (outputs `build/poly4/poly4_final.bin` and `poly4.wav`) |
| Host tests | `bash poly4/test/build_host.sh <system_test\|chain_test\|engine_test\|image_check\|preview\|dx_audition>` |
| Headroom and DX7 levels | `bash poly4/test/build_headroom.sh`, then `build/poly4_test/headroom_test [--engines\|--dx\|--calibrate-dx poly4/dsp/dx/dx_voice_trim.inc]` |
| CPU | `bash poly4/test/build_bench.sh`, then `python3 poly4/test/cpu_estimate.py $PWD/build/poly4_bench/bench.elf` (use an absolute path) |
| Setup JS | `python3 poly4/test/flash_js_test.py` |
| Boot stub | `python3 poly4/test/boot_stub_test.py build/poly4/poly4_final.bin` |
| Quick flash | Needs builds A and B. Build B: temporarily set `kSilentLevel` to 0.021f, rebuild, copy the bin, restore A (it rebuilds byte-identical). Then `python3 poly4/test/quick_flash_test.py A.bin B.bin` |
| Noon-C0 variant | `python3 poly4/tools/config_variant.py build/poly4/poly4_final.bin "<out>.wav" root_at_noon=12` |
| WAV check | Build `poly4/test/demod_verify.cc` (see its header), then `demod_verify <wav> <bin> <gain>` at gains 1.0, 0.3 and 0.1: expect `mismatches=0` |
| Preview / bank audition | `build/poly4_test/preview <out.wav> [--bank N]` |

## 7. Verification at beta 6

| Check | Result |
|---|---|
| System test | 236 checks, 0 failures |
| Chain test, flash JS test (9/0), boot stub, quick flash | all pass |
| Both WAVs | decode byte-exact |
| CPU, worst case | 74.0% (DX7 strike every block plus heavy FX) |
| Memory | Image 136 KB. RAM about 5.9 KB left for the stack. CCM about 63 KB used. |

**DAC levels** (held note, V/OCT 0):

| Slot | RMS (dBFS) |
|---|---|
| Strings | −23.5 |
| Brass | −20.9 |
| Choir | −27.0 |
| Flute | −22.4 |

The 32 voices of bank 4 are within 3.5 dB of each other on the module path.

## 8. Still to do for v1.0 (stage 3)

- **Setup page for format 5:**
  - 5 engines;
  - a DX7 bank per slot (7 banks);
  - strum and Strings waveform per slot;
  - loading user `.syx` banks into the setup area (header and CRC);
  - quick flash including banks;
  - upgrading older setups;
  - labels.
- Update `build_page.py` and `page_test`.
- Manual pages: DX7, the new lineup, bank 4, delay and output level.
- Design document for v1.0. Finish the CHANGELOG and README.
- Final `defaults_id` and VERSION 1.0. Merge into `main`, update `docs/` (setup page, download page), publish.
- Offered, not yet asked for:
  - an input level for external audio, or routing it through the slot's filter (today it joins after the filter and envelope and goes through every effect);
  - user-bank levels (user banks play at 0 dB today);
  - Reddit and Facebook post drafts.
