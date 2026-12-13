// Rain — host tests: scales, generator, lanes, saved record, controls,
// CPU governor.

#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

#include "rain/controls.h"
#include "rain/dsp/rain_processor.h"
#include "rain/generator.h"
#include "rain/scales.h"
#include "rain/state.h"
#include "rain/ui.h"

using namespace rain;

static int failures = 0;
static int checks = 0;
#define CHECK(cond, ...) do { ++checks; if (!(cond)) { ++failures; \
    printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static GeneratorParams BaseParams() {
  GeneratorParams p;
  memset(&p, 0, sizeof(p));
  for (int l = 0; l < kNumLanes; ++l) {
    p.lane[l].density = 0.0f;
    p.lane[l].range = 0.5f;
    p.lane[l].rate = 6;        // x1
    p.lane[l].register_ = 2;
  }
  p.root = 24.0f;
  p.scale = 1;
  p.steps = 0.0f;
  p.lock = 0.0f;
  p.length = 7;              // 8
  p.tempo = 0.5f;
  p.tempo_ratio = 3;
  p.gate = 0.5f;
  return p;
}

static void TestScales() {
  int8_t n[7];
  int c = ActiveNotes(1, 0.0f, n);
  CHECK(c == 7 && n[0] == 0 && n[1] == 2 && n[2] == 3 && n[3] == 5 && n[4] == 7 &&
        n[5] == 9 && n[6] == 10, "dorian, all notes (%d)", c);
  c = ActiveNotes(1, 1.0f, n);
  CHECK(c == 1 && n[0] == 0, "steps full: root only (%d)", c);
  c = ActiveNotes(8, 0.0f, n);
  CHECK(c == 5 && n[1] == 3 && n[4] == 10, "minor pentatonic");
  c = ActiveNotes(1, 0.55f, n);
  CHECK(c >= 3 && c <= 5, "steps half: a few strong notes (%d)", c);
  ActiveNotes(1, 0.0f, n);
  CHECK(DegreeToSemitones(n, 7, -1) == -2, "degree -1 = a tone down");
  CHECK(DegreeToSemitones(n, 7, 7) == 12, "degree 7 = octave");
  CHECK(DegreeToSemitones(n, 7, -8) == -14, "degree -8");
}

// Runs the generator for `blocks`, collecting lane notes.
static void Run(Generator* g, GeneratorParams* p, int blocks,
                std::vector<float>* notes, int lane, int clock_ms = 0,
                std::vector<int>* times = NULL) {
  for (int b = 0; b < blocks; ++b) {
    p->clock_edge = clock_ms > 0 && (b % clock_ms) == 0;
    NoteEvent e[kNumLanes];
    g->Process(*p, e);
    if (e[lane].on) {
      if (notes) notes->push_back(e[lane].note);
      if (times) times->push_back(b);
    }
  }
}

