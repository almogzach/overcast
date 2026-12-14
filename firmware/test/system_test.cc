// Poly-4 host system test: Controls + UiLogic + Processor driven by simulated
// knobs, CV, clock, gates and buttons, exactly as poly4.cc drives them on the
// module (1 audio block = 1 ms = 1 UI tick). Prints PASS/FAIL per check.

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "stmlib/utils/random.h"

#include "poly4/config.h"
#include "poly4/controls.h"
#include "poly4/dsp/processor.h"
#include "poly4/persistent.h"
#include "poly4/ui_logic.h"

using namespace poly4;

static int failures = 0;
static int checks = 0;
#define CHECK(cond, ...) do { ++checks; if (!(cond)) { ++failures; \
  printf("  FAIL: "); printf(__VA_ARGS__); printf("\n"); } } while (0)

// --- Simulated module -------------------------------------------------------

static uint8_t delay_buffer[38912 * 3];
static int16_t reverb_buffer[kPlateBufferSize];
static int16_t predelay_buffer[kPredelaySize];
static float ensemble_buffer[kEnsembleBufferSize];
static float rotary_buffer[kRotaryBufferSize];
static float chorus_buffer[2 * kChorusBufferSize];

struct Module {
  Processor processor;
  Controls controls;
  UiLogic ui;
  PanelState state;
  CalibrationData calibration;
  ChordCvCalibration chord_cv;
  const Config* config;
  uint32_t now;
  // Panel.
  float pot[6];       // position, density, size, pitch, blend, texture (0..1)
  float cv_volts[3];  // size, texture, blend CV
  float voct_volts;
  float position_cv_volts;
  float density_cv_volts;
  bool freeze_gate;
  bool trigger_gate;
  bool button[SWITCH_LAST];
  float noise;        // ADC noise amplitude
  LedFrame frame;
  ShortFrame in[kBlockSize];
  ShortFrame out[kBlockSize];
  std::vector<float> audio_l;
  bool record;
  float peak_out;
  bool nonfinite;
};

enum Pot { POT_POSITION, POT_DENSITY, POT_SIZE, POT_PITCH, POT_BLEND, POT_TEXTURE };

static float Noise(Module* m) {
  return m->noise * (stmlib::Random::GetFloat() - 0.5f) * 2.0f;
}

// Converts the simulated panel into raw ADC readings (Clouds conventions).
static void FillRaw(Module* m, RawInputs* raw) {
  const float kGain = 0.1f;  // ADC units per volt on the CV inputs
  // POSITION / DENSITY: pot + CV summed, inverted (flip).
  float pos = m->pot[POT_POSITION] + m->position_cv_volts * kGain;
  float den = m->pot[POT_DENSITY] + m->density_cv_volts * kGain;
  CONSTRAIN(pos, 0.0f, 1.0f);
  CONSTRAIN(den, 0.0f, 1.0f);
  raw->adc[clouds::ADC_POSITION_POTENTIOMETER_CV] = 1.0f - pos + Noise(m);
  raw->adc[clouds::ADC_DENSITY_POTENTIOMETER_CV] = 1.0f - den + Noise(m);
  raw->adc[clouds::ADC_SIZE_POTENTIOMETER] = m->pot[POT_SIZE] + Noise(m);
  raw->adc[clouds::ADC_PITCH_POTENTIOMETER] = m->pot[POT_PITCH] + Noise(m);
  raw->adc[clouds::ADC_BLEND_POTENTIOMETER] = m->pot[POT_BLEND] + Noise(m);
  raw->adc[clouds::ADC_TEXTURE_POTENTIOMETER] = m->pot[POT_TEXTURE] + Noise(m);
  // CV inputs: inverted around 0.505 (stock default offset).
  raw->adc[clouds::ADC_SIZE_CV] = 0.505f - m->cv_volts[0] * kGain + Noise(m);
  raw->adc[clouds::ADC_TEXTURE_CV] = 0.505f - m->cv_volts[1] * kGain + Noise(m);
  raw->adc[clouds::ADC_BLEND_CV] = 0.505f - m->cv_volts[2] * kGain + Noise(m);
  // V/OCT: stock v0.2 hardware response (0.6488 @ 1 V, 0.3640 @ 3 V).
  raw->adc[clouds::ADC_V_OCT_CV] = 0.7912f - 0.1424f * m->voct_volts;
  raw->freeze_gate = m->freeze_gate;
  raw->trigger_gate = m->trigger_gate;
}

static void Boot(Module* m, bool load_held, bool mode_held,
                 const Config* config = &kDefaultConfig,
                 BootStatus boot = BOOT_OK) {
  stmlib::Random::Seed(0x1234);
  m->config = config;
  DefaultCalibration(&m->calibration);
  // Calibration as stored by stock Clouds after a C1/C3 calibration.
  m->calibration.pitch_scale = 24.0f / (0.3640f - 0.6488f);
  m->calibration.pitch_offset = 12.0f - m->calibration.pitch_scale * 0.6488f;
  m->chord_cv.calibrated = false;
  m->chord_cv.zero_volt_adc = 0.505f;
  m->chord_cv.gain = kDefaultCvGain;
  DefaultPanelState(*config, &m->state);
  for (int i = 0; i < 6; ++i) m->pot[i] = 0.5f;
  m->pot[POT_DENSITY] = 1.0f;
  for (int i = 0; i < 3; ++i) m->cv_volts[i] = 0.0f;
  m->voct_volts = 0.0f;
  m->position_cv_volts = 0.0f;
  m->density_cv_volts = 0.0f;
  m->freeze_gate = m->trigger_gate = false;
  for (int i = 0; i < SWITCH_LAST; ++i) m->button[i] = false;
  m->noise = 0.0015f;  // ~6 LSB of 12-bit ADC noise
  m->now = 0;
  m->record = false;
  m->audio_l.clear();
  m->peak_out = 0.0f;
  m->nonfinite = false;
  memset(m->in, 0, sizeof(m->in));
  m->processor.Init(delay_buffer, sizeof(delay_buffer), reverb_buffer,
                    predelay_buffer, ensemble_buffer, rotary_buffer, chorus_buffer);
  m->controls.Init(config, &m->calibration, &m->chord_cv, &m->state);
  m->ui.Init(&m->state, &m->controls, config, load_held, mode_held, boot, 0);
}

static void Step(Module* m, int ms = 1) {
  for (int i = 0; i < ms; ++i) {
    RawInputs raw;
    FillRaw(m, &raw);
    m->controls.Process(raw, m->processor.max_delay());
    m->processor.Process(m->controls.params(), *m->config, m->in, m->out,
                         kBlockSize);
    for (size_t n = 0; n < kBlockSize; ++n) {
      float l = static_cast<float>(m->out[n].l) / 32768.0f;
      float r = static_cast<float>(m->out[n].r) / 32768.0f;
      if (!std::isfinite(l) || !std::isfinite(r)) m->nonfinite = true;
      float a = fabsf(l) > fabsf(r) ? fabsf(l) : fabsf(r);
      if (a > m->peak_out) m->peak_out = a;
      if (m->record) m->audio_l.push_back(l);
    }
    ++m->now;
    m->ui.Tick(m->now, m->button);
    m->ui.Paint(m->now, m->processor.peak(), 0.3f, &m->frame);
  }
}

static void Press(Module* m, int button, int hold_ms) {
  Step(m, 150);  // the hand leaves the knob (smoothing settles)
  m->button[button] = true;
  Step(m, hold_ms);
  m->button[button] = false;
  Step(m, 20);
}

// LED helpers: which LED is lit and with which colour.
static float Rms(const std::vector<float>& x, size_t from) {
  double s = 0;
  size_t n = 0;
  for (size_t i = from; i < x.size(); ++i) { s += x[i] * x[i]; ++n; }
  return n ? static_cast<float>(sqrt(s / n)) : 0.0f;
}

static float Db(float x) { return 20.0f * log10f(x + 1e-9f); }

// The v0.8 factory sound on every slot (drone, 0.6 s attack, open voicing):
// the setting the older tests were written against.
static void LegacySlots(Module* m) {
  for (int sl = 0; sl < kNumSlots; ++sl) {
    m->state.slot_drone[sl] = true;
    float* v = m->state.slot_value[sl];
    v[PARAM_CUTOFF] = 0.8f; v[PARAM_CHORD] = 0.5f / 12.0f;
    v[PARAM_VOICING] = 5.5f / 8.0f; v[PARAM_TABLE] = 0.5f / 4.0f;
    v[PARAM_ATTACK] = 0.63f; v[PARAM_RELEASE] = 0.738f;
    v[PARAM_ENV_FILTER] = 0.0f; v[PARAM_DRIFT] = 0.4f;
  }
}

// --- Tests ------------------------------------------------------------------

