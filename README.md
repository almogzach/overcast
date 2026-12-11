# Overcast for Clouds

Alternative firmware for the Mutable Instruments **Clouds** module. It turns Clouds into a four-voice chord synth with chorus, delay and plate reverb.

<p align="center"><img src="docs/img/cover.png" width="420" alt="Overcast for Clouds manual cover: a sketch of the module"></p>

- **Download page:** [almogzach.github.io/overcast/download](https://almogzach.github.io/overcast/download/): the firmware WAV (v1.0, about 2 minutes), the manual (PDF) and an offline copy of the setup page, one click each.
- **Setup page:** [almogzach.github.io/overcast](https://almogzach.github.io/overcast/). Remap knobs and CV, pick engines and DX7 banks, load your own DX7 banks (.syx), edit chord tables and starting values, and build the flash file in your browser.

## What it does

- **4 voices, 5 engines:** Ensemble Strings, Tonewheel Organ, Vox Choir, FM Glass Pad and a 6-operator **DX7** engine. TIMBRE and CHARACTER shape each engine; on the DX7, TIMBRE picks one of the bank's 32 voices.
- **DX7 banks:** three from Plaits (bass and synth, keys, organ/pads/strings), two of Overcast's own (an orchestra bank of cellos, strings, horns and brass, and a keys bank of classic electric pianos), and three user banks you load from .syx files on the setup page. Every built-in voice is level-matched and clean.
- **Chords:** 4 tables of 12 chords (Lush, Just/Drone, Neo-Riemannian, Maqam) and 8 voicings (close, three inversions, drop-2, open, wide, bass). Voice leading keeps shared notes on the same voice.
- **4 slots:** each slot is a complete sound: engine, chord, voicing, Juno-style filter, attack/release envelope, and drone or triggered play.
- **Playable from CV:** V/OCT for the root, a chord CV, gates on TRIG, and a clock on the POS jack for the delay. On a triggered slot, a new chord fires the envelope by itself, so a sequencer's V/OCT alone plays stabs.
- **Effects:** chorus (4 modes), tape delay (wow and flutter; tap FREEZE to reverse it), plate reverb, and a master page (volume, glide, DJ filter, tape saturation, dry/wet). The audio input runs through the effects too.
- **Factory sounds on power-up:** 1 Strings stab, 2 Choir pad, 3 DX7 orchestral strings, 4 DX7 electric piano. All four are triggered, so nothing sounds until you play.

<p align="center"><img src="docs/img/setup-page.png" width="720" alt="The Overcast setup page"></p>

## Flashing

Overcast installs with Clouds' own audio bootloader, so you need no programmer.

1. Unpatch everything. Connect a phone or computer output to **IN L**. Use a cable, mute notifications and turn off any EQ.
2. Hold **FREEZE** while powering on. The FREEZE light blinks slowly while it waits.
3. Play the firmware WAV from the [download page](https://almogzach.github.io/overcast/download/) (about 2 minutes) at about 75% volume. Aim for 2–3 lights, orange at most, and trim with IN GAIN.
4. Let it play to the end. The module restarts by itself: a green fill, then green flashes, means it worked. Four red blinks mean the signal was too weak or noisy: press FREEZE, adjust the level and play it again.

Flashing never touches the bootloader, your calibration or your saved sounds. To go back to the stock Clouds firmware, play the official Clouds firmware update file the same way.

**Quick flash:** once v1.0 is on the module, the setup page can send just your setup, with your DX7 user banks, in about 22 seconds.

## Building from source

You need `arm-none-eabi-gcc` (tested with Arm GNU Toolchain 13.2.rel1), `make`, and Python 3 with numpy.

```sh
git clone --recursive https://github.com/almogzach/overcast.git
cd overcast
./build.sh
```

`build/` then holds the flash image, the WAV and the setup page. The release build is reproducible: v1.0 builds to the same bytes as the released WAV.

- **Source:** `firmware/`. It builds inside Mutable Instruments' [eurorack](https://github.com/pichenettes/eurorack) tree (a submodule), under its code name `poly4`.
- **Design notes:** [firmware/DESIGN-overcast-v0.9.md](firmware/DESIGN-overcast-v0.9.md) covers the panel, the setup format and the flash layout; [firmware/DEV-NOTES-v1.0.md](firmware/DEV-NOTES-v1.0.md) covers what v1.0 changed and how it was tested.
- **Changes:** [CHANGELOG.md](CHANGELOG.md).
- **Tests:** host tests live in `firmware/test/`.

## Hardware

Tested on the original Mutable Instruments Clouds (18HP, STM32F405). Clones built on the same hardware should work, but they are untested.

## Credits and licence

Overcast is built on Émilie Gillet's open-source Mutable Instruments code (Clouds drivers, stmlib, the audio bootloader, and Plaits' DX7 engine and banks). The orchestra and keys banks use Yamaha factory DX7 voices; sources are in [firmware/dsp/dx/banks](firmware/dsp/dx/banks/README.md). Overcast's own code is released under the [MIT License](LICENSE).

Overcast is unofficial firmware. It is not made or endorsed by Mutable Instruments. "Mutable Instruments" and "Clouds" are used only to say which module it runs on.