static void TestGeneratorClock() {
  Generator g;
  g.Init();
  GeneratorParams p = BaseParams();
  p.lane[0].density = 1.0f;
  std::vector<float> notes;
  Run(&g, &p, 10000, &notes, 0);
  CHECK(fabsf(g.tick_ms() - 30000.0f / (30.0f * sqrtf(6.0f))) < 1.0f,
        "internal tick at noon (%.1f ms)", g.tick_ms());
  CHECK(notes.size() >= 23 && notes.size() <= 26, "x1, density 1: a note per tick (%d)",
        static_cast<int>(notes.size()));
  // Rates.
  int expect[3][2] = { { 8, 2 }, { 3, 0 }, { 10, 4 } };  // index, per tick (0 = 1/4)
  for (int i = 0; i < 3; ++i) {
    Generator h;
    h.Init();
    GeneratorParams q = BaseParams();
    q.lane[1].density = 1.0f;
    q.lane[1].rate = expect[i][0];
    std::vector<float> n2;
    Run(&h, &q, 20000, &n2, 1);
    float ticks = 20000.0f / h.tick_ms();
    float per_tick = static_cast<float>(n2.size()) / ticks;
    float want = expect[i][1] ? static_cast<float>(expect[i][1]) : 0.25f;
    CHECK(fabsf(per_tick - want) < 0.1f * want + 0.05f, "rate %d: %.2f notes per tick (want %.2f)",
          expect[i][0], per_tick, want);
  }
  // External clock: present after two edges, follows the period and ratio.
  Generator e;
  e.Init();
  GeneratorParams q = BaseParams();
  q.lane[0].density = 1.0f;
  std::vector<int> times;
  Run(&e, &q, 3000, NULL, 0, 200, &times);
  CHECK(e.external(), "external clock detected");
  CHECK(fabsf(e.tick_ms() - 200.0f) < 2.0f, "external tick %.1f ms", e.tick_ms());
  int late = 0;
  for (size_t i = 0; i < times.size(); ++i) {
    // Notes on the clock (edges at multiples of 200 blocks).
    if (times[i] > 600 && (times[i] % 200) != 0) ++late;
  }
  CHECK(late == 0, "external x1: notes land on the clock edges (%d off)", late);
  q.tempo_ratio = 4;  // x2
  Run(&e, &q, 2000, NULL, 0, 200);
  CHECK(fabsf(e.tick_ms() - 100.0f) < 2.0f, "ratio x2: tick %.1f ms", e.tick_ms());
  Run(&e, &q, 1000, NULL, 0, 0);
  CHECK(!e.external(), "clock stops: back to the internal tempo");
}

static void TestNotes() {
  Generator g;
  g.Init();
  GeneratorParams p = BaseParams();
  p.lane[0].density = 1.0f;
  p.lane[0].range = 1.0f;
  p.scale = 9;  // Hijaz: 0 1 4 5 7 8 10
  std::vector<float> notes;
  Run(&g, &p, 60000, &notes, 0);
  bool in_scale = true;
  float lo = 999.0f, hi = -999.0f;
  for (size_t i = 0; i < notes.size(); ++i) {
    int pc = (static_cast<int>(notes[i]) - 24) % 12;
    if (pc < 0) pc += 12;
    static const bool kHijaz[12] = { 1,1,0,0,1,1,0,1,1,0,1,0 };
    if (!kHijaz[pc]) in_scale = false;
    if (notes[i] < lo) lo = notes[i];
    if (notes[i] > hi) hi = notes[i];
  }
  CHECK(in_scale, "every note in the scale");
  CHECK(lo >= 60.0f - 25.0f && hi <= 60.0f + 25.0f && hi - lo > 20.0f,
        "range 1: two octaves each way of C4 (%.0f..%.0f)", lo, hi);
  // Range 0: always the register's root.
  Generator h;
  h.Init();
  p.lane[0].range = 0.0f;
  notes.clear();
  Run(&h, &p, 10000, &notes, 0);
  bool root = true;
  for (size_t i = 0; i < notes.size(); ++i) root = root && notes[i] == 60.0f;
  CHECK(root && !notes.empty(), "range 0: the register's root only");
  // Density 0: silent.
  p.lane[0].density = 0.0f;
  notes.clear();
  Run(&h, &p, 10000, &notes, 0);
  CHECK(notes.empty(), "density 0: no notes");
}