static void TestBootAndLevels(Module* m) {
  printf("[boot, factory slots, output levels per engine]\n");
  Boot(m, false, false);
  CHECK(m->ui.mode() == UI_MODE_SPLASH, "splash at boot");
  Step(m, 1200);
  CHECK(m->ui.mode() == UI_MODE_NORMAL, "normal mode after the 1.1 s boot indication");
  CHECK(!m->state.slot_drone[0] && !m->state.slot_drone[1] && !m->state.slot_drone[2] &&
        !m->state.slot_drone[3], "factory slots: all four triggered (strings, choir, DX7 orchestra, DX7 keys)");
  static const int kFactoryEngine[4] = { ENGINE_STRINGS, ENGINE_CHOIR, ENGINE_DX, ENGINE_DX };
  CHECK(m->config->slot_bank[2] == 3 && m->config->slot_bank[3] == 4,
        "DX7 slots: bank 4 (orchestra) on slot 3, bank 5 (keys) on slot 4");
  for (int sl = 0; sl < 4; ++sl) {
    bool same = true;
    for (int p = 0; p < kNumSlotParams; ++p) {
      if (fabsf(m->state.slot_value[sl][p] - kDefaultConfig.slot_param[sl][p] / 255.0f) > 1e-6f) same = false;
    }
    CHECK(same && m->config->slot_engine[sl] == kFactoryEngine[sl], "slot %d starts from its own factory values", sl + 1);
  }
  CHECK(ExpMap(m->state.slot_value[0][PARAM_ATTACK], 0.005f, 10.0f) < 0.006f &&
        fabsf(ExpMap(m->state.slot_value[0][PARAM_RELEASE], 0.05f, 10.0f) - 0.25f) < 0.01f &&
        m->state.slot_value[0][PARAM_ENV_FILTER] > 0.5f, "slot 1: 5 ms attack, 0.25 s release, envelope snap");
  CHECK(fabsf(ExpMap(m->state.slot_value[1][PARAM_ATTACK], 0.005f, 10.0f) - 0.3f) < 0.02f &&
        fabsf(ExpMap(m->state.slot_value[1][PARAM_RELEASE], 0.05f, 10.0f) - 1.5f) < 0.06f,
        "slot 2 (choir): 0.3 s attack, 1.5 s release");
  // Slot 1 at power-up: silent until a trigger or a chord change.
  Synth* synth = m->processor.mutable_synth();
  CHECK(synth->envelope() < 0.001f, "slot 1 waits for a trigger (envelope %.4f)", synth->envelope());
  m->state.slot_value[0][PARAM_CHORD] = 7.5f / 12.0f;  // as if POSITION moved one chord
  float peak = 0.0f;
  int down_at = -1;
  for (int t = 0; t < 600; ++t) {
    Step(m, 1);
    peak = std::max(peak, synth->envelope());
    if (peak > 0.99f && down_at < 0 && synth->envelope() < 0.1f) down_at = t;
  }
  CHECK(peak > 0.99f && down_at > 0 && down_at < 150,
        "a chord change plays a stab: up in 5 ms, down to -20 dB at %d ms", down_at);
  static const char* kName[] = { "strings", "choir", "dx7 orchestra", "dx7 keys" };
  for (int sl = 0; sl < 4; ++sl) m->state.slot_drone[sl] = true;  // measure every engine
  for (int e = 0; e < 4; ++e) {
    m->record = true;
    m->audio_l.clear();
    m->peak_out = 0.0f;
    Step(m, 4000);
    // Struck engines: the first second of a held note (gate high, as from a
    // keyboard), once the previous slot's tails have died away; held ones,
    // the steady part. (A 5 ms trigger releases at once, at the slot's
    // release time: not comparable with a drone.)
    bool struck = IsStruckEngine(kFactoryEngine[e]);
    if (struck) {
      m->state.slot_drone[e] = false;
      Step(m, 3000);
      m->audio_l.clear();
      m->peak_out = 0.0f;
      m->trigger_gate = true;
      Step(m, 1000);
      m->trigger_gate = false;
      m->state.slot_drone[e] = true;
    }
    float rms = struck ? Db(Rms(m->audio_l, 0)) : Db(Rms(m->audio_l, 32 * 1500));
    printf("  %-8s DAC level: RMS %6.1f dBFS, peak %6.1f dBFS\n", kName[e], rms,
           Db(m->peak_out));
    // (Struck engines: the strike's first second, so a little hotter.)
    float top = struck ? -14.0f : -16.0f;
    // Windows relative to v0.9's output level (227/255, -1 dB); v1.0 sits
    // 6 dB under it.
    float shift = Db(kDefaultConfig.output_level / 227.0f);
    CHECK(rms > -26.0f + shift && rms < top + shift, "%s RMS %.1f dBFS outside %.0f..%.0f",
          kName[e], rms, -26.0f + shift, top + shift);
    CHECK(Db(m->peak_out) < -3.0f + shift, "%s peak %.1f dBFS too hot", kName[e], Db(m->peak_out));
    CHECK(!m->nonfinite, "%s non-finite output", kName[e]);
    m->record = false;
    Press(m, SWITCH_LOAD, 60);  // next engine slot
    CHECK(m->state.slot == (e + 1) % 4, "LOAD tap selects the next engine slot");
  }
}

static void TestPitch(Module* m) {
  printf("[pitch: C1 at noon, knob +-2 octaves, V/OCT, octave lock, LEDs]\n");
  Boot(m, false, false);
  Step(m, 1200);
  CHECK(fabsf(m->controls.root() - 24.0f) < 0.01f, "noon + 0 V = C1 (24), got %.2f", m->controls.root());
  m->voct_volts = 1.0f; Step(m, 30);
  CHECK(fabsf(m->controls.root() - 36.0f) < 0.01f, "+1 V = C2, got %.2f", m->controls.root());
  m->voct_volts = -1.0f; Step(m, 30);
  CHECK(fabsf(m->controls.root() - 12.0f) < 0.01f, "-1 V = C0, got %.2f", m->controls.root());
  m->voct_volts = 0.0f;
  m->pot[POT_PITCH] = 0.0f; Step(m, 300);
  CHECK(fabsf(m->controls.root() - 12.0f) < 0.01f, "knob min: held at the C0 floor, got %.2f", m->controls.root());
  m->pot[POT_PITCH] = 1.0f; Step(m, 300);
  CHECK(fabsf(m->controls.root() - 48.0f) < 0.01f, "knob max = C3, got %.2f", m->controls.root());
  // Slow sweep down: exactly one root change per semitone.
  int notifications = 0;
  float last_root = m->controls.root();
  for (int i = 0; i <= 4800; ++i) {
    m->pot[POT_PITCH] = 1.0f - static_cast<float>(i) / 4800.0f;
    Step(m, 1);
    if (m->controls.root() != last_root) {
      last_root = m->controls.root();
      ++notifications;
    }
  }
  CHECK(notifications == 36, "36 semitone steps from C3 down to the C0 floor, got %d", notifications);
  // Quantized V/OCT: a slightly off voltage still lands on the semitone.
  m->pot[POT_PITCH] = 0.5f; Step(m, 300);
  m->voct_volts = 1.0f + 0.2f / 12.0f;  // +20 cents
  Step(m, 30);
  CHECK(fabsf(m->controls.root() - 36.0f) < 0.01f, "V/OCT snaps to semitones, got %.2f", m->controls.root());
  m->voct_volts = 0.0f;
  // Octave lock.
  Press(m, SWITCH_MODE, 1600);
  CHECK(m->state.octave_lock, "MODE hold toggles octave lock");
  m->pot[POT_PITCH] = 0.8f; Step(m, 300);
  float r = m->controls.root();
  CHECK(fabsf(r - 36.0f) < 0.01f, "octave lock: knob 0.8 -> +1 octave (36), got %.2f", r);
  Press(m, SWITCH_MODE, 1600);
  CHECK(!m->state.octave_lock, "MODE hold again releases octave lock");
}

// Turns a knob from its current position to a target over ms milliseconds.
static void Turn(Module* m, int pot, float target, int ms) {
  float start = m->pot[pot];
  for (int i = 1; i <= ms; ++i) {
    m->pot[pot] = start + (target - start) * static_cast<float>(i) / ms;
    Step(m, 1);
  }
}

static int CountLit(const LedFrame& f, int group) {
  int count = 0;
  for (int i = 0; i < 4; ++i) {
    bool r = f.red[i] > 128, g = f.green[i] > 128;
    int gr = (g && !r) ? 0 : (r && g ? 1 : (r ? 2 : -1));
    if (gr == group) ++count;
  }
  return count;
}

// LED helpers for the v0.6 display.
static int LedGroup(const LedFrame& f, int i) {
  bool r = f.red[i] > 0, g = f.green[i] > 0;
  if (g && !r) return 0;
  if (g && r) return 1;
  if (r) return 2;
  return -1;
}

static int LitCount(const LedFrame& f) {
  int n = 0;
  for (int i = 0; i < 4; ++i) n += LedGroup(f, i) >= 0 ? 1 : 0;
  return n;
}

