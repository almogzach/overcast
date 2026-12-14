# Changelog

Overcast was called Poly-4 up to v0.8.


## v1.1 beta 1

- **Dual boot with Rain:** Overcast and Rain for Clouds can live on the module together (the dual-boot WAV is built in the Rain repository). Hold MODE + LOAD for 3 s to switch; the lights fill red, then Rain starts. The module starts the firmware used last; hold MODE + LOAD at power-on to start the other.
- New boot stub in sector 2 (reads the boot record in sector 9, falls back to whichever firmware is there). On a module with Overcast alone nothing changes.
- The firmware image must now end before sector 6 (Rain's slot).

## v1.0

- **DX7 engine:** four 6-operator FM voices from Plaits; TIMBRE picks one of 32 voices, CHARACTER sets brightness. Three Plaits banks plus two new ones: **orchestra** (cellos, strings, horns, brass) and **keys** (Plaits' keys plus classic DX7 electric pianos). Room for three user banks.
- **Factory lineup:** 1 Strings stab, 2 Choir (0.3 s attack, 1.5 s release), 3 DX7 orchestra (STRINGS 2), 4 DX7 keys (E.PIANO 1). All triggered; switching slots never plays a sound.
- **The v0.9 engines sound exactly as in v0.9** (Strings, Organ, Choir, FM; checked sample by sample).
- **Clean and balanced DX7:** every voice has its own calibrated level (within a few dB of the others), no voice drives the clipper or the output limiter.
- **DX7 user banks:** load up to three 32-voice .syx banks on the setup page; they go into the flash file with the setup (quick flash too). Per slot: DX7 bank and strum time. Strings slots get a waveform choice (saw, pulse, both).
- **Setup format 5:** v0.9 setups upgrade on import.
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