static void TestLock() {
  Generator g;
  g.Init();
  GeneratorParams p = BaseParams();
  p.lane[0].density = 1.0f;
  p.lane[0].range = 0.8f;
  p.length = 5;  // 6 steps
  std::vector<float> notes;
  Run(&g, &p, 8000, &notes, 0);   // random: fill the loop
  p.hold = true;
  notes.clear();
  Run(&g, &p, 30000, &notes, 0);
  int length = Generator::Length(p.length);
  bool repeats = notes.size() > static_cast<size_t>(3 * length);
  for (size_t i = length; i < notes.size(); ++i) {
    repeats = repeats && notes[i] == notes[i - length];
  }
  CHECK(repeats, "held: the loop of %d notes repeats", length);
  // LOCK at noon: also locked.
  p.hold = false;
  p.lock = 0.5f;
  std::vector<float> locked;
  Run(&g, &p, 30000, &locked, 0);
  bool still = true;
  for (size_t i = length; i < locked.size(); ++i) still = still && locked[i] == locked[i - length];
  CHECK(still, "lock at noon: locked");
  // Fully random: does not repeat.
  p.lock = 0.0f;
  std::vector<float> fresh;
  Run(&g, &p, 30000, &fresh, 0);
  int same = 0;
  for (size_t i = length; i < fresh.size(); ++i) same += fresh[i] == fresh[i - length];
  CHECK(same < static_cast<int>(fresh.size()) / 2, "lock 0: fresh notes (%d of %d repeat)",
        same, static_cast<int>(fresh.size()));
  // Shuffled: only notes of the loop.
  p.lock = 0.5f;
  std::vector<float> loop;
  Run(&g, &p, 10000, &loop, 0);
  p.lock = 1.0f;
  std::vector<float> shuffled;
  Run(&g, &p, 30000, &shuffled, 0);
  bool subset = true;
  int moved = 0;
  for (size_t i = 0; i < shuffled.size(); ++i) {
    bool found = false;
    for (int k = 0; k < length; ++k) found = found || shuffled[i] == loop[k];
    subset = subset && found;
    if (i >= static_cast<size_t>(length)) moved += shuffled[i] != shuffled[i - length];
  }
  CHECK(subset && moved > 0, "lock full: the loop's notes, reordered (%d moved)", moved);
}

static void TestJitter() {
  Generator g;
  g.Init();
  GeneratorParams p = BaseParams();
  p.lane[0].density = 1.0f;
  p.jitter = 1.0f;
  std::vector<int> times;
  Run(&g, &p, 20000, NULL, 0, 250, &times);
  int worst = 0;
  for (size_t i = 0; i < times.size(); ++i) {
    if (times[i] < 1000) continue;
    int offset = times[i] % 250;
    if (offset > worst) worst = offset;
  }
  CHECK(worst > 20 && worst <= 115, "jitter: up to 45%% of a step late (%d ms of 250)", worst);
}

static void TestRecord() {
  State s, t;
  DefaultState(&s);
  s.lane[2][LANE_RANGE] = 0.25f;
  s.global[G_SCALE] = StepValue(9, kNumScales);
  s.hold = true;
  s.screen = SCREEN_GENERATOR;
  Record r;
  PackRecord(s, &r);
  DefaultState(&t);
  CHECK(UnpackRecord(r, &t), "own record loads");
  CHECK(fabsf(t.lane[2][LANE_RANGE] - 0.25f) < 0.003f && t.hold &&
        t.screen == SCREEN_GENERATOR, "values survive");
  Record overcast;
  memset(&overcast, 0, sizeof(overcast));
  overcast.magic = 0xb7;  // Overcast's record
  overcast.version = 4;
  CHECK(!UnpackRecord(overcast, &t), "Overcast's record is ignored");
  Record beta1 = r;
  beta1.version = 1;
  for (int g = G_DELAY_SEND_1; g <= G_DELAY_SEND_INPUT; ++g) beta1.global[g] = 0;
  CHECK(UnpackRecord(beta1, &t) && t.global[G_DELAY_SEND_1] == 1.0f &&
        t.global[G_DELAY_SEND_3] == 0.0f, "beta 1 save: factory delay sends");
}

static float Rms(const StereoFrame* f, size_t n) {
  double s = 0.0;
  for (size_t i = 0; i < n; ++i) s += 0.5 * (f[i].l * f[i].l + f[i].r * f[i].r);
  return static_cast<float>(sqrt(s / n));
}

static float lane_buffer[kLaneBufferSize];
static poly4::fm::Algorithms<6> algorithms;