static void TestLayersAndPickup(Module* m) {
  printf("[orange/green screens, five knobs, envelope layer, pickup, LEDs]\n");
  Boot(m, false, false);
  Step(m, 1200);
  LegacySlots(m);
  CHECK(!m->state.fx_mode && m->controls.layer() == LAYER_SYNTH, "boots on the orange (engine) screen");
  // Slot 1 and chord 1 share LED 1: it alternates orange / green; nothing
  // else is lit.
  bool seen_orange = false, seen_green = false, others = false;
  for (int i = 0; i < 1000; ++i) {
    Step(m, 1);
    if (LedGroup(m->frame, 0) == 1) seen_orange = true;
    if (LedGroup(m->frame, 0) == 0) seen_green = true;
    for (int l = 1; l < 4; ++l) if (LedGroup(m->frame, l) >= 0) others = true;
  }
  CHECK(seen_orange && seen_green && !others, "slot 1 + chord 1 on LED 1: alternating orange/green only");

  // POSITION = chord: catches at the stored chord 1, then 11 boundaries.
  Turn(m, POT_POSITION, 0.0f, 400);
  Step(m, 200);
  CHECK(!m->controls.knob_parked(KNOB_POSITION), "POSITION takes over directly after reaching the stop");
  int changes = 0;
  int previous = m->controls.params().synth.chord;
  bool led_ok = true;
  for (int i = 0; i <= 6000; ++i) {
    m->pot[POT_POSITION] = static_cast<float>(i) / 6000.0f;
    Step(m, 1);
    int chord = m->controls.params().synth.chord;
    if (chord != previous) {
      ++changes;
      previous = chord;
    }
  }
  CHECK(changes == 11, "chord sweep: 11 boundaries, got %d (with ADC noise)", changes);
  // Chord display: green LED (chord mod 4); steady 1-4, slow blink 5-8,
  // fast blink 9-12. Slot 1 stays orange on LED 1.
  const int kTestChords[3] = { 2, 6, 10 };
  const int kExpectedToggles[3] = { 0, 2, 6 };  // over 1 s
  for (int c = 0; c < 3; ++c) {
    int chord = kTestChords[c];
    Turn(m, POT_POSITION, (chord + 0.5f) / 12.0f, 300);
    Step(m, 300);
    CHECK(m->controls.params().synth.chord == chord, "chord %d selected (%d)", chord + 1,
          m->controls.params().synth.chord + 1);
    int toggles = 0;
    bool last_on = LedGroup(m->frame, chord & 3) == 0;
    bool slot_ok = true;
    for (int i = 0; i < 1000; ++i) {
      Step(m, 1);
      bool on = LedGroup(m->frame, chord & 3) == 0;
      if (on != last_on) ++toggles;
      last_on = on;
      if (LedGroup(m->frame, 0) != 1) slot_ok = false;
      if (LitCount(m->frame) > 2) led_ok = false;
    }
    CHECK(abs(toggles - kExpectedToggles[c]) <= 1,
          "chord %d: green LED %d, %d blink edges per second (expected %d)",
          chord + 1, (chord & 3) + 1, toggles, kExpectedToggles[c]);
    CHECK(slot_ok, "slot LED 1 stays steady orange next to the chord LED");
  }
  CHECK(led_ok, "never more than two LEDs lit on the engine screen");

  // SIZE = spread (voicing, 8 steps): stored 5, sweep after the catch.
  Turn(m, POT_SIZE, 1.0f, 600);
  Turn(m, POT_SIZE, 0.0f, 1500);
  int v_changes = 0;
  int vp = m->controls.params().synth.voicing;
  for (int i = 0; i <= 3000; ++i) {
    m->pot[POT_SIZE] = static_cast<float>(i) / 3000.0f;
    Step(m, 1);
    if (m->controls.params().synth.voicing != vp) { ++v_changes; vp = m->controls.params().synth.voicing; }
  }
  CHECK(v_changes == 7, "spread (voicing) sweep: 7 boundaries, got %d", v_changes);
  Turn(m, POT_SIZE, 0.5f / 8.0f, 300);
  // DENSITY = filter cutoff (stored 0.8), TEXTURE = timbre, BLEND = character.
  float cutoff = m->state.slot_value[0][PARAM_CUTOFF];
  Turn(m, POT_DENSITY, 1.0f, 300);
  Turn(m, POT_DENSITY, 0.0f, 1000);
  Step(m, 200);
  CHECK(cutoff == 0.8f || fabsf(cutoff - 0.8f) < 0.01f, "default cutoff 0.8 (%.2f)", cutoff);
  CHECK(m->controls.params().synth.cutoff < 0.01f, "DENSITY turns the filter down once caught (%.3f)",
        m->controls.params().synth.cutoff);
  Turn(m, POT_DENSITY, 0.8f, 600);
  Turn(m, POT_TEXTURE, 0.0f, 600);
  Turn(m, POT_TEXTURE, 0.9f, 900);
  Step(m, 200);
  CHECK(fabsf(m->controls.params().synth.timbre - 0.9f) < 0.02f, "TEXTURE = timbre (%.3f)",
        m->controls.params().synth.timbre);
  Turn(m, POT_BLEND, 1.0f, 600);   // passes the stored 0.7
  Turn(m, POT_BLEND, 0.2f, 600);
  Step(m, 200);
  CHECK(fabsf(m->controls.params().synth.character - 0.2f) < 0.02f, "BLEND = character (%.3f)",
        m->controls.params().synth.character);

  // LOAD held: envelope layer. POSITION = chord table (red LED), DENSITY =
  // attack, TEXTURE = release.
  int slot = m->state.slot;
  m->button[SWITCH_LOAD] = true;
  Step(m, 50);
  CHECK(m->controls.layer() == LAYER_SYNTH_SHIFT, "LOAD held: envelope layer");
  Turn(m, POT_POSITION, 0.0f, 600);    // catches table 1 on the way down
  Turn(m, POT_POSITION, 2.5f / 4.0f, 600);
  Step(m, 100);
  CHECK(m->controls.params().synth.table == 2, "LOAD + POSITION: chord table 3 (%d)",
        m->controls.params().synth.table + 1);
  CHECK(LedGroup(m->frame, 2) == 2, "table shown as a red LED while turning");
  Turn(m, POT_DENSITY, 0.0f, 600);     // attack stored 0.63: caught on the way
  Turn(m, POT_DENSITY, 0.3f, 300);
  Turn(m, POT_TEXTURE, 1.0f, 300);
  Turn(m, POT_TEXTURE, 0.5f, 600);
  Step(m, 200);
  m->button[SWITCH_LOAD] = false;
  Step(m, 50);
  CHECK(fabsf(m->state.slot_value[slot][PARAM_ATTACK] - 0.3f) < 0.02f, "LOAD + DENSITY = attack (%.3f)",
        m->state.slot_value[slot][PARAM_ATTACK]);
  CHECK(fabsf(m->state.slot_value[slot][PARAM_RELEASE] - 0.5f) < 0.02f, "LOAD + TEXTURE = release (%.3f)",
        m->state.slot_value[slot][PARAM_RELEASE]);
  CHECK(m->state.slot == slot, "knob turned while LOAD held: no slot change");
  CHECK(m->controls.layer() == LAYER_SYNTH, "LOAD released: back to the main layer");
  // Each slot is a complete sound: chord, voicing, table, envelope.
  int chord = m->controls.params().synth.chord;
  Press(m, SWITCH_LOAD, 60);
  CHECK(m->state.slot == (slot + 1) % 4, "LOAD tap: next slot");
  CHECK(m->controls.params().synth.voicing == 5 && m->controls.params().synth.chord == 0 &&
        m->controls.params().synth.table == 0, "the next slot has its own chord, spread and table");
  CHECK(LedGroup(m->frame, 1) == 1, "slot 2: orange LED 2");
  Press(m, SWITCH_LOAD, 60);
  Press(m, SWITCH_LOAD, 60);
  Press(m, SWITCH_LOAD, 60);
  CHECK(m->state.slot == slot && m->controls.params().synth.chord == chord &&
        m->controls.params().synth.table == 2 && m->controls.params().synth.voicing == 0,
        "back on slot 1: its chord, table and spread are still there");

  // MODE tap: green page 1 (delay). One steady green LED, nothing else.
  Press(m, SWITCH_MODE, 60);
  CHECK(m->state.fx_mode && m->state.fx_page == 0 && m->controls.layer() == LAYER_FX_1,
        "MODE tap from orange: green page 1");
  bool steady = true;
  for (int i = 0; i < 1000; ++i) {
    Step(m, 1);
    if (!(LedGroup(m->frame, 0) == 0 && LitCount(m->frame) == 1)) steady = false;
  }
  CHECK(steady, "green page 1: one steady green LED, nothing else");
  // Relative takeover: SIZE = feedback (stored 0.4), the knob sits near 0
  // from the engine screen. Cycling the pages re-parks it. Turning up moves
  // the value up from 0.4 at once, without a jump, and both reach the top
  // together. The page light stays steady (no blink).
  Press(m, SWITCH_MODE, 60); Press(m, SWITCH_MODE, 60);
  Press(m, SWITCH_MODE, 60); Press(m, SWITCH_MODE, 60);
  CHECK(m->state.fx_page == 0, "4 green pages wrap back to page 1");
  float stored = m->state.value[PARAM_DELAY_FEEDBACK];
  Step(m, 300);
  float knob_start = m->pot[POT_SIZE];
  bool steady_light = true, monotonic = true;
  float max_step = 0.0f, previous_value = stored;
  float value_at_mid = -1.0f;
  for (int i = 0; i <= 2000; ++i) {
    m->pot[POT_SIZE] = knob_start + (1.0f - knob_start) * static_cast<float>(i) / 2000.0f;
    Step(m, 1);
    if (!(LedGroup(m->frame, 0) == 0 && LitCount(m->frame) == 1)) steady_light = false;
    float v = m->state.value[PARAM_DELAY_FEEDBACK];
    if (v < previous_value - 1e-6f) monotonic = false;
    max_step = std::max(max_step, fabsf(v - previous_value));
    previous_value = v;
    if (i == 1000) value_at_mid = v;
  }
  Step(m, 200);
  float expected_mid = stored + (0.5f * (1.0f - knob_start)) * (1.0f - stored) / (1.0f - knob_start);
  CHECK(max_step < 0.006f, "relative takeover: no jump in level (largest step %.4f per ms)", max_step);
  CHECK(monotonic, "relative takeover: the value only moves the way the knob turns");
  CHECK(fabsf(value_at_mid - expected_mid) < 0.03f,
        "relative takeover: halfway up the value is %.3f (expected about %.3f)", value_at_mid, expected_mid);
  CHECK(m->state.value[PARAM_DELAY_FEEDBACK] > 0.99f, "value and knob reach the top together");
  CHECK(steady_light, "the page light stays steady while turning (no blink)");
  // From the end of travel on, the knob controls the value directly.
  Turn(m, POT_SIZE, 0.3f, 700);
  Step(m, 200);
  CHECK(fabsf(m->state.value[PARAM_DELAY_FEEDBACK] - 0.3f) < 0.02f,
        "after meeting, the knob sets the value directly (%.3f)", m->state.value[PARAM_DELAY_FEEDBACK]);
  // Turning down from a parked position scales the other way.
  Press(m, SWITCH_MODE, 60); Press(m, SWITCH_MODE, 60);
  Press(m, SWITCH_MODE, 60); Press(m, SWITCH_MODE, 60);
  Turn(m, POT_SIZE, 0.8f, 400);  // stored stays 0.3 (parked moves up from 0.3)
  float before_down = m->state.value[PARAM_DELAY_FEEDBACK];
  Turn(m, POT_SIZE, 0.0f, 1500);
  Step(m, 200);
  CHECK(before_down > 0.3f && m->state.value[PARAM_DELAY_FEEDBACK] < 0.005f,
        "turning down to the stop brings the value to 0 (from %.3f)", before_down);
  // POSITION = delay time on page 1.
  Turn(m, POT_POSITION, 0.0f, 800);
  Turn(m, POT_POSITION, 0.5f, 600);
  Step(m, 300);
  CHECK(fabsf(m->controls.delay_time_samples() / kSampleRate - 0.25f) < 0.01f,
        "page 1 POSITION = delay time (noon 250 ms, got %.3f s)",
        m->controls.delay_time_samples() / kSampleRate);
  // Back on the engine screen, POSITION selects chords; the delay time stays.
  Press(m, SWITCH_LOAD, 60);
  float time = m->controls.delay_time_samples();
  Turn(m, POT_POSITION, 0.0f, 600);
  Step(m, 200);
  CHECK(m->controls.delay_time_samples() == time, "delay time kept while POSITION picks chords (%.1f vs %.1f ms)",
        m->controls.delay_time_samples() / 32.0f, time / 32.0f);
  Press(m, SWITCH_MODE, 60);
  // Page 2 chorus: TEXTURE = mode (4 steps), BLEND = mix.
  Press(m, SWITCH_MODE, 60);
  CHECK(m->state.fx_page == 1 && m->controls.layer() == LAYER_FX_2, "MODE tap: green page 2 (chorus)");
  CHECK(LedGroup(m->frame, 1) == 0 && LitCount(m->frame) == 1, "green LED 2 only");
  Turn(m, POT_TEXTURE, 0.0f, 600);
  Turn(m, POT_TEXTURE, 1.0f, 1200);
  Turn(m, POT_BLEND, 0.0f, 600);
  Turn(m, POT_BLEND, 0.5f, 600);
  Step(m, 200);
  CHECK(m->controls.params().chorus.mode == CHORUS_MODE_ENSEMBLE, "chorus mode reaches ensemble");
  CHECK(fabsf(m->controls.params().chorus.mix - 0.5f) < 0.02f, "chorus mix on BLEND (%.3f)",
        m->controls.params().chorus.mix);
  // Page 3 reverb: DENSITY = tone, SIZE = decay.
  Press(m, SWITCH_MODE, 60);
  CHECK(m->state.fx_page == 2, "green page 3 (reverb)");
  Turn(m, POT_DENSITY, 0.0f, 800);
  Turn(m, POT_DENSITY, 0.8f, 800);
  Step(m, 200);
  CHECK(fabsf(m->controls.params().reverb.tone - 0.8f) < 0.02f, "reverb tone on DENSITY (%.3f)",
        m->controls.params().reverb.tone);
  // Page 4 master: POSITION = volume, BLEND = global dry/wet. A knob turned
  // while MODE is held changes no page and no octave lock.
  Press(m, SWITCH_MODE, 60);
  CHECK(m->state.fx_page == 3, "green page 4 (master)");
  m->button[SWITCH_MODE] = true;
  Turn(m, POT_POSITION, 1.0f, 800);
  Turn(m, POT_POSITION, 0.4f, 800);
  Step(m, 200);
  m->button[SWITCH_MODE] = false;
  Step(m, 50);
  CHECK(m->state.fx_page == 3 && !m->state.octave_lock,
        "knob turned while MODE held: no page change, no octave lock");
  CHECK(fabsf(m->controls.params().master.volume - 0.4f) < 0.02f, "master volume on POSITION (%.3f)",
        m->controls.params().master.volume);
  // LOAD tap from green: back to orange, same slot.
  Press(m, SWITCH_LOAD, 60);
  CHECK(!m->state.fx_mode && m->state.slot == slot, "LOAD tap from green: orange, same slot");
}

