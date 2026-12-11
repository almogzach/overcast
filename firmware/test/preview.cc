// Poly-4 — renders an audio preview through the real firmware code path
// (Controls + Processor, factory setup): it walks through the four factory
// slots as they power up (v1.0 beta 7): strings stabs fired by chord changes,
// the just-intonation choir pad, DX7 orchestra (strings, cello, horn), DX7
// keys (E.PIANO 1, VIC RHODES), then the choir with 300 ms glide. Factory
// delay and reverb.
// Output: 32 kHz stereo 16-bit WAV.

#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <string>
#include <vector>

#include "stmlib/utils/random.h"

#include "poly4/config.h"
#include "poly4/controls.h"
#include "poly4/dsp/processor.h"
#include "poly4/persistent.h"

using namespace poly4;

static uint8_t delay_buffer[38912 * 3];
static int16_t reverb_buffer[kPlateBufferSize];
static int16_t predelay_buffer[kPredelaySize];
static float ensemble_buffer[kEnsembleBufferSize];
static float rotary_buffer[kRotaryBufferSize];
static float chorus_buffer[2 * kChorusBufferSize];

static void WriteWav(const char* path, const std::vector<int16_t>& data) {
  FILE* f = fopen(path, "wb");
  uint32_t bytes = static_cast<uint32_t>(data.size() * 2);
  uint32_t riff = 36 + bytes, fmt = 16, rate = 32000, byte_rate = 32000 * 4;
  uint16_t pcm = 1, channels = 2, align = 4, bits = 16;
  fwrite("RIFF", 1, 4, f); fwrite(&riff, 4, 1, f); fwrite("WAVEfmt ", 1, 8, f);
  fwrite(&fmt, 4, 1, f); fwrite(&pcm, 2, 1, f); fwrite(&channels, 2, 1, f);
  fwrite(&rate, 4, 1, f); fwrite(&byte_rate, 4, 1, f); fwrite(&align, 2, 1, f);
  fwrite(&bits, 2, 1, f); fwrite("data", 1, 4, f); fwrite(&bytes, 4, 1, f);
  fwrite(data.data(), 2, data.size(), f);
  fclose(f);
}