static void TestLane() {
  poly4::InitSineTable();
  algorithms.Init();
  for (int sound = 0; sound < SOUND_DX_USER_1; ++sound) {
    Lane lane;
    lane.Init(lane_buffer, &algorithms);
    LaneSoundParams p;
    p.sound = sound;
    p.timbre = 0.4f;
    p.character = 0.5f;
    p.cutoff = 0.8f;
    p.attack = 0.1f;
    p.release = 0.5f;
    p.filter_env = 0.0f;
    NoteEvent e = { true, 60.0f, 1.0f, -0.5f, 400 };
    lane.NoteOn(e);
    StereoFrame out[kBlockSize];
    float level = 0.0f, left = 0.0f, right = 0.0f;
    float natural = 0.0f;
    float prev = 0.0f;
    for (int b = 0; b < 300; ++b) {
      memset(out, 0, sizeof(out));
      lane.Render(p, out, kBlockSize);
      for (size_t n = 0; n < kBlockSize; ++n) {
        if (b > 150 && fabsf(out[n].l - prev) > natural) natural = fabsf(out[n].l - prev);
        prev = out[n].l;
      }
      if (b > 50) {
        level += Rms(out, kBlockSize);
        for (size_t n = 0; n < kBlockSize; ++n) {
          left += fabsf(out[n].l);
          right += fabsf(out[n].r);
        }
      }
    }
    level /= 250.0f;
    CHECK(level > 0.005f && level < 1.0f, "sound %d plays (rms %.4f)", sound, level);
    CHECK(left > right, "sound %d panned left", sound);
    // A new note while it sounds: a short fade, no jump.
    NoteEvent f = { true, 67.0f, 1.0f, 0.5f, 400 };
    lane.NoteOn(f);
    float previous_l = out[kBlockSize - 1].l;
    float worst = 0.0f;
    float peak = 0.0f;
    for (int b = 0; b < 40; ++b) {
      memset(out, 0, sizeof(out));
      lane.Render(p, out, kBlockSize);
      for (size_t n = 0; n < kBlockSize; ++n) {
        float d = fabsf(out[n].l - previous_l);
        previous_l = out[n].l;
        if (d > worst) worst = d;
        if (fabsf(out[n].l) > peak) peak = fabsf(out[n].l);
      }
    }
    CHECK(lane.voice_note(0) == 67.0f, "sound %d: the new note plays", sound);
    CHECK(worst < 1.5f * natural + 1e-4f, "sound %d: no click on the new note "
          "(largest step %.4f, the sound's own %.4f)", sound, worst, natural);
    // Shed: silent within a few blocks.
    CHECK(lane.Shed(), "sound %d: shed", sound);
    float tail = 0.0f;
    for (int b = 0; b < 10; ++b) {
      memset(out, 0, sizeof(out));
      lane.Render(p, out, kBlockSize);
      if (b >= 6) tail += Rms(out, kBlockSize);
    }
    CHECK(tail < 1e-3f, "sound %d: silent 6 ms after shedding (%.5f)", sound, tail);
  }
}

static const size_t kDelayBytes = 32000 * 3;
static uint8_t delay_buffer[kDelayBytes];
static int16_t reverb_buffer[poly4::kPlateBufferSize];
static int16_t predelay_buffer[poly4::kPredelaySize];
static float chorus_buffer[2 * poly4::kChorusBufferSize];
static float lane_buffers[kNumLanes * kLaneBufferSize];