static void TestSwell(Module* m) {
  printf("[no glide: note changes fade out, then swell in with the attack]\n");
  Boot(m, false, false);
  Step(m, 1200);
  LegacySlots(m);
  Turn(m, POT_POSITION, 0.0f, 400);   // catch chord 1 (maj7)
  Step(m, 3000);
  Synth* synth = m->processor.mutable_synth();
  float before[kNumVoices];
  for (int v = 0; v < kNumVoices; ++v) before[v] = synth->voice_pitch()[v];
  // maj7 -> m7 (chord 6): the root and fifth are shared.
  Turn(m, POT_POSITION, 5.5f / 12.0f, 60);
  Step(m, 2);
  int changed = 0, kept = 0;
  bool shared_full = true;
  for (int v = 0; v < kNumVoices; ++v) {
    bool moves = fabsf(synth->voice_target()[v] - before[v]) > 0.01f;
    if (moves) ++changed; else { ++kept; if (synth->voice_gain()[v] < 0.999f) shared_full = false; }
  }
  CHECK(changed == 2 && kept == 2, "maj7 -> m7: 2 voices move, 2 shared (%d/%d)", changed, kept);
  CHECK(shared_full, "shared notes keep sounding at full level");
  bool pitch_jump_while_audible = false;
  float min_gain = 1.0f;
  int silent_at = -1, full_at = -1;
  for (int t = 0; t < 1500; ++t) {
    float pitch[kNumVoices];
    for (int v = 0; v < kNumVoices; ++v) pitch[v] = synth->voice_pitch()[v];
    Step(m, 1);
    for (int v = 0; v < kNumVoices; ++v) {
      // The pitch may only change at the end of a block whose gain ramp
      // reached zero.
      if (fabsf(synth->voice_pitch()[v] - pitch[v]) > 0.01f &&
          synth->voice_gain()[v] > 0.0f) {
        pitch_jump_while_audible = true;
      }
      if (fabsf(synth->voice_target()[v] - before[v]) > 0.01f) {
        min_gain = std::min(min_gain, synth->voice_gain()[v]);
        if (silent_at < 0 && synth->voice_gain()[v] == 0.0f) silent_at = t;
        if (silent_at >= 0 && full_at < 0 && synth->voice_gain()[v] >= 1.0f) full_at = t;
      }
    }
  }
  CHECK(!pitch_jump_while_audible, "pitch only changes while the voice is silent (no glide, no quack)");
  CHECK(silent_at >= 20 && silent_at <= 30, "fade out in ~25 ms (%d ms)", silent_at);
  float attack_ms = 1000.0f * ExpMap(m->state.slot_value[0][PARAM_ATTACK], 0.005f, 10.0f);
  CHECK(full_at > 0 && fabsf((full_at - silent_at) - attack_ms) < 0.1f * attack_ms + 3.0f,
        "swell back in over the attack time (%d ms vs %.0f ms)", full_at - silent_at, attack_ms);
  // Triggered mode with a long attack: a trigger on a new note must not
  // drop the new note in at the envelope's current level. Changed voices fade
  // out and swell in over the attack.
  m->state.slot_value[0][PARAM_ATTACK] = 0.8f;  // ~2.2 s
  float attack_ms_long = 1000.0f * ExpMap(0.8f, 0.005f, 10.0f);
  m->trigger_gate = true;
  m->state.slot_drone[0] = false;  // slot 1 triggered
  Step(m, 4000);  // gate held: the envelope is up (sustain)
  CHECK(synth->envelope() > 0.9f, "envelope up before the new note (%.2f)", synth->envelope());
  float old_pitch[kNumVoices];
  for (int v = 0; v < kNumVoices; ++v) old_pitch[v] = synth->voice_pitch()[v];
  // A sequencer step: gate low, new chord (9sus4), gate high again.
  m->trigger_gate = false;
  Step(m, 3);
  Turn(m, POT_POSITION, 9.5f / 12.0f, 20);
  m->trigger_gate = true;
  bool jumped_in = false;
  int full_at_long = -1;
  for (int t = 0; t < 4000; ++t) {
    Step(m, 1);
    for (int v = 0; v < kNumVoices; ++v) {
      bool moved = fabsf(synth->voice_pitch()[v] - old_pitch[v]) > 0.01f;
      if (moved && t < 200 && synth->voice_gain()[v] > 0.2f) jumped_in = true;
      if (moved && full_at_long < 0 && synth->voice_gain()[v] >= 1.0f) full_at_long = t;
    }
  }
  CHECK(!jumped_in, "triggered new note: changed voices do not jump in at the envelope level");
  CHECK(full_at_long > 0 && fabsf(full_at_long - attack_ms_long) < 0.1f * attack_ms_long + 40.0f,
        "triggered new note swells in over the attack (%d ms vs %.0f ms)", full_at_long, attack_ms_long);
  // After silence, with no TRIG gate for 2 s, a chord change fires the
  // envelope by itself: the new chord is set at once and the envelope does
  // the attack from silence.
  m->trigger_gate = false;
  Step(m, 15000);  // release to silence
  CHECK(synth->envelope() < 0.02f, "envelope released to silence (%.3f)", synth->envelope());
  m->state.slot_value[0][PARAM_CHORD] = 0.5f / 12.0f;
  Step(m, 2);
  bool snapped = true;
  for (int v = 0; v < kNumVoices; ++v) {
    if (fabsf(synth->voice_pitch()[v] - synth->voice_target()[v]) > 0.01f ||
        synth->voice_gain()[v] < 1.0f) snapped = false;
  }
  CHECK(snapped, "chord change after silence: the new chord is set at once");
  CHECK(synth->envelope() > 0.0f && synth->envelope() < 0.05f,
        "and the envelope starts its attack from silence (%.4f)", synth->envelope());
}

static void TestNoteTriggers(Module* m) {
  printf("[note-change triggers on triggered slots]\n");
  Boot(m, false, false);
  Step(m, 1200);
  Synth* synth = m->processor.mutable_synth();
  int fired = 0;
  auto run = [&](int ms) { for (int t = 0; t < ms; ++t) { Step(m, 1); if (m->controls.note_triggered()) ++fired; } };
  m->state.slot_value[0][PARAM_CHORD] = 3.5f / 12.0f;
  run(50);
  CHECK(fired == 1, "one chord change, one trigger (%d)", fired);
  fired = 0;
  m->state.slot_value[0][PARAM_VOICING] = 0.5f / 8.0f;
  run(50);
  m->state.slot_value[0][PARAM_TABLE] = 1.5f / 4.0f;
  run(50);
  CHECK(fired == 2, "voicing and table changes trigger too (%d)", fired);
  fired = 0;
  m->voct_volts = 7.0f / 12.0f;
  run(50);
  CHECK(fired == 1 && fabsf(m->controls.root() - 31.0f) < 0.01f, "a new V/OCT note triggers (%d)", fired);
  fired = 0;
  m->voct_volts = 7.3f / 12.0f;  // a wobble within the semitone
  run(50);
  CHECK(fired == 0, "a small V/OCT wobble does not (%d)", fired);
  m->voct_volts = 0.0f;
  run(50);
  fired = 0;
  m->state.slot_drone[1] = true;  // v1.0: every factory slot starts triggered
  Press(m, SWITCH_LOAD, 60);  // to slot 2 (drone): different chord, no trigger
  run(100);
  m->state.slot_value[1][PARAM_CHORD] = 8.5f / 12.0f;
  run(50);
  CHECK(fired == 0 && m->state.slot == 1, "slot changes and drone slots never trigger (%d)", fired);
  Press(m, SWITCH_LOAD, 60); Press(m, SWITCH_LOAD, 60); Press(m, SWITCH_LOAD, 60);
  run(100);
  fired = 0;
  // With gates on TRIG, the gates decide; 2 s after the last gate, chord
  // changes trigger again.
  m->trigger_gate = true; run(20); m->trigger_gate = false; run(20);
  int after_gate = fired;
  m->state.slot_value[0][PARAM_CHORD] = 9.5f / 12.0f;
  run(500);
  CHECK(fired == after_gate, "TRIG in use: chord changes do not trigger (%d)", fired - after_gate);
  run(1600);
  m->state.slot_value[0][PARAM_CHORD] = 1.5f / 12.0f;
  float peak = 0.0f;
  for (int t = 0; t < 50; ++t) { run(1); peak = std::max(peak, synth->envelope()); }
  CHECK(fired == after_gate + 1, "2 s after the last gate they do again (%d)", fired - after_gate);
  CHECK(peak > 0.99f, "and the stab sounds (peak %.2f)", peak);
}

static void TestGlide(Module* m) {
  printf("[glide]\n");
  Boot(m, false, false);
  Step(m, 1200);
  LegacySlots(m);
  Step(m, 3000);
  Synth* synth = m->processor.mutable_synth();
  float glide_x = logf(0.2f / 0.005f) / logf(400.0f);  // 200 ms
  m->state.value[PARAM_GLIDE] = glide_x;
  m->state.slot_value[0][PARAM_CHORD] = 5.5f / 12.0f;  // maj7 -> m7
  Step(m, 1);
  float start[kNumVoices], target[kNumVoices];
  for (int v = 0; v < kNumVoices; ++v) { start[v] = synth->voice_pitch()[v]; target[v] = synth->voice_target()[v]; }
  bool monotonic = true, full_gain = true;
  int at95 = -1;
  float previous[kNumVoices];
  for (int v = 0; v < kNumVoices; ++v) previous[v] = start[v];
  for (int t = 0; t < 600; ++t) {
    Step(m, 1);
    bool done = true;
    for (int v = 0; v < kNumVoices; ++v) {
      float p = synth->voice_pitch()[v];
      float d = target[v] - start[v];
      if (fabsf(d) < 0.01f) continue;
      if ((p - previous[v]) * d < -1e-5f) monotonic = false;
      if (synth->voice_gain()[v] < 0.999f) full_gain = false;
      if (fabsf(target[v] - p) > 0.05f * fabsf(d)) done = false;
      previous[v] = p;
    }
    if (done && at95 < 0) at95 = t;
  }
  CHECK(monotonic && full_gain, "glide: voices slide to the new notes at full level");
  CHECK(at95 > 160 && at95 < 240, "glide 200 ms: 95%% of the way at %d ms", at95);
  m->state.value[PARAM_GLIDE] = 0.0f;
  m->state.slot_value[0][PARAM_CHORD] = 0.5f / 12.0f;
  Step(m, 10);
  bool faded = false;
  for (int v = 0; v < kNumVoices; ++v) if (synth->voice_gain()[v] < 0.999f) faded = true;
  CHECK(faded, "glide off: changed voices fade and swell as before");
  // The PITCH noon note is a setting.
  static Config c2 = kDefaultConfig;
  c2.root_at_noon = 36;
  Boot(m, false, false, &c2);
  Step(m, 1200);
  CHECK(fabsf(m->controls.root() - 36.0f) < 0.01f, "setup with noon = C2: root %.2f", m->controls.root());
}

