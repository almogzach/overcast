# Changelog

Overcast was called Poly-4 up to v0.8.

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