static void TestGovernor() {
  Processor processor;
  processor.Init(delay_buffer, kDelayBytes, reverb_buffer, predelay_buffer,
                 chorus_buffer, lane_buffers);
  State s;
  DefaultState(&s);
  CalibrationData cal;
  cal.pitch_offset = 66.67f;
  cal.pitch_scale = -84.26f;
  for (int i = 0; i < clouds::ADC_CHANNEL_LAST; ++i) cal.offset[i] = 0.505f;
  Controls controls;
  controls.Init(&cal, &s);
  ShortFrame in[kBlockSize], out[kBlockSize];
  memset(in, 0, sizeof(in));
  for (int l = 0; l < kNumLanes; ++l) {
    NoteEvent e = { true, 60.0f + l * 3, 1.0f, 0.0f, 3000 };
    processor.NoteOn(l, e);
  }
  for (int b = 0; b < 200; ++b) {
    processor.Process(controls.processor_params(), in, out, kBlockSize, 0.45f);
  }
  processor.set_load(0.95f);
  for (int b = 0; b < 3; ++b) {
    processor.Process(controls.processor_params(), in, out, kBlockSize, 0.45f);
  }
  CHECK(processor.shed_count() == 1, "overload: one lane shed (cooldown)");
  for (int b = 0; b < 20; ++b) {
    processor.Process(controls.processor_params(), in, out, kBlockSize, 0.45f);
  }
  CHECK(processor.shed_count() >= 3, "still overloaded: more lanes shed (%u)",
        processor.shed_count());
  uint32_t n = processor.shed_count();
  processor.set_load(0.5f);
  for (int b = 0; b < 20; ++b) {
    processor.Process(controls.processor_params(), in, out, kBlockSize, 0.45f);
  }
  CHECK(processor.shed_count() == n, "normal load: nothing shed");
}

static float EchoEnergy(float send) {
  static Processor processor;
  processor.Init(delay_buffer, kDelayBytes, reverb_buffer, predelay_buffer,
                 chorus_buffer, lane_buffers);
  State s;
  DefaultState(&s);
  s.global[G_REVERB_MIX] = 0.0f;
  s.global[G_CHORUS_MIX] = 0.0f;
  s.global[G_DELAY_MIX] = 0.6f;
  s.global[G_DELAY_FEEDBACK] = 0.5f;
  s.global[G_DELAY_SEND_1] = send;
  s.lane[0][LANE_RELEASE] = ReleaseValue(0.08f);
  CalibrationData cal;
  cal.pitch_offset = 66.67f;
  cal.pitch_scale = -84.26f;
  for (int i = 0; i < clouds::ADC_CHANNEL_LAST; ++i) cal.offset[i] = 0.505f;
  Controls controls;
  controls.Init(&cal, &s);
  controls.SetDelayTime(300.0f, processor.max_delay());
  ShortFrame in[kBlockSize], out[kBlockSize];
  memset(in, 0, sizeof(in));
  NoteEvent e = { true, 60.0f, 1.0f, 0.0f, 40 };
  processor.NoteOn(0, e);
  double energy = 0.0;
  for (int b = 0; b < 1500; ++b) {
    processor.Process(controls.processor_params(), in, out, kBlockSize, 0.45f);
    if (b > 400) {
      for (size_t n = 0; n < kBlockSize; ++n) energy += fabs(out[n].l) + fabs(out[n].r);
    }
  }
  return static_cast<float>(energy);
}

static void TestDelaySends() {
  float sent = EchoEnergy(1.0f);
  float kept_out = EchoEnergy(0.0f);
  CHECK(sent > 1000.0f && kept_out < 1.0f, "delay send: echoes only from sent lanes "
        "(%.0f sent, %.1f not sent)", sent, kept_out);
}

static void SetKnob(RawInputs* raw, int knob, float value) {
  static const int kChannel[kNumKnobs] = {
    clouds::ADC_POSITION_POTENTIOMETER_CV, clouds::ADC_SIZE_POTENTIOMETER,
    clouds::ADC_DENSITY_POTENTIOMETER_CV, clouds::ADC_TEXTURE_POTENTIOMETER,
    clouds::ADC_BLEND_POTENTIOMETER };
  bool inverted = knob == KNOB_POSITION || knob == KNOB_DENSITY;
  raw->adc[kChannel[knob]] = inverted ? 1.0f - value : value;
}