static void TestBootIndication(Module* m) {
  printf("[boot indication]\n");
  Boot(m, false, false);
  Step(m, 320);
  CHECK(CountLit(m->frame, 0) == 3, "green fill in progress (3 LEDs at 320 ms, got %d)",
        CountLit(m->frame, 0));
  Step(m, 400);
  CHECK(CountLit(m->frame, 0) == 4, "all four green: booted correctly");
  Boot(m, false, false, &kDefaultConfig, BOOT_DEFAULTS);
  Step(m, 720);
  CHECK(CountLit(m->frame, 1) == 4, "defaults in use: all four orange");
  Boot(m, false, false, &kDefaultConfig, BOOT_IMAGE_ERROR);
  Step(m, 10);
  CHECK(CountLit(m->frame, 2) == 4, "image mismatch: all four red");
  Step(m, 1500);
  CHECK(m->ui.mode() == UI_MODE_SPLASH, "image mismatch shown for 3 s");
  Step(m, 1600);
  CHECK(m->ui.mode() == UI_MODE_NORMAL, "then the module runs");
}

static void TestImageCheck() {
  printf("[firmware image check (footer)]\n");
  static uint8_t flash[70000];
  stmlib::Random::Seed(99);
  const uint32_t kLength = 65536;
  for (uint32_t i = 0; i < kLength; ++i) flash[i] = stmlib::Random::GetWord() & 0xff;
  uint32_t crc = Crc32Update(0, flash, kConfigOffset);
  crc = Crc32Update(crc, flash + kSetupAreaEnd, kLength - kSetupAreaEnd);
  ImageFooter* footer = reinterpret_cast<ImageFooter*>(flash + kLength);
  footer->magic = kImageMagic;
  footer->length = kLength;
  footer->crc = crc;
  footer->crc_inverse = ~crc;
  CHECK(VerifyImage(flash, footer), "intact image verifies");
  flash[kConfigOffset + 10] ^= 0x40;
  CHECK(VerifyImage(flash, footer), "config edits (configurator) do not break the check");
  flash[kDxUserBankDataOffset + 1234] ^= 0x22;
  CHECK(VerifyImage(flash, footer), "user DX7 bank edits (setup area) do not break the check");
  flash[0x100] ^= 0x01;
  CHECK(!VerifyImage(flash, footer), "the boot stub stays covered");
  flash[0x100] ^= 0x01;
  flash[40000] ^= 0x01;
  CHECK(!VerifyImage(flash, footer), "a single flipped bit is detected");
  flash[40000] ^= 0x01;
  footer->length = kLength - 4;
  CHECK(!VerifyImage(flash, footer), "footer at the wrong place is rejected");
}

static void TestClock(Module* m) {
  printf("[POSITION on green page 1: free delay time, clock sync, note values, clock loss]\n");
  Boot(m, false, false);
  Step(m, 1200);
  Press(m, SWITCH_MODE, 60);  // green page 1
  Turn(m, POT_POSITION, 1.0f, 500);  // catch the stored time (0.62)
  Turn(m, POT_POSITION, 0.5f, 300);
  for (int i = 0; i <= 200; ++i) { m->pot[POT_POSITION] = 0.5f - 0.0025f * i; Step(m, 1); }
  Step(m, 300);
  float t0 = m->controls.delay_time_samples() / kSampleRate;
  for (int i = 0; i <= 400; ++i) { m->pot[POT_POSITION] = 0.0025f * i; Step(m, 1); }
  Step(m, 300);
  float t1 = m->controls.delay_time_samples() / kSampleRate;
  CHECK(fabsf(t0 - 0.02f) < 0.003f, "free time min 20 ms (%.3f s)", t0);
  for (int i = 0; i <= 200; ++i) { m->pot[POT_POSITION] = 1.0f - 0.0025f * i; Step(m, 1); }
  Step(m, 300);
  float t_noon = m->controls.delay_time_samples() / kSampleRate;
  CHECK(fabsf(t_noon - 0.25f) < 0.01f, "noon = 250 ms (%.3f s)", t_noon);
  for (int i = 0; i <= 200; ++i) { m->pot[POT_POSITION] = 0.5f - 0.0025f * i; Step(m, 1); }
  Step(m, 300);
  CHECK(t1 > 1.19f && t1 < 1.22f, "free time max ~1.2 s (%.3f s)", t1);
  CHECK(!m->controls.clocked(), "no clock detected without pulses");

  // 120 BPM clock (500 ms, 10 ms pulses, 5 V) into the POSITION jack.
  m->pot[POT_POSITION] = (8.5f) / 12.0f;  // 1/4 note bin
  int ms = 0;
  auto run_clock = [&](int period, int duration) {
    for (int i = 0; i < duration; ++i, ++ms) {
      m->position_cv_volts = (ms % period) < 10 ? 5.0f : 0.0f;
      Step(m, 1);
    }
  };
  run_clock(500, 1600);
  CHECK(m->controls.clocked(), "clock detected after 2 intervals");
  float expected = 0.5f * kSampleRate;  // quarter note at 120 BPM
  CHECK(fabsf(m->controls.delay_time_samples() - expected) < 0.01f * expected,
        "1/4 at 120 BPM = 500 ms (got %.1f ms)", m->controls.delay_time_samples() / 32.0f);
  CHECK(fabsf(m->controls.position_knob() - 8.5f / 12.0f) < 0.01f,
        "knob reading unaffected by 5 V pulses (%.3f)", m->controls.position_knob());
  // Turn the knob while clocked: 12 note values.
  int values_seen = 0;
  int last_index = -1;
  for (int k = 0; k < 12; ++k) {
    m->pot[POT_POSITION] = (static_cast<float>(k) + 0.5f) / 12.0f;
    run_clock(500, 600);
    float beats = m->controls.delay_time_samples() / (0.5f * kSampleRate);
    int index = m->controls.note_value_index();
    if (index != last_index) { ++values_seen; last_index = index; }
    float want = static_cast<float>(kDefaultConfig.note_value_milli[k]) / 1000.0f;
    float folded = want;
    while (folded * 0.5f * kSampleRate > m->processor.max_delay()) folded *= 0.5f;
    CHECK(fabsf(beats - folded) < 0.02f * folded, "note value %d: %.3f beats, want %.3f", k, beats, folded);
  }
  CHECK(values_seen == 12, "12 note values reachable (%d)", values_seen);
  // 90 BPM, 1/8 dotted.
  m->pot[POT_POSITION] = 7.5f / 12.0f;
  run_clock(667, 3000);
  float dotted_eighth = 0.75f * 0.667f * kSampleRate;
  CHECK(fabsf(m->controls.delay_time_samples() - dotted_eighth) < 0.02f * dotted_eighth,
        "1/8. at 90 BPM = 500 ms (got %.1f ms)", m->controls.delay_time_samples() / 32.0f);
  // Clock stops -> back to free time after ~2 periods.
  m->position_cv_volts = 0.0f;
  Step(m, 1600);
  CHECK(!m->controls.clocked(), "clock loss detected -> free time");
  // A DC step (patching a constant voltage) is not a clock.
  m->position_cv_volts = 3.0f;
  Step(m, 3000);
  CHECK(!m->controls.clocked(), "constant voltage is not mistaken for a clock");
  m->position_cv_volts = 0.0f;
  Step(m, 100);
}

