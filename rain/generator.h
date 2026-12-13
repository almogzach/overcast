// Rain — the random generator (MIT License).
//
// Marbles-style: a clock (TRIG jack, or an internal tempo) drives four lanes.
// On each of its steps a lane plays a note with a chance set by its DENSITY;
// the note is drawn at random around the lane's register and quantized to
// the scale. The random draws go through a DEJA VU loop (after Marbles and
// the Music Thing Turing Machine): LOCK below noon recycles them (fully
// locked at noon: the same loop of LENGTH steps repeats), above noon it
// shuffles the locked values.
//
// Pure logic, run once per 1 ms block (also on the host tests).

#ifndef RAIN_GENERATOR_H_
#define RAIN_GENERATOR_H_

#include "stmlib/stmlib.h"

#include "rain/rain_params.h"

namespace rain {

struct GeneratorLaneParams {
  float density;     // 0..1 (under kLaneOffBelow: the lane is off)
  float range;       // 0..1
  int rate;          // 0..kNumRates-1
  int register_;     // 0..kNumRegisters-1 (2 = no shift)
};

struct GeneratorParams {
  GeneratorLaneParams lane[kNumLanes];
  float root;        // MIDI note (PITCH + V/OCT), semitone steps
  int scale;
  float steps;       // 0..1
  float lock;        // 0..1 (noon = locked)
  bool hold;         // FREEZE button: locked whatever LOCK says
  int length;        // 0..kNumLengths-1
  float jitter;      // 0..1
  float tempo;       // 0..1: internal tempo
  int tempo_ratio;   // 0..kNumTempoRatios-1: external clock ratio
  float dynamics;    // 0..1
  float gate;        // 0..1
  float scatter;     // 0..1
  bool clock_edge;   // TRIG rising edge this block
};

struct NoteEvent {
  bool on;
  float note;        // MIDI
  float velocity;    // 0..1 (1 = loudest)
  float pan;         // -1..1
  int32_t gate;      // blocks (ms) the note is held
};

const float kLaneOffBelow = 0.02f;
const float kInternalTempoMin = 30.0f;   // BPM, 8th-note ticks
const float kInternalTempoMax = 180.0f;
const int32_t kMinClockInterval = 8;     // blocks (ms)
const int32_t kMaxClockInterval = 4000;
const int32_t kMinGateBlocks = 12;

// Default stereo position of each lane.
const float kLanePan[kNumLanes] = { -0.35f, 0.35f, -0.15f, 0.2f };

class Generator {
 public:
  Generator() { }
  ~Generator() { }

  void Init();

  // One block: advances the clock, returns the note-ons of this block.
  void Process(const GeneratorParams& p, NoteEvent* events);

  // Clock.
  inline bool external() const { return external_; }
  // Duration of one tick (ms), internal or external (with its ratio).
  inline float tick_ms() const { return tick_ms_; }
  inline uint32_t ticks() const { return ticks_; }

  // Loop state (tests).
  inline int lane_step(int l) const { return static_cast<int>(last_step_[l]); }

  // Rates and loop lengths.
  static void Rate(int index, int* num, int* den);
  static int Length(int index);
  static void TempoRatio(int index, int* num, int* den);

  // Test hook: deterministic random values.
  void Seed(uint32_t seed) { rng_ = seed ? seed : 1; }

 private:
  struct Entry {
    uint16_t trigger;
    uint16_t pitch_a;
    uint16_t pitch_b;
    uint16_t jitter;
    uint16_t velocity;
    uint16_t pan;
  };

  inline uint32_t Next() {
    // xorshift32
    rng_ ^= rng_ << 13;
    rng_ ^= rng_ >> 17;
    rng_ ^= rng_ << 5;
    return rng_;
  }
  inline uint16_t Next16() { return static_cast<uint16_t>(Next() >> 16); }
  inline float NextFloat() {
    return static_cast<float>(Next() >> 8) * (1.0f / 16777216.0f);
  }

  void UpdateClock(const GeneratorParams& p);
  Entry Draw(int lane, uint32_t step, const GeneratorParams& p);
  void MakeNote(int lane, const Entry& e, const GeneratorParams& p,
                float step_ms, NoteEvent* event);

  uint32_t rng_;

  // Clock: an integer tick count plus the phase within the tick.
  bool external_;
  int32_t since_edge_;
  int32_t edges_;
  float period_;          // external clock period (blocks)
  uint32_t ticks_;        // ticks counted (external edges or internal)
  float phase_;           // 0..1 within the current tick
  float tick_ms_;
  int ratio_num_;
  int ratio_den_;

  // Lanes.
  uint64_t last_step_[kNumLanes];
  int last_rate_[kNumLanes];
  int last_ratio_;
  bool step_valid_[kNumLanes];
  Entry loop_[kNumLanes][kMaxLoop];
  NoteEvent pending_[kNumLanes];
  int32_t pending_delay_[kNumLanes];

  DISALLOW_COPY_AND_ASSIGN(Generator);
};

}  // namespace rain

#endif  // RAIN_GENERATOR_H_