static void TestControls() {
  State s;
  DefaultState(&s);
  CalibrationData cal;
  cal.pitch_offset = 66.67f;
  cal.pitch_scale = -84.26f;
  for (int i = 0; i < clouds::ADC_CHANNEL_LAST; ++i) cal.offset[i] = 0.505f;
  Controls c;
  c.Init(&cal, &s);
  RawInputs raw;
  for (int i = 0; i < clouds::ADC_CHANNEL_LAST; ++i) raw.adc[i] = 0.505f;
  raw.adc[clouds::ADC_V_OCT_CV] = (24.0f - 66.67f) / -84.26f;  // 0 V -> 24? only offset
  raw.freeze_gate = raw.trigger_gate = false;
  for (int k = 0; k < kNumKnobs; ++k) SetKnob(&raw, k, 0.5f);
  for (int b = 0; b < 100; ++b) c.Process(raw);
  float density = s.lane[0][LANE_DENSITY];
  // Turning POSITION up on lane 1: density rises from where it was.
  for (int b = 0; b < 300; ++b) {
    SetKnob(&raw, KNOB_POSITION, 0.5f + 0.5f * b / 300.0f);
    c.Process(raw);
  }
  SetKnob(&raw, KNOB_POSITION, 1.0f);
  for (int b = 0; b < 200; ++b) c.Process(raw);
  CHECK(s.lane[0][LANE_DENSITY] > density + 0.2f && s.lane[0][LANE_DENSITY] > 0.99f,
        "POSITION raises lane 1's density to the top (%.2f -> %.2f)", density,
        s.lane[0][LANE_DENSITY]);
  CHECK(fabsf(s.lane[1][LANE_DENSITY] - 0.22f) < 1e-4f, "lane 2 untouched");
  // Generator screen: POSITION picks the scale, without a jump.
  s.screen = SCREEN_GENERATOR;
  float scale = s.global[G_SCALE];
  for (int b = 0; b < 50; ++b) c.Process(raw);
  CHECK(s.global[G_SCALE] == scale, "a screen change parks the knobs");
  for (int b = 0; b < 300; ++b) {
    SetKnob(&raw, KNOB_POSITION, 1.0f - b / 300.0f);
    c.Process(raw);
  }
  CHECK(c.generator_params().scale == 0, "scale knob down: major (%d)",
        c.generator_params().scale);
  // LOAD layer on a lane: BLEND = sound.
  s.screen = SCREEN_LANES;
  s.lane_index = 2;
  s.load_held = true;
  for (int b = 0; b < 50; ++b) c.Process(raw);
  for (int b = 0; b < 300; ++b) {
    SetKnob(&raw, KNOB_BLEND, 0.5f + 0.5f * b / 300.0f);
    c.Process(raw);
  }
  CHECK(c.processor_params().lane[2].sound == SOUND_LAST - 1, "LOAD + BLEND: sound (%d)",
        c.processor_params().lane[2].sound);
  // Delay page + LOAD: POSITION is lane 1's delay send.
  s.screen = SCREEN_FX;
  s.fx_page = 0;
  s.load_held = true;
  s.lane_index = 0;
  for (int b = 0; b < 50; ++b) c.Process(raw);
  float send = s.global[G_DELAY_SEND_1];
  for (int b = 0; b < 300; ++b) {
    SetKnob(&raw, KNOB_POSITION, 1.0f - b / 300.0f);
    c.Process(raw);
  }
  SetKnob(&raw, KNOB_POSITION, 0.0f);
  for (int b = 0; b < 200; ++b) c.Process(raw);
  CHECK(send == 1.0f && s.global[G_DELAY_SEND_1] < 0.01f &&
        c.processor_params().delay_send[0] < 0.01f,
        "delay page + LOAD + POSITION: lane 1's delay send (%.2f)", s.global[G_DELAY_SEND_1]);
  s.load_held = false;
  s.screen = SCREEN_LANES;
  // TRIG: clock edges reach the generator two blocks later.
  raw.trigger_gate = true;
  c.Process(raw);
  bool now = c.generator_params().clock_edge;
  c.Process(raw);
  c.Process(raw);
  CHECK(!now && c.generator_params().clock_edge, "TRIG edge after 2 blocks");
}