static void TestButtonsAndGates(Module* m) {
  printf("[buttons, combos, gates, drone/trigger]\n");
  Boot(m, false, false);
  Step(m, 1200);
  Press(m, SWITCH_FREEZE, 60);
  CHECK(m->state.reverse && !m->state.freeze, "FREEZE tap: reverse delay on");
  CHECK(m->controls.params().delay.reverse, "delay runs in reverse");
  CHECK(m->frame.freeze, "FREEZE LED on while reversed");
  Press(m, SWITCH_FREEZE, 60);
  CHECK(!m->state.reverse && !m->frame.freeze, "FREEZE tap again: forward, LED off");
  m->freeze_gate = true;
  Step(m, 20);
  CHECK(m->state.freeze && m->controls.params().reverb.freeze, "FREEZE jack high: effects frozen");
  m->freeze_gate = false;
  Step(m, 20);
  CHECK(!m->state.freeze, "FREEZE jack low: released");
  CHECK(m->state.slot == 0 && !m->state.slot_drone[0], "slot 1 starts triggered");
  Press(m, SWITCH_FREEZE, 1100);
  CHECK(m->state.slot_drone[0] && !m->state.reverse && !m->state.slot_drone[1] &&
        !m->state.slot_drone[2] && !m->state.slot_drone[3],
        "FREEZE hold 1 s: slot 1 to drone, other slots and reverse untouched");
  Press(m, SWITCH_FREEZE, 1100);
  CHECK(!m->state.slot_drone[0], "FREEZE hold again: slot 1 back to triggered");
  Press(m, SWITCH_LOAD, 60);
  Press(m, SWITCH_FREEZE, 1100);
  CHECK(m->state.slot == 1 && m->state.slot_drone[1] && !m->state.slot_drone[0],
        "on slot 2, FREEZE hold switches slot 2 only");
  Press(m, SWITCH_FREEZE, 1100);
  Press(m, SWITCH_LOAD, 60); Press(m, SWITCH_LOAD, 60); Press(m, SWITCH_LOAD, 60);
  Press(m, SWITCH_LOAD, 1600);
  CHECK(m->state.slot == 0, "LOAD hold alone: no slot change");
  // FREEZE + LOAD = save, neither individual action fires.
  bool freeze_before = m->state.reverse;
  int slot_before = m->state.slot;
  m->button[SWITCH_FREEZE] = true; Step(m, 100);
  m->button[SWITCH_LOAD] = true; Step(m, 100);
  m->button[SWITCH_FREEZE] = false; m->button[SWITCH_LOAD] = false; Step(m, 50);
  CHECK(m->ui.TakeRequest() == UI_REQUEST_SAVE_STATE, "FREEZE + LOAD requests a save");
  CHECK(m->state.reverse == freeze_before && m->state.slot == slot_before,
        "combo does not also toggle freeze or the engine");
  // TRIG plays triggered slots; a drone slot keeps droning (its mode is its
  // own setting now).
  Step(m, 1500);
  m->state.slot_drone[0] = true;
  m->trigger_gate = true; Step(m, 5); m->trigger_gate = false; Step(m, 5);
  CHECK(m->state.slot_drone[0], "a TRIG pulse leaves a drone slot in drone mode");
  CHECK(m->processor.mutable_synth()->envelope() > 0.5f && m->controls.params().synth.drone,
        "the drone keeps sounding through TRIG pulses");
  // Persistence round trip (all four slots).
  m->state.slot_value[2][PARAM_ATTACK] = 0.11f;
  m->state.slot_value[3][PARAM_VOICING] = 0.93f;
  m->state.fx_mode = true;
  m->state.fx_page = 2;
  m->state.reverse = true;
  Poly4Persistent record;
  PackPersistent(m->state, m->chord_cv, 0, &record);
  PanelState restored = m->state;
  memset(&restored, 0, sizeof(restored));
  ChordCvCalibration cv;
  CHECK(UnpackPersistent(record, &restored, &cv), "state record unpacks");
  m->state.slot_drone[1] = false; m->state.slot_drone[3] = true;
  PackPersistent(m->state, m->chord_cv, 0, &record);
  CHECK(UnpackPersistent(record, &restored, &cv), "state record unpacks");
  bool modes = true;
  for (int sl = 0; sl < kNumSlots; ++sl) modes = modes && restored.slot_drone[sl] == m->state.slot_drone[sl];
  CHECK(restored.slot == m->state.slot && restored.reverse && modes &&
        restored.fx_mode && restored.fx_page == 2,
        "state round trip, play mode per slot included");
  // A v0.8 save (record v3: one drone flag) loads with that mode on every slot.
  {
    Poly4Persistent old_record = record;
    old_record.version = 3;
    for (int sl = 0; sl < kNumSlots; ++sl) old_record.slot_value[sl][kSlotDroneByte] = 0;
    old_record.flags |= 2;
    PanelState o;
    memset(&o, 0, sizeof(o));
    CHECK(UnpackPersistent(old_record, &o, &cv) && o.slot_drone[0] && o.slot_drone[1] &&
          o.slot_drone[2] && o.slot_drone[3], "v0.8 save with drone on: every slot drones");
    old_record.flags &= ~2;
    CHECK(UnpackPersistent(old_record, &o, &cv) && !o.slot_drone[0] && !o.slot_drone[3],
          "v0.8 save in triggered mode: every slot triggered");
    CHECK(fabsf(o.slot_value[2][PARAM_ATTACK] - 0.11f) < 0.003f, "v0.8 save keeps its sounds");
  }
  bool slots_ok = true;
  for (int sl = 0; sl < kNumSlots; ++sl) {
    for (int p = 0; p < kNumSlotParams; ++p) {
      if (fabsf(restored.slot_value[sl][p] - m->state.slot_value[sl][p]) > 0.5f / 255.0f + 1e-6f) {
        slots_ok = false;
      }
    }
  }
  CHECK(slots_ok, "every slot's engine settings survive save/load");
  // v0.8 starting-values switch (config defaults_id).
  {
    Config cfg = kDefaultConfig;
    ChordCvCalibration saved_cv = m->chord_cv;
    saved_cv.calibrated = true; saved_cv.gain = 0.083f; saved_cv.zero_volt_adc = 0.51f;
    PanelState s;
    memset(&s, 0, sizeof(s));
    ChordCvCalibration cv = saved_cv;
    Poly4Persistent old_save;  // a v0.7 save: id 0
    PackPersistent(m->state, saved_cv, 0, &old_save);
    CHECK(SavedDefaultsId(old_save) == 0, "saves without an id read as 0");
    cfg.defaults_id = 0;
    CHECK(LoadPanelState(cfg, old_save, &s, &cv) == LOAD_SAVED_STATE &&
          fabsf(s.slot_value[2][PARAM_ATTACK] - 0.11f) < 0.003f,
          "id 0 (keep): the saved sounds load");
    cfg.defaults_id = 0x5a3c;
    cfg.param_default[PARAM_DELAY_MIX] = 200;
    cv.calibrated = false;
    LoadResult r = LoadPanelState(cfg, old_save, &s, &cv);
    CHECK(r == LOAD_NEW_DEFAULTS, "new id: start from the setup's values");
    CHECK(fabsf(s.value[PARAM_DELAY_MIX] - 200.0f / 255.0f) < 1e-4f &&
          fabsf(s.slot_value[2][PARAM_ATTACK] - cfg.slot_param[2][PARAM_ATTACK] / 255.0f) < 1e-4f,
          "new id: values come from the setup, not the old save");
    CHECK(s.reverse == false && s.slot == 0, "new id: panel starts fresh");
    CHECK(cv.calibrated && fabsf(cv.gain - 0.083f) < 1e-6f,
          "new id: chord-CV calibration is kept");
    Poly4Persistent new_save;
    PanelState changed = m->state;
    changed.value[PARAM_DELAY_MIX] = 0.9f;
    PackPersistent(changed, saved_cv, cfg.defaults_id, &new_save);
    CHECK(SavedDefaultsId(new_save) == 0x5a3c, "a save records the setup's id");
    CHECK(LoadPanelState(cfg, new_save, &s, &cv) == LOAD_SAVED_STATE &&
          fabsf(s.value[PARAM_DELAY_MIX] - 0.9f) < 0.003f,
          "after saving, the saved sounds load again");
    cfg.defaults_id = 0;
    CHECK(LoadPanelState(cfg, new_save, &s, &cv) == LOAD_SAVED_STATE,
          "a later 'keep' setup keeps that save");
    Poly4Persistent junk;
    memset(&junk, 0xff, sizeof(junk));
    CHECK(LoadPanelState(cfg, junk, &s, &cv) == LOAD_INVALID &&
          fabsf(s.value[PARAM_DELAY_MIX] - cfg.param_default[PARAM_DELAY_MIX] / 255.0f) < 1e-4f,
          "an erased record gives defaults");
  }
  bool values_ok = true;
  for (int p = kNumSlotParams; p < PARAM_LAST; ++p) {
    if (fabsf(restored.value[p] - m->state.value[p]) > 0.5f / 255.0f + 1e-6f) values_ok = false;
  }
  CHECK(values_ok, "parameter values survive save/load (8-bit)");
}

// v1.1 dual boot: MODE + LOAD held 3 s asks main() to start the other
// firmware (Rain), with the lights filling red; nothing else fires.
static void TestDualBootSwitch(Module* m) {
  printf("[dual boot: MODE + LOAD]\n");
  Boot(m, false, false);
  m->ui.set_other_firmware(true, 2);
  Step(m, 1200);
  int slot_before = m->state.slot;
  bool fx_before = m->state.fx_mode;
  m->button[SWITCH_MODE] = true; Step(m, 40);
  m->button[SWITCH_LOAD] = true; Step(m, 1000);
  bool red_fill = m->frame.red[0] == 255 && m->frame.red[1] == 255 &&
      m->frame.green[0] == 0 && m->frame.red[3] == 0;
  CHECK(red_fill, "after 1 s: lights 1-2 red (Rain), filling");
  CHECK(!m->state.load_held, "LOAD's second layer is off during the combo");
  Step(m, 700);
  CHECK(!m->state.octave_lock, "MODE held past 1.5 s: no octave lock");
  CHECK(m->ui.TakeRequest() == UI_REQUEST_NONE, "no request before 3 s");
  Step(m, 1400);
  CHECK(m->ui.TakeRequest() == UI_REQUEST_SWITCH_FIRMWARE, "3 s: switch requested");
  bool all_red = true;
  for (int i = 0; i < 4; ++i) {
    all_red = all_red && m->frame.red[i] == 255 && m->frame.green[i] == 0;
  }
  CHECK(all_red, "all four lights red while Rain starts");
  m->button[SWITCH_MODE] = false; m->button[SWITCH_LOAD] = false; Step(m, 50);
  CHECK(m->state.slot == slot_before && m->state.fx_mode == fx_before &&
        !m->state.octave_lock, "no tap or long press fired");

  // Released early: nothing happens.
  Boot(m, false, false);
  m->ui.set_other_firmware(true, 2);
  Step(m, 1200);
  m->button[SWITCH_LOAD] = true; Step(m, 30);
  m->button[SWITCH_MODE] = true; Step(m, 2000);
  m->button[SWITCH_MODE] = false; Step(m, 2000);
  m->button[SWITCH_LOAD] = false; Step(m, 50);
  CHECK(m->ui.TakeRequest() == UI_REQUEST_NONE && m->state.slot == 0 &&
        !m->state.fx_mode, "released after 2 s: no switch, no tap");

  // No other firmware: two red blinks, no request.
  Boot(m, false, false);
  m->ui.set_other_firmware(false, 2);
  Step(m, 1200);
  m->button[SWITCH_MODE] = true; m->button[SWITCH_LOAD] = true; Step(m, 1500);
  CHECK(m->frame.red[1] == 0 && m->frame.red[2] == 0,
        "no Rain: the lights do not fill");
  Step(m, 1600);
  CHECK(m->ui.TakeRequest() == UI_REQUEST_NONE, "no Rain: nothing requested");
  bool blink_red = m->frame.red[0] == 255 && m->frame.red[3] == 255 &&
      m->frame.green[0] == 0;
  CHECK(blink_red, "no Rain: red blink");
  m->button[SWITCH_MODE] = false; m->button[SWITCH_LOAD] = false; Step(m, 50);
}

