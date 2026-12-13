// Rain — offline renderer for auditions and level checks (host only).
//
//   build/rain_test/render <out.wav> [seconds] [--clock ms] [--set name=value]
//
// Renders the factory sound (or a scripted demo with --demo) through the
// whole module path: generator, lanes, effects, master, output level.

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "rain/controls.h"
#include "rain/dsp/rain_processor.h"
#include "rain/generator.h"
#include "rain/state.h"

using namespace rain;

static const size_t kDelayBytes = 32000 * 3;
static uint8_t delay_buffer[kDelayBytes];
static int16_t reverb_buffer[poly4::kPlateBufferSize];
static int16_t predelay_buffer[poly4::kPredelaySize];
static float chorus_buffer[2 * poly4::kChorusBufferSize];
static float lane_buffers[kNumLanes * kLaneBufferSize];

static void WriteWav(const char* path, const std::vector<int16_t>& data) {
  FILE* f = fopen(path, "wb");
  uint32_t bytes = static_cast<uint32_t>(data.size() * 2);
  uint32_t riff = 36 + bytes, fmt = 16, rate = 32000, byte_rate = 32000 * 4;
  uint16_t pcm = 1, channels = 2, align = 4, bits = 16;
  fwrite("RIFF", 1, 4, f); fwrite(&riff, 4, 1, f); fwrite("WAVEfmt ", 1, 8, f);
  fwrite(&fmt, 4, 1, f); fwrite(&pcm, 2, 1, f); fwrite(&channels, 2, 1, f);
  fwrite(&rate, 4, 1, f); fwrite(&byte_rate, 4, 1, f); fwrite(&align, 2, 1, f);
  fwrite(&bits, 2, 1, f); fwrite("data", 1, 4, f); fwrite(&bytes, 4, 1, f);
  fwrite(&data[0], 2, data.size(), f);
  fclose(f);
}

struct Rig {
  State state;
  CalibrationData calibration;
  Controls controls;
  Generator generator;
  Processor processor;
  float root;
  float clock_ms;      // external clock period (0 = internal)
  float clock_phase;
  uint32_t notes[kNumLanes];
  float peak;
  double sum_sq;
  uint64_t frames;
  uint32_t clipped;

  void Init() {
    DefaultState(&state);
    calibration.pitch_offset = 66.67f;
    calibration.pitch_scale = -84.26f;
    for (int i = 0; i < clouds::ADC_CHANNEL_LAST; ++i) calibration.offset[i] = 0.505f;
    controls.Init(&calibration, &state);
    generator.Init();
    processor.Init(delay_buffer, kDelayBytes, reverb_buffer, predelay_buffer,
                   chorus_buffer, lane_buffers);
    root = static_cast<float>(kRootAtNoon);
    clock_ms = 0.0f;
    clock_phase = 0.0f;
    memset(notes, 0, sizeof(notes));
    peak = 0.0f;
    sum_sq = 0.0;
    frames = 0;
    clipped = 0;
  }

  void Run(float seconds, std::vector<int16_t>* out) {
    int blocks = static_cast<int>(seconds * 1000.0f);
    ShortFrame in[kBlockSize];
    memset(in, 0, sizeof(in));
    ShortFrame o[kBlockSize];
    for (int b = 0; b < blocks; ++b) {
      controls.set_root(root);
      controls.BuildParams();
      GeneratorParams* gp = controls.mutable_generator_params();
      gp->clock_edge = false;
      if (clock_ms > 0.0f) {
        clock_phase += 1.0f;
        if (clock_phase >= clock_ms) {
          clock_phase -= clock_ms;
          gp->clock_edge = true;
        }
      }
      NoteEvent events[kNumLanes];
      generator.Process(*gp, events);
      for (int l = 0; l < kNumLanes; ++l) {
        if (events[l].on) {
          processor.NoteOn(l, events[l]);
          ++notes[l];
        }
      }
      controls.set_external_clock(generator.external());
      controls.SetDelayTime(generator.tick_ms(), processor.max_delay());
      processor.Process(controls.processor_params(), in, o, kBlockSize,
                        114.0f / 255.0f);
      for (size_t n = 0; n < kBlockSize; ++n) {
        out->push_back(o[n].l);
        out->push_back(o[n].r);
        float l = o[n].l / 32768.0f, r = o[n].r / 32768.0f;
        float a = fabsf(l) > fabsf(r) ? fabsf(l) : fabsf(r);
        if (a > peak) peak = a;
        if (a > 0.999f) ++clipped;
        sum_sq += 0.5 * (l * l + r * r);
        ++frames;
      }
    }
  }

  void Report(const char* name) {
    printf("%-34s peak %6.1f dBFS  rms %6.1f dBFS  notes %u/%u/%u/%u%s\n", name,
           20.0f * log10f(peak + 1e-9f),
           10.0 * log10(sum_sq / static_cast<double>(frames) + 1e-12),
           notes[0], notes[1], notes[2], notes[3], clipped ? "  CLIPPED" : "");
    peak = 0.0f;
    sum_sq = 0.0;
    frames = 0;
    clipped = 0;
    memset(notes, 0, sizeof(notes));
  }
};