static void TestUi() {
  State s;
  DefaultState(&s);
  CalibrationData cal;
  cal.pitch_offset = 66.67f;
  cal.pitch_scale = -84.26f;
  for (int i = 0; i < clouds::ADC_CHANNEL_LAST; ++i) cal.offset[i] = 0.505f;
  Controls c;
  c.Init(&cal, &s);
  Ui ui;
  ui.Init(&s, &c, 200, false, false, BOOT_OK, 0);
  uint32_t t = 0;
  bool up[SWITCH_LAST] = { false, false, false };
  for (; t < 1500; ++t) ui.Tick(t, up);
  auto tap = [&](int sw, uint32_t ms) {
    bool down[SWITCH_LAST] = { false, false, false };
    down[sw] = true;
    for (uint32_t i = 0; i < ms; ++i) ui.Tick(t++, down);
    for (uint32_t i = 0; i < 50; ++i) ui.Tick(t++, up);
  };
  tap(SWITCH_LOAD, 80);
  CHECK(s.lane_index == 1 && s.screen == SCREEN_LANES, "LOAD: next lane");
  tap(SWITCH_MODE, 80);
  CHECK(s.screen == SCREEN_GENERATOR, "MODE: generator");
  tap(SWITCH_MODE, 80);
  CHECK(s.screen == SCREEN_FX && s.fx_page == 0, "MODE: FX page 1");
  tap(SWITCH_MODE, 80); tap(SWITCH_MODE, 80); tap(SWITCH_MODE, 80);
  CHECK(s.screen == SCREEN_FX && s.fx_page == 3, "MODE: FX page 4");
  tap(SWITCH_MODE, 80);
  CHECK(s.screen == SCREEN_GENERATOR, "MODE after page 4: generator");
  tap(SWITCH_LOAD, 80);
  CHECK(s.screen == SCREEN_LANES && s.lane_index == 1, "LOAD: back to the same lane");
  tap(SWITCH_FREEZE, 80);
  CHECK(s.hold, "FREEZE tap: loop held");
  tap(SWITCH_FREEZE, 80);
  CHECK(!s.hold, "FREEZE tap again: released");
  tap(SWITCH_FREEZE, 1200);
  CHECK(s.reverse && !s.hold, "FREEZE hold: reverse delay, hold unchanged");
  tap(SWITCH_MODE, 1600);
  CHECK(s.octave_lock && s.screen == SCREEN_LANES, "MODE hold: octave lock");
  // FREEZE + LOAD: save.
  bool both[SWITCH_LAST] = { false, true, false };
  for (int i = 0; i < 30; ++i) ui.Tick(t++, both);
  both[SWITCH_FREEZE] = true;
  for (int i = 0; i < 30; ++i) ui.Tick(t++, both);
  for (int i = 0; i < 50; ++i) ui.Tick(t++, up);
  CHECK(ui.TakeRequest() == UI_REQUEST_SAVE_STATE && s.lane_index == 1 && s.hold == false,
        "FREEZE + LOAD: save, nothing else");
  // LOAD held while a knob turns: the LOAD layer, no lane change.
  CHECK(!s.load_held, "LOAD released");
  LedFrame frame;
  t += 1100;  // past the save blinks
  uint32_t notes[kNumLanes] = { t - 10, 0, 0, 0 };
  ui.Paint(t, notes, 0.5f, &frame);
  CHECK(frame.green[0] > 0 && frame.red[0] == 0, "lane 1 flashes green on its note");
  CHECK(frame.red[1] > 0 && frame.green[1] > 0, "lane 2 (current) steady orange");
}

int main() {
  TestScales();
  TestGeneratorClock();
  TestNotes();
  TestLock();
  TestJitter();
  TestRecord();
  TestLane();
  TestGovernor();
  TestDelaySends();
  TestControls();
  TestUi();
  printf("%d checks, %d failures\n", checks, failures);
  return failures ? 1 : 0;
}