static void TestCalibration(Module* m) {
  printf("[calibration: power-on + LOAD, C1 then C3, chord CV via mult]\n");
  Boot(m, true, false);
  CHECK(m->ui.mode() == UI_MODE_CALIBRATION_1, "LOAD held at power-on -> calibration");
  Step(m, 200);
  // Release the boot press: must not count as the C1 confirmation.
  CHECK(m->ui.mode() == UI_MODE_CALIBRATION_1, "boot press ignored");
  m->voct_volts = 1.0f; m->cv_volts[0] = 1.0f; Step(m, 100);
  Press(m, SWITCH_LOAD, 60);
  CHECK(m->ui.mode() == UI_MODE_CALIBRATION_2, "C1 recorded");
  m->voct_volts = 3.0f; m->cv_volts[0] = 3.0f; Step(m, 100);
  Press(m, SWITCH_LOAD, 60);
  CHECK(m->ui.TakeRequest() == UI_REQUEST_SAVE_CALIBRATION, "C3 recorded, save requested");
  CHECK(m->chord_cv.calibrated, "chord CV calibrated from the mult");
  CHECK(fabsf(m->chord_cv.gain - 0.1f) < 0.002f, "chord CV gain %.4f", m->chord_cv.gain);
  Step(m, 1200);
  CHECK(m->ui.mode() == UI_MODE_NORMAL, "back to normal");
  m->voct_volts = 2.0f; Step(m, 50);
  CHECK(fabsf(m->controls.root() - 48.0f) < 0.01f, "after calibration: +2 V = C3 (%.2f)", m->controls.root());
  // Chord select by semitone through SIZE CV (C=chord 1 ... B=chord 12).
  m->voct_volts = 0.0f;
  LegacySlots(m);
  Step(m, 600);
  bool all = true;
  for (int s = 0; s < 24; ++s) {
    m->cv_volts[0] = static_cast<float>(s) / 12.0f;
    Step(m, 30);
    if (m->controls.params().synth.chord != s % 12) all = false;
  }
  CHECK(all, "SIZE CV semitones 0..23 select chords 1..12 (wrapping)");
  // Failed calibration keeps the old data.
  Boot(m, true, false);
  float scale = m->calibration.pitch_scale;
  Step(m, 100);
  m->voct_volts = 1.0f; Step(m, 50); Press(m, SWITCH_LOAD, 60);
  m->voct_volts = 1.0f; Step(m, 50); Press(m, SWITCH_LOAD, 60);  // no change: bad
  CHECK(m->ui.mode() == UI_MODE_PANIC, "implausible calibration -> red LEDs");
  CHECK(m->calibration.pitch_scale == scale, "failed calibration changes nothing");
  CHECK(m->ui.TakeRequest() == UI_REQUEST_NONE, "nothing saved");
}

static void TestFreezeAndDelay() {
  printf("[tape delay: freeze loop is bit-exact, patterns finite, time changes]\n");
  static uint8_t buffer[38912 * 3];
  static TapeDelay delay;
  delay.Init(buffer, sizeof(buffer));
  DelayParams p;
  p.time = 8000.0f; p.feedback = 0.5f; p.reverse = false;
  p.mix = 1.0f; p.tone = 0.5f; p.wow = 0.6f; p.freeze = false;
  StereoFrame io[kBlockSize];
  stmlib::Random::Seed(7);
  for (int b = 0; b < 1000; ++b) {
    for (size_t n = 0; n < kBlockSize; ++n) {
      io[n].l = 0.5f * (stmlib::Random::GetFloat() - 0.5f);
      io[n].r = 0.5f * (stmlib::Random::GetFloat() - 0.5f);
    }
    delay.Process(p, io, kBlockSize);
  }
  p.freeze = true;
  std::vector<float> out;
  for (int b = 0; b < 2000; ++b) {
    for (size_t n = 0; n < kBlockSize; ++n) { io[n].l = 0.3f; io[n].r = -0.3f; }
    delay.Process(p, io, kBlockSize);
    for (size_t n = 0; n < kBlockSize; ++n) out.push_back(io[n].l);
  }
  // With mix = 1 the output is the loop: x[n] == x[n - 8000] exactly.
  int mismatches = 0;
  for (size_t i = 8000 + 2000; i < out.size(); ++i) {
    if (out[i] != out[i - 8000]) ++mismatches;
  }
  CHECK(mismatches == 0, "frozen loop repeats exactly (%d mismatches)", mismatches);
  p.freeze = false;
  bool finite = true;
  float peak = 0.0f;
  for (int pattern = 0; pattern < 2; ++pattern) {
    p.reverse = pattern == 1;
    p.feedback = 1.0f;  // maximum: saturates, must stay bounded
    for (int b = 0; b < 3000; ++b) {
      p.time = 2000.0f + 1500.0f * static_cast<float>((b / 300) % 5);
      for (size_t n = 0; n < kBlockSize; ++n) {
        io[n].l = b < 100 ? 0.5f * (stmlib::Random::GetFloat() - 0.5f) : 0.0f;
        io[n].r = io[n].l;
      }
      delay.Process(p, io, kBlockSize);
      for (size_t n = 0; n < kBlockSize; ++n) {
        if (!std::isfinite(io[n].l) || !std::isfinite(io[n].r)) finite = false;
        if (fabsf(io[n].l) > peak) peak = fabsf(io[n].l);
      }
    }
  }
  CHECK(finite, "ping-pong and reverse finite at maximum feedback with time changes");
  CHECK(peak <= 1.01f, "self-oscillation bounded by the loop saturator (peak %.2f)", peak);
  // Clean setting: the same without wow.
  p.wow = 0.0f;
  peak = 0.0f;
  for (int b = 0; b < 3000; ++b) {
    for (size_t n = 0; n < kBlockSize; ++n) {
      io[n].l = b < 100 ? 0.5f * (stmlib::Random::GetFloat() - 0.5f) : 0.0f;
      io[n].r = io[n].l;
    }
    delay.Process(p, io, kBlockSize);
    for (size_t n = 0; n < kBlockSize; ++n) {
      if (!std::isfinite(io[n].l)) finite = false;
      if (fabsf(io[n].l) > peak) peak = fabsf(io[n].l);
    }
  }
  CHECK(finite && peak <= 1.01f, "clean delay at maximum feedback bounded (peak %.2f)", peak);
}

static void TestConfig() {
  printf("[config block: CRC, validation, fallback]\n");
  Config c = kDefaultConfig;
  c.crc = Crc32(&c, offsetof(Config, crc));
  CHECK(c.magic == kConfigMagic && c.size == sizeof(Config), "header");
  Config bad = c;
  bad.chord_table[0][0][1] += 1;  // corrupt without fixing the CRC
  CHECK(Crc32(&bad, offsetof(Config, crc)) != bad.crc, "CRC detects a change");
  CHECK(sizeof(Config) == 640, "layout size 640 (format 5)");
  CHECK(offsetof(Config, crc) == 636, "crc at offset 636");
  CHECK(kDefaultConfig.version == 5 && kDefaultConfig.root_at_noon == 24, "format 5, PITCH noon = C1");
  CHECK(kDefaultConfig.slot_engine[3] == ENGINE_DX && kDefaultConfig.slot_bank[3] == 4 &&
        kDefaultConfig.slot_wave[0] == STRINGS_WAVE_SAW && kDefaultConfig.slot_strum[3] == 0,
        "v1.0 slot options: slot 4 DX7 keys bank, saw strings, no strum");
  Config bad_bank = c;
  bad_bank.slot_bank[2] = kNumDxBanks;
  bad_bank.crc = Crc32(&bad_bank, offsetof(Config, crc));
  CHECK(!ConfigIsValid(bad_bank), "a bank index past the 8 banks is rejected");
  Config bad_wave = c;
  bad_wave.slot_wave[1] = STRINGS_WAVE_LAST;
  bad_wave.crc = Crc32(&bad_wave, offsetof(Config, crc));
  CHECK(!ConfigIsValid(bad_wave), "an unknown Strings waveform is rejected");
  CHECK(kDefaultConfig.layer_map[LAYER_FX_4][KNOB_SIZE] == PARAM_GLIDE &&
        kDefaultConfig.param_default[PARAM_GLIDE] == 0, "Master page SIZE = glide, off by default");
  Config low = c;
  low.root_at_noon = 11;
  low.crc = Crc32(&low, offsetof(Config, crc));
  CHECK(!ConfigIsValid(low) && ConfigIsValid(c), "noon pitch below C0 is rejected");
}

// --- v1.0: DX7 engine --------------------------------------------------------

static void SetUserBanks(uint8_t* area, int valid_mask, const uint8_t* const* data) {
  memset(area, 0, kSetupAreaEnd);
  DxUserBankHeader* h = reinterpret_cast<DxUserBankHeader*>(area + kDxUserBanksOffset);
  h->magic = kDxUserBanksMagic;
  h->version = 1;
  h->count = kNumUserBanks;
  for (int u = 0; u < kNumUserBanks; ++u) {
    uint8_t* bank = area + kDxUserBankDataOffset + u * kUserBankSize;
    if (data[u]) memcpy(bank, data[u], kUserBankSize);
    h->entry[u].crc = Crc32(bank, kUserBankSize) ^ ((valid_mask >> u) & 1 ? 0 : 1);
    snprintf(h->entry[u].name, sizeof(h->entry[u].name), "user %d", u + 1);
  }
  h->crc = Crc32(h, offsetof(DxUserBankHeader, crc));
}

