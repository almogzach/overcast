// Rain — the random generator (MIT License).

#include "rain/generator.h"

#include <cmath>
#include <cstring>

#include "poly4/dsp/dsp_util.h"
#include "rain/scales.h"

namespace rain {

using poly4::ExpMap;
using poly4::RoundToInt;

/* static */
void Generator::Rate(int index, int* num, int* den) {
  // Steps per clock tick, slow (left) to fast (right); x1 just past noon.
  static const uint8_t kRate[kNumRates][2] = {
    { 1, 16 }, { 1, 8 }, { 1, 6 }, { 1, 4 }, { 1, 3 }, { 1, 2 },
    { 1, 1 }, { 3, 2 }, { 2, 1 }, { 3, 1 }, { 4, 1 }, { 6, 1 },
  };
  CONSTRAIN(index, 0, kNumRates - 1);
  *num = kRate[index][0];
  *den = kRate[index][1];
}

/* static */
int Generator::Length(int index) {
  static const uint8_t kLength[kNumLengths] = {
    1, 2, 3, 4, 5, 6, 7, 8, 10, 12, 14, 16 };
  CONSTRAIN(index, 0, kNumLengths - 1);
  return kLength[index];
}

/* static */
void Generator::TempoRatio(int index, int* num, int* den) {
  static const uint8_t kRatio[kNumTempoRatios][2] = {
    { 1, 4 }, { 1, 3 }, { 1, 2 }, { 1, 1 }, { 2, 1 }, { 3, 1 }, { 4, 1 },
  };
  CONSTRAIN(index, 0, kNumTempoRatios - 1);
  *num = kRatio[index][0];
  *den = kRatio[index][1];
}

void Generator::Init() {
  rng_ = 0x9e3779b9u;
  external_ = false;
  since_edge_ = kMaxClockInterval + 1;
  edges_ = 0;
  period_ = 500.0f;
  ticks_ = 0;
  phase_ = 0.0f;
  tick_ms_ = 400.0f;
  ratio_num_ = ratio_den_ = 1;
  last_ratio_ = -1;
  for (int l = 0; l < kNumLanes; ++l) {
    last_step_[l] = 0;
    last_rate_[l] = -1;
    step_valid_[l] = false;
    pending_[l].on = false;
    pending_delay_[l] = 0;
    for (int i = 0; i < kMaxLoop; ++i) {
      Entry& e = loop_[l][i];
      e.trigger = Next16();
      e.pitch_a = Next16();
      e.pitch_b = Next16();
      e.jitter = Next16();
      e.velocity = Next16();
      e.pan = Next16();
    }
  }
}

void Generator::UpdateClock(const GeneratorParams& p) {
  // External clock on TRIG: present after two edges at a plausible interval,
  // gone when it stops for more than about two periods.
  ++since_edge_;
  bool edge = p.clock_edge;
  if (edge) {
    int32_t interval = since_edge_;
    since_edge_ = 0;
    if (interval >= kMinClockInterval && interval <= kMaxClockInterval) {
      float i = static_cast<float>(interval);
      if (edges_ > 0 && fabsf(i - period_) < 0.3f * period_) {
        period_ += 0.25f * (i - period_);
      } else {
        period_ = i;
      }
      ++edges_;
    } else {
      edges_ = 0;
    }
    if (edges_ >= 2) {
      external_ = true;
    }
  }
  if (external_) {
    float limit = period_ * 2.2f + 30.0f;
    if (limit > static_cast<float>(kMaxClockInterval)) {
      limit = static_cast<float>(kMaxClockInterval);
    }
    if (static_cast<float>(since_edge_) > limit) {
      external_ = false;
      edges_ = 0;
    }
  }

  if (external_) {
    TempoRatio(p.tempo_ratio, &ratio_num_, &ratio_den_);
    if (edge) {
      ++ticks_;
      phase_ = 0.0f;
    } else {
      phase_ += 1.0f / period_;
      if (phase_ > 0.999f) phase_ = 0.999f;  // wait for the next edge
    }
    tick_ms_ = period_ * static_cast<float>(ratio_den_) /
        static_cast<float>(ratio_num_);
  } else {
    ratio_num_ = ratio_den_ = 1;
    float bpm = ExpMap(p.tempo, kInternalTempoMin, kInternalTempoMax);
    tick_ms_ = 30000.0f / bpm;  // 8th notes
    phase_ += 1.0f / tick_ms_;
    while (phase_ >= 1.0f) {
      phase_ -= 1.0f;
      ++ticks_;
    }
  }
}

Generator::Entry Generator::Draw(int lane, uint32_t step,
                                 const GeneratorParams& p) {
  int length = Length(p.length);
  int index = static_cast<int>(step % static_cast<uint32_t>(length));
  Entry* loop = loop_[lane];
  // LOCK: 7 o'clock fresh values only; towards noon more and more of the
  // loop's values come back; noon (and the FREEZE button) locked; past noon
  // the locked values play in a shuffled order.
  float lock = p.lock;
  CONSTRAIN(lock, 0.0f, 1.0f);
  float recycle = 1.0f;
  float shuffle = 0.0f;
  if (!p.hold) {
    if (lock < 0.45f) {
      recycle = lock / 0.45f;
    } else if (lock > 0.55f) {
      shuffle = (lock - 0.55f) / 0.45f;
    }
  }
  if (recycle < 1.0f && NextFloat() >= recycle) {
    Entry& e = loop[index];
    e.trigger = Next16();
    e.pitch_a = Next16();
    e.pitch_b = Next16();
    e.jitter = Next16();
    e.velocity = Next16();
    e.pan = Next16();
    return e;
  }
  if (shuffle > 0.0f && NextFloat() < shuffle) {
    int other = static_cast<int>(Next() % static_cast<uint32_t>(length));
    return loop[other];
  }
  return loop[index];
}

void Generator::MakeNote(int lane, const Entry& e, const GeneratorParams& p,
                         float step_ms, NoteEvent* event) {
  const GeneratorLaneParams& lp = p.lane[lane];
  event->on = false;
  if (lp.density < kLaneOffBelow) return;
  // Chance to play: DENSITY (a slight curve: the upper half is busier).
  float chance = lp.density * (0.6f + 0.4f * lp.density);
  if (static_cast<float>(e.trigger) * (1.0f / 65536.0f) >= chance) return;

  int8_t notes[7];
  int count = ActiveNotes(p.scale, p.steps, notes);
  // Triangular distribution around the register: RANGE reaches two octaves
  // of scale degrees each way at full.
  float x = static_cast<float>(e.pitch_a + e.pitch_b) * (1.0f / 65536.0f) - 1.0f;
  float range = lp.range;
  CONSTRAIN(range, 0.0f, 1.0f);
  int degree = RoundToInt(x * range * 2.0f * static_cast<float>(count));
  float note = p.root + 36.0f + 12.0f * static_cast<float>(lp.register_ - 2) +
      static_cast<float>(DegreeToSemitones(notes, count, degree));
  while (note > 108.0f) note -= 12.0f;
  while (note < 24.0f) note += 12.0f;

  float u_velocity = static_cast<float>(e.velocity) * (1.0f / 65536.0f);
  float u_pan = static_cast<float>(e.pan) * (1.0f / 65536.0f) - 0.5f;
  float pan = kLanePan[lane] + p.scatter * u_pan * 1.4f;
  CONSTRAIN(pan, -1.0f, 1.0f);
  float gate = p.gate * step_ms;
  if (gate < static_cast<float>(kMinGateBlocks)) {
    gate = static_cast<float>(kMinGateBlocks);
  }

  event->on = true;
  event->note = note;
  event->velocity = 1.0f - p.dynamics * u_velocity;
  event->pan = pan;
  event->gate = static_cast<int32_t>(gate);
}

void Generator::Process(const GeneratorParams& p, NoteEvent* events) {
  UpdateClock(p);
  int ratio_key = external_ ? p.tempo_ratio : -1;
  bool ratio_changed = ratio_key != last_ratio_;
  last_ratio_ = ratio_key;

  for (int l = 0; l < kNumLanes; ++l) {
    events[l].on = false;
    // Jittered notes wait here.
    if (pending_[l].on) {
      if (--pending_delay_[l] <= 0) {
        events[l] = pending_[l];
        pending_[l].on = false;
      }
    }

    int num, den;
    Rate(p.lane[l].rate, &num, &den);
    uint64_t n = static_cast<uint64_t>(num) * static_cast<uint64_t>(ratio_num_);
    uint64_t d = static_cast<uint64_t>(den) * static_cast<uint64_t>(ratio_den_);
    uint64_t position = (static_cast<uint64_t>(ticks_) << 16) +
        static_cast<uint64_t>(phase_ * 65536.0f);
    uint64_t step = (position * n) / (d << 16);
    if (!step_valid_[l] || p.lane[l].rate != last_rate_[l] || ratio_changed ||
        step < last_step_[l]) {
      // New rate or ratio: continue from here without a note.
      step_valid_[l] = true;
      last_rate_[l] = p.lane[l].rate;
      last_step_[l] = step;
      continue;
    }
    if (step == last_step_[l]) continue;
    last_step_[l] = step;

    float step_ms = tick_ms_ * static_cast<float>(den) / static_cast<float>(num);
    Entry e = Draw(l, static_cast<uint32_t>(step), p);
    NoteEvent note;
    MakeNote(l, e, p, step_ms, &note);
    if (!note.on) continue;
    // JITTER: up to 45% of a step late.
    int32_t delay = static_cast<int32_t>(
        p.jitter * p.jitter * static_cast<float>(e.jitter) * (1.0f / 65536.0f) *
        0.45f * step_ms);
    if (delay <= 0 && !events[l].on) {
      events[l] = note;
    } else {
      if (pending_[l].on && !events[l].on) {
        events[l] = pending_[l];  // a late note never gets lost
      }
      pending_[l] = note;
      pending_delay_[l] = delay > 0 ? delay : 1;
    }
  }
}

}  // namespace rain