int main(int argc, char** argv) {
  const char* path = argc > 1 ? argv[1] : "poly4_preview.wav";
  static Processor processor;
  static Controls controls;
  PanelState state;
  CalibrationData calibration;
  ChordCvCalibration chord_cv;
  const Config& config = kDefaultConfig;
  stmlib::Random::Seed(42);
  DefaultCalibration(&calibration);
  calibration.pitch_scale = 24.0f / (0.3640f - 0.6488f);
  calibration.pitch_offset = 12.0f - calibration.pitch_scale * 0.6488f;
  chord_cv.calibrated = false;
  chord_cv.zero_volt_adc = 0.505f;
  chord_cv.gain = kDefaultCvGain;
  DefaultPanelState(config, &state);
  processor.Init(delay_buffer, sizeof(delay_buffer), reverb_buffer,
                 predelay_buffer, ensemble_buffer, rotary_buffer, chorus_buffer);
  controls.Init(&config, &calibration, &chord_cv, &state);

  RawInputs raw;
  for (int i = 0; i < clouds::ADC_CHANNEL_LAST; ++i) raw.adc[i] = 0.5f;
  raw.adc[clouds::ADC_SIZE_CV] = raw.adc[clouds::ADC_TEXTURE_CV] =
      raw.adc[clouds::ADC_BLEND_CV] = 0.505f;
  // Knobs stay put: the factory starting values play, as at power-up.
  raw.freeze_gate = raw.trigger_gate = false;
  std::vector<int16_t> audio;
  ShortFrame in[kBlockSize];
  ShortFrame out[kBlockSize];
  memset(in, 0, sizeof(in));
  auto run = [&](int ms) {
    for (int t = 0; t < ms; ++t) {
      controls.Process(raw, processor.max_delay());
      processor.Process(controls.params(), config, in, out, kBlockSize);
      for (size_t n = 0; n < kBlockSize; ++n) {
        audio.push_back(out[n].l);
        audio.push_back(out[n].r);
      }
    }
  };
  // V/OCT in volts above the C1 noon note, as from a sequencer.
  auto voct = [&](float volts) { raw.adc[clouds::ADC_V_OCT_CV] = 0.7912f - 0.1424f * volts; };
  auto chord = [&](int slot, int index) {
    state.slot_value[slot][PARAM_CHORD] = (static_cast<float>(index) + 0.5f) / 12.0f;
  };

  // Audition of a DX7 bank (preview <out.wav> --bank N [slot [volts]]): the
  // slot (default 4) on bank N with its factory settings, each of the 32
  // voices in turn, as on the module: TRIG held 1.6 s on the slot's chord
  // (V/OCT default 2 V: around C3), then 0.7 s for the release.
  if (argc > 3 && std::string(argv[2]) == "--bank") {
    const int slot = argc > 4 ? atoi(argv[4]) - 1 : 3;
    state.slot = slot;
    run(300);
    voct(argc > 5 ? static_cast<float>(atof(argv[5])) : 2.0f);
    static Config audition;
    audition = config;
    audition.slot_engine[slot] = ENGINE_DX;
    audition.slot_bank[slot] = static_cast<uint8_t>(atoi(argv[3]));
    controls.Init(&audition, &calibration, &chord_cv, &state);
    for (int v = 0; v < kDxVoicesPerBank; ++v) {
      state.slot_value[slot][PARAM_TIMBRE] = (v + 0.5f) / kDxVoicesPerBank;
      run(100);
      raw.trigger_gate = true;
      for (int t = 0; t < 1600; ++t) {
        controls.Process(raw, processor.max_delay());
        processor.Process(controls.params(), audition, in, out, kBlockSize);
        for (size_t n = 0; n < kBlockSize; ++n) {
          audio.push_back(out[n].l);
          audio.push_back(out[n].r);
        }
      }
      raw.trigger_gate = false;
      for (int t = 0; t < 700; ++t) {
        controls.Process(raw, processor.max_delay());
        processor.Process(controls.params(), audition, in, out, kBlockSize);
        for (size_t n = 0; n < kBlockSize; ++n) {
          audio.push_back(out[n].l);
          audio.push_back(out[n].r);
        }
      }
    }
    run(2000);
    WriteWav(path, audio);
    printf("wrote %s (%.1f s)\n", path, audio.size() / 2 / 32000.0);
    return 0;
  }

  // 1. Slot 1, Strings stab (triggered): off-beat stabs at 120 BPM, each one
  //    fired by its chord change alone (nothing in TRIG). Root C3.
  state.slot = 0;
  run(500);
  const float kStabRoot[8] = { 0, 0, 3, 5, 0, 0, -2, -4 };
  const int kStabChord[8] = { 6, 5, 6, 8, 6, 5, 9, 6 };  // m9, m7, m9, m11 ... 9sus4
  for (int bar = 0; bar < 2; ++bar) {
    for (int i = 0; i < 8; ++i) {
      run(250);
      voct(2.0f + kStabRoot[i] / 12.0f);
      chord(0, kStabChord[i]);
      run(250);
    }
  }
  run(1500);
  // 2. Slot 2, Choir (triggered, 0.3 s attack, 1.5 s release): the
  //    just-intonation choir as a playable pad, one chord per change. C2.
  //    (Switching slots plays nothing, so the first chord change comes just
  //    after.)
  state.slot = 1;
  const float kRoot[4] = { 0.0f, -3.0f, -7.0f, -5.0f };
  const int kChoirChord[4] = { 5, 0, 6, 4 };  // just add9, fifth drone, just minor 9, harmonic 7th
  const float kChoirRoot[4] = { 0.0f, 0.0f, -3.0f, -7.0f };
  voct(1.0f);
  chord(1, 3);
  run(100);
  for (int i = 0; i < 8; ++i) {
    voct(1.0f + kChoirRoot[i % 4] / 12.0f);
    chord(1, kChoirChord[i % 4]);
    run(1000);
  }
  run(1500);
  // 3. Slot 3, DX7 orchestra (triggered): I - vi - IV - V around C3, each
  //    chord change strikes the four voices: STRINGS 2, then CELLO 1, then
  //    HORN 1 (TIMBRE picks the voice from the bank).
  state.slot = 2;
  const int kOrchChord[4] = { 3, 5, 0, 9 };  // 6/9, m7, maj7, 9sus4
  const float kOrchVoice[3] = { 11.5f, 0.5f, 16.5f };  // STRINGS 2, CELLO 1, HORN 1
  for (int i = 0; i < 12; ++i) {
    state.slot_value[2][PARAM_TIMBRE] = kOrchVoice[i / 4] / 32.0f;
    voct(2.0f + kRoot[i % 4] / 12.0f);
    chord(2, kOrchChord[i % 4]);
    run(1200);
  }
  run(1000);
  // 4. Slot 4, DX7 keys (triggered): Dm9 - G9sus4 - Cmaj9 - Am9 around C3 on
  //    E.PIANO 1, then VIC RHODES.
  state.slot = 3;
  const float kDxRoot[4] = { 2.0f, -5.0f, 0.0f, -3.0f };
  const int kDxChord[4] = { 6, 9, 1, 6 };  // m9, 9sus4, maj9, m9
  const float kKeysVoice[2] = { 0.5f, 22.5f };  // E.PIANO 1, VIC RHODES
  for (int i = 0; i < 8; ++i) {
    state.slot_value[3][PARAM_TIMBRE] = kKeysVoice[i / 4] / 32.0f;
    voct(2.0f + kDxRoot[i % 4] / 12.0f);
    chord(3, kDxChord[i % 4]);
    run(1200);
  }
  run(1000);
  // 5. Glide (Master page SIZE) on the choir: 300 ms slides between chords.
  state.slot = 1;
  state.value[PARAM_GLIDE] = logf(0.3f / 0.005f) / logf(400.0f);
  const int kGlideChord[4] = { 5, 2, 6, 4 };
  for (int i = 0; i < 4; ++i) { voct(1.0f + kRoot[i] / 12.0f); chord(1, kGlideChord[i]); run(1500); }
  state.value[PARAM_GLIDE] = 0.0f;
  // Tail: let the delay and reverb ring out.
  state.slot = 0;
  run(3000);
  WriteWav(path, audio);
  printf("wrote %s (%.1f s)\n", path, audio.size() / 2 / 32000.0);
  return 0;
}