static void TestDx(Module* m) {
  printf("[v1.0 DX7 engine: factory slot 4, strikes, voices, strum, user banks]\n");
  Boot(m, false, false);
  Step(m, 1200);
  for (int i = 0; i < 3; ++i) Press(m, SWITCH_LOAD, 60);
  Synth* s = m->processor.mutable_synth();
  Step(m, 60);
  CHECK(m->state.slot == 3 && s->engine() == ENGINE_DX, "slot 4 plays the DX7 engine");
  CHECK(s->dx().patch_index() == 0 &&
        memcmp(s->dx().patch().name, "E.PIANO 1 ", 10) == 0,
        "slot 4 starts on voice 1 of bank 5, E.PIANO 1");
  Step(m, 100);
  CHECK(s->envelope() < 0.001f, "triggered DX7 slot is silent before a trigger (envelope %.4f)",
        s->envelope());
  m->record = true;

  // A 5 ms trigger strikes the four voices at once and plays the patch.
  m->audio_l.clear();
  m->trigger_gate = true;
  int struck = 0;
  for (int t = 0; t < 10; ++t) {
    Step(m, 1);
    if (t == 4) m->trigger_gate = false;
    int n = 0;
    for (int v = 0; v < 4; ++v) n += s->last_strike()[v];
    if (n == 4) ++struck;
  }
  CHECK(struck == 1, "a trigger strikes all four voices in one block");
  Step(m, 590);
  float early = Db(Rms(std::vector<float>(m->audio_l.begin(), m->audio_l.begin() + 32 * 150), 0));
  CHECK(early > -40.0f, "the flute sounds after a 5 ms trigger (first 150 ms: %.1f dB)", early);
  CHECK(!m->nonfinite, "DX7: finite output");

  // TIMBRE picks the voice from the bank (32 steps, with hysteresis).
  m->state.slot_value[3][PARAM_TIMBRE] = 5.5f / 32.0f;
  Step(m, 200);
  CHECK(s->dx().patch_index() == 5, "TIMBRE 5.5/32 selects voice 6 (got %d)", s->dx().patch_index() + 1);
  m->state.slot_value[3][PARAM_TIMBRE] = 5.95f / 32.0f;
  Step(m, 200);
  CHECK(s->dx().patch_index() == 5, "hysteresis: no flicker at the step edge");

  // Drone: a chord change strikes only the voices whose note changed
  // (maj9 -> add9 in the Lush table moves one note).
  m->state.slot_drone[3] = true;
  m->state.slot_value[3][PARAM_CHORD] = 1.5f / 12.0f;
  Step(m, 300);
  m->state.slot_value[3][PARAM_CHORD] = 2.5f / 12.0f;
  int strikes = 0;
  for (int t = 0; t < 300; ++t) {
    Step(m, 1);
    for (int v = 0; v < 4; ++v) strikes += s->last_strike()[v];
  }
  CHECK(strikes == 1, "drone: maj9 -> add9 strikes the one moved voice (%d strikes)", strikes);
  m->state.slot_drone[3] = false;
  m->record = false;

  // Strum: the four strings strike low to high, 80 ms apart at full strum.
  static Config strum_config;
  strum_config = kDefaultConfig;
  strum_config.slot_strum[3] = 255;
  Boot(m, false, false, &strum_config);
  Step(m, 1200);
  for (int i = 0; i < 3; ++i) Press(m, SWITCH_LOAD, 60);
  Step(m, 300);
  m->trigger_gate = true;
  int t = 0;
  int at[4];
  for (int v = 0; v < 4; ++v) at[v] = -1;
  for (; t < 400; ++t) {
    Step(m, 1);
    if (t == 5) m->trigger_gate = false;
    for (int v = 0; v < 4; ++v) {
      if (s->last_strike()[v] && at[v] < 0) at[v] = t;
    }
  }
  int order[4] = { 0, 1, 2, 3 };
  const float* target = s->voice_target();
  std::sort(order, order + 4, [&](int a, int b) { return target[a] < target[b]; });
  bool ok = at[order[0]] >= 0;
  for (int k = 1; k < 4; ++k) {
    ok = ok && at[order[k]] - at[order[k - 1]] == 80;
  }
  CHECK(ok, "full strum: low to high, 80 ms apart (%d %d %d %d ms)",
        at[order[0]], at[order[1]], at[order[2]], at[order[3]]);

  // User banks from the setup area; a bad CRC falls back to the built-in bank.
  static uint8_t area[kSetupAreaEnd];
  const uint8_t* data[3] = { kDxBuiltInBanks[2], kDxBuiltInBanks[0], NULL };
  SetUserBanks(area, 0x1, data);
  InitDxBanks(area);
  CHECK(DxBank(5) == area + kDxUserBankDataOffset, "a valid user bank is used");
  CHECK(DxBank(6) == kDxBuiltInBanks[1] && DxBank(7) == kDxBuiltInBanks[2],
        "a user bank with a bad CRC, or an empty one, falls back to a built-in bank");
  area[kDxUserBankDataOffset + 77] ^= 1;
  InitDxBanks(area);
  CHECK(DxBank(5) == kDxBuiltInBanks[0], "a corrupted user bank is not used");
  memset(area, 0, sizeof(area));
  InitDxBanks(area);
  CHECK(DxBank(1) == kDxBuiltInBanks[1] && DxBank(3) == kDxBuiltInBanks[3] &&
        DxBank(4) == kDxBuiltInBanks[4] && DxBank(5) == kDxBuiltInBanks[0],
        "no user banks: built-in banks everywhere");
}

// --- v1.0: slot changes, DX7 brass, Strings waveforms ------------------------

static void TestSlotEntry(Module* m) {
  printf("[v1.0 slot changes: a triggered slot never sounds on its own; DX7 brass on slot 2]\n");
  Boot(m, false, false);
  Step(m, 1200);
  Synth* s = m->processor.mutable_synth();
  // A held chord on slot 1 (drone), then to slot 2 (triggered choir), then
  // slot 3 (triggered DX7).
  m->state.slot_drone[0] = true;
  Step(m, 1500);
  CHECK(s->envelope() > 0.9f, "slot 1 drone: sounding");
  m->button[SWITCH_LOAD] = true;
  Step(m, 60);
  m->button[SWITCH_LOAD] = false;
  Step(m, 100);
  CHECK(m->state.slot == 1 && s->engine() == ENGINE_CHOIR && s->envelope() < 0.001f,
        "LOAD: slot 2, choir, silent within 100 ms (envelope %.4f)", s->envelope());
  m->record = true;
  m->audio_l.clear();
  m->trigger_gate = true;
  Step(m, 600);
  m->trigger_gate = false;
  CHECK(Db(Rms(m->audio_l, 300)) > -40.0f, "a held trigger plays the choir (%.1f dB)",
        Db(Rms(m->audio_l, 300)));
  m->record = false;
  Step(m, 2500);

  int strikes = 0;
  m->button[SWITCH_LOAD] = true;
  Step(m, 60);
  m->button[SWITCH_LOAD] = false;
  float level = 1.0f;
  for (int t = 0; t < 200; ++t) {
    Step(m, 1);
    for (int v = 0; v < 4; ++v) strikes += s->last_strike()[v];
    if (t == 99) level = s->envelope();
  }
  CHECK(m->state.slot == 2 && s->engine() == ENGINE_DX, "LOAD: slot 3, DX7");
  CHECK(level < 0.001f && strikes == 0,
        "switching to a triggered slot: no strike, silent within 100 ms (envelope %.4f, %d strikes)",
        level, strikes);
  CHECK(memcmp(s->dx().patch().name, "STRINGS 2 ", 10) == 0, "slot 3 starts on STRINGS 2 (bank 4)");
  m->record = true;
  m->audio_l.clear();
  m->trigger_gate = true;
  Step(m, 5);
  m->trigger_gate = false;
  Step(m, 495);
  CHECK(Db(Rms(m->audio_l, 0)) > -40.0f, "a trigger plays the strings (%.1f dB)", Db(Rms(m->audio_l, 0)));
  m->record = false;

  // A drone slot does sound when you switch to it.
  m->state.slot_drone[3] = true;
  strikes = 0;
  m->button[SWITCH_LOAD] = true;
  Step(m, 60);
  m->button[SWITCH_LOAD] = false;
  for (int t = 0; t < 300; ++t) {
    Step(m, 1);
    for (int v = 0; v < 4; ++v) strikes += s->last_strike()[v];
  }
  CHECK(m->state.slot == 3 && strikes == 4 && s->envelope() > 0.9f,
        "switching to a drone DX7 slot strikes it and holds (%d strikes)", strikes);
  CHECK(!m->nonfinite, "slot changes: finite output");
}

static void TestStringsWaves(Module* m) {
  printf("[v1.0 Strings waveforms: saw, pulse with PWM, saw + pulse]\n");
  static Config wave_config[STRINGS_WAVE_LAST];
  float level[STRINGS_WAVE_LAST];
  for (int w = 0; w < STRINGS_WAVE_LAST; ++w) {
    wave_config[w] = kDefaultConfig;
    wave_config[w].slot_wave[2] = w;
    wave_config[w].slot_engine[2] = ENGINE_STRINGS;
    Boot(m, false, false, &wave_config[w]);
    Step(m, 1200);
    Press(m, SWITCH_LOAD, 60);
    Press(m, SWITCH_LOAD, 60);  // slot 3
    LegacySlots(m);             // drone, shared settings
    m->record = true;
    m->audio_l.clear();
    Step(m, 3000);
    level[w] = Db(Rms(m->audio_l, 32 * 1500));
    m->record = false;
    CHECK(!m->nonfinite, "Strings waveform %d: finite output", w);
  }
  CHECK(fabsf(level[1] - level[0]) < 2.0f && fabsf(level[2] - level[0]) < 2.0f,
        "Strings waveforms within 2 dB (saw %.1f, pulse %.1f, saw + pulse %.1f dB)",
        level[0], level[1], level[2]);
}

// --- v1.0: the slot envelope shapes DX7 notes (beta 4 report) -------------

static float DxNoteTail(Module* m, float attack, float release, float* onset) {
  Boot(m, false, false);
  Step(m, 1200);
  for (int i = 0; i < 2; ++i) Press(m, SWITCH_LOAD, 60);  // slot 3, DX7 STRINGS 2
  Step(m, 300);
  m->state.slot_value[2][PARAM_ATTACK] = attack;
  m->state.slot_value[2][PARAM_RELEASE] = release;
  Step(m, 50);
  m->record = true;
  m->audio_l.clear();
  m->trigger_gate = true;
  Step(m, 5);
  m->trigger_gate = false;
  Step(m, 2995);
  m->record = false;
  std::vector<float> a(m->audio_l.begin(), m->audio_l.begin() + 32 * 100);
  std::vector<float> b(m->audio_l.begin() + 32 * 400, m->audio_l.begin() + 32 * 800);
  *onset = Db(Rms(a, 0));
  return Db(Rms(b, 0));
}

static void TestDxEnvelope(Module* m) {
  printf("[v1.0 DX7: the slot's attack and release shape the notes]\n");
  float onset_short, onset_long, onset_slow;
  float tail_short = DxNoteTail(m, 0.0f, 0.05f, &onset_short);
  float tail_long = DxNoteTail(m, 0.0f, 0.75f, &onset_long);
  DxNoteTail(m, 0.6f, 0.75f, &onset_slow);
  printf("  release short: tail %.1f dB; release long: tail %.1f dB; onset %.1f vs slow attack %.1f dB\n",
         tail_short, tail_long, onset_long, onset_slow);
  CHECK(tail_long - tail_short > 20.0f, "a long release keeps a 5 ms trigger's note ringing (%.1f vs %.1f dB at 0.4-0.8 s)",
        tail_long, tail_short);
  CHECK(tail_long - onset_long > -12.0f, "long release: the note still rings at 0.4-0.8 s (%.1f dB under its onset)",
        onset_long - tail_long);
  CHECK(onset_long - onset_slow > 6.0f, "a slow attack fades the note in (first 100 ms %.1f vs %.1f dB)",
        onset_slow, onset_long);
}

int main() {
  static Module m;
  TestConfig();
  TestBootAndLevels(&m);
  TestPitch(&m);
  TestLayersAndPickup(&m);
  TestSwell(&m);
  TestNoteTriggers(&m);
  TestGlide(&m);
  TestBootIndication(&m);
  TestImageCheck();
  TestClock(&m);
  TestButtonsAndGates(&m);
  TestDualBootSwitch(&m);
  TestCalibration(&m);
  TestFreezeAndDelay();
  TestDx(&m);
  TestSlotEntry(&m);
  TestDxEnvelope(&m);
  TestStringsWaves(&m);
  printf("\n%d checks, %d failures\n", checks, failures);
  return failures ? 1 : 0;
}
