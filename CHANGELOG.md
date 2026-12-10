# Changelog

Overcast was called Poly-4 up to v0.8.

## v1.0 (in beta, branch `v1.0`)

- **DX7 engine:** four 6-operator FM voices from Plaits; TIMBRE picks one of 32 voices, CHARACTER sets brightness. Three Plaits banks plus a new **bank 4: flutes, pipes, strings and harps** (32 chord-friendly Yamaha factory voices). Room for three user banks.
- **Factory lineup:** 1 Strings stab, 2 DX7 BRASS 1, 3 Choir pad, 4 DX7 SOFT FLUTE (bank 4). All triggered; switching slots never plays a sound.
- **Clean at any setting (beta 6):** every built-in DX7 voice plays at its own calibrated level (within a few dB of each other, with headroom); the DX7 clipper is transparent below its knee; the Juno filter's input saturator is gentler for every engine (signal-to-distortion over 54 dB everywhere, was 31 to 40 dB); DC blockers on the DX7 and FM Glass Pad engines.
- **Delay up to 1.2 s; output 6 dB quieter than v0.9; PITCH floor C0.**

## v0.9 (first public release)

- **Factory lineup:** each slot starts as a different sound: 1 Strings stab (triggered), 2 Organ (drone), 3 Choir (drone), 4 FM bells (triggered).
- **Per-slot starting values:** every engine setting (chord, voicing, table, filter, timbre, character, envelope, drift) is stored per slot. This is setup format 4; older setups upgrade on import.
- **Drone or triggered per slot:** hold FREEZE for 1 s to switch the current slot.
- **Chord-change triggers:** on a triggered slot, a new chord, root, table or voicing fires the envelope by itself, unless TRIG had a gate in the last 2 s.
- **Glide:** global, on the Master page (SIZE). Off by default; 5 ms to 2 s.
- **PITCH at noon = C1** (a setup-page setting, C0 to C3).

## v0.8

- **Setup page:** knob and CV maps, slot engines, the chord tables, starting values, clock and note values, power-on options, output level and light brightness. It builds the flash file in the browser.
- **Quick flash (22 s):** sends only the setup.
- **"Start from these values" switch** for setups.

## v0.7

- **Relative knobs:** a knob takes over from where the sound is, with no jump.
- **Long attacks on triggers:** a new chord on a gate swells in over the attack. Fast sequenced lines stay tight.

## v0.6

- All five big knobs change job with the screen. One steady light per screen.
- New chorus page. FREEZE button = reverse delay.

## v0.4–v0.5

- First versions: four engines, chord tables, filter, envelope, delay and plate reverb.