static Rig rig;

int main(int argc, char** argv) {
  if (argc < 2) {
    fprintf(stderr, "usage: render <out.wav> [seconds] [--clock ms] [--demo] [--set g|lN:param=value]\n");
    return 1;
  }
  float seconds = argc > 2 && argv[2][0] != '-' ? static_cast<float>(atof(argv[2])) : 30.0f;
  rig.Init();
  bool demo = false;
  for (int i = 2; i < argc; ++i) {
    if (!strcmp(argv[i], "--clock") && i + 1 < argc) rig.clock_ms = static_cast<float>(atof(argv[++i]));
    if (!strcmp(argv[i], "--demo")) demo = true;
    if (!strcmp(argv[i], "--delay-all")) {
      for (int l = 0; l < kNumLanes; ++l) rig.state.global[G_DELAY_SEND_1 + l] = 1.0f;
    }
    if (!strcmp(argv[i], "--set") && i + 1 < argc) {
      // l<lane>:<index>=value or g:<index>=value
      const char* s = argv[++i];
      int index;
      float value;
      if (s[0] == 'g' && sscanf(s, "g:%d=%f", &index, &value) == 2) {
        rig.state.global[index] = value;
      } else {
        int lane;
        if (sscanf(s, "l%d:%d=%f", &lane, &index, &value) == 3) {
          rig.state.lane[lane][index] = value;
        }
      }
    }
  }
  std::vector<int16_t> out;
  if (!demo) {
    rig.Run(seconds, &out);
    rig.Report("render");
  } else {
    // 1. Factory sound.
    rig.Run(60.0f, &out);
    rig.Report("1 factory");
    // 2. FREEZE: the loop is held (8 steps repeat).
    rig.state.hold = true;
    rig.Run(25.0f, &out);
    rig.Report("2 loop held");
    // 3. LOCK past noon: the same notes, shuffled.
    rig.state.hold = false;
    rig.state.global[G_LOCK] = 0.85f;
    rig.Run(20.0f, &out);
    rig.Report("3 shuffled");
    // 4. Hijaz, the vibraphone busier and wider, fresh notes again.
    rig.state.global[G_LOCK] = 0.25f;
    rig.state.global[G_SCALE] = StepValue(9, kNumScales);
    rig.state.lane[1][LANE_DENSITY] = 0.45f;
    rig.state.lane[1][LANE_RANGE] = 0.8f;
    rig.Run(30.0f, &out);
    rig.Report("4 hijaz, busier vibes");
    // 5. Other sounds: FM glass bells, a koto, a DX cello line, a soft
    //    organ; Lydian, slower.
    rig.state.global[G_SCALE] = StepValue(3, kNumScales);
    rig.state.global[G_TEMPO] = 0.35f;
    rig.state.lane[1][LANE_DENSITY] = 0.3f;
    rig.state.lane[1][LANE_RANGE] = 0.55f;
    float* v;
    v = rig.state.lane[0];
    v[LANE_SOUND] = StepValue(SOUND_FM, SOUND_LAST);
    v[LANE_TIMBRE] = 0.95f; v[LANE_CHARACTER] = 0.35f;
    v[LANE_ATTACK] = AttackValue(0.003f); v[LANE_RELEASE] = ReleaseValue(2.5f);
    v[LANE_REGISTER] = StepValue(2, kNumRegisters);
    v = rig.state.lane[1];
    v[LANE_SOUND] = StepValue(SOUND_DX_KEYS_PERC, SOUND_LAST);
    v[LANE_TIMBRE] = StepValue(13, 32);   // KOTO
    v = rig.state.lane[2];
    v[LANE_SOUND] = StepValue(SOUND_DX_ORCHESTRA, SOUND_LAST);
    v[LANE_TIMBRE] = StepValue(0, 32);    // CELLO 1
    v[LANE_REGISTER] = StepValue(1, kNumRegisters);
    v[LANE_CUTOFF] = 0.8f;
    v = rig.state.lane[3];
    v[LANE_SOUND] = StepValue(SOUND_ORGAN, SOUND_LAST);
    v[LANE_TIMBRE] = 0.15f; v[LANE_CHARACTER] = 0.5f;
    rig.Run(35.0f, &out);
    rig.Report("5 lydian: FM, koto, cello, organ");
    // 6. Back to the factory lanes on an external clock (16ths at 120 BPM),
    //    minor pentatonic, steps up to the strongest notes.
    DefaultState(&rig.state);
    rig.state.global[G_SCALE] = StepValue(8, kNumScales);
    rig.state.global[G_STEPS] = 0.55f;
    rig.state.lane[0][LANE_DENSITY] = 0.3f;
    rig.state.lane[1][LANE_DENSITY] = 0.15f;
    rig.clock_ms = 125.0f;
    rig.Run(30.0f, &out);
    rig.Report("6 min pent, ext clock 125 ms");
  }
  WriteWav(argv[1], out);
  return 0;
}
