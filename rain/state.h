// Rain — panel state, factory sound and the saved record (MIT License).
//
// The saved record lives in flash sector 11, like Overcast's, with its own
// magic byte: each firmware ignores the other's record (and erases it on its
// first save), so switching firmware never loads foreign values.

#ifndef RAIN_STATE_H_
#define RAIN_STATE_H_

#include "stmlib/stmlib.h"

#include "rain/rain_params.h"

namespace rain {

struct State {
  float lane[kNumLanes][LANE_PARAM_LAST];  // 0..1
  float global[G_LAST];                    // 0..1
  int lane_index;     // orange LED: the lane on the knobs
  int fx_page;        // green LED: effect page
  int screen;         // Screen
  bool load_held;     // transient: LOAD layer
  bool octave_lock;   // PITCH in octaves
  bool hold;          // FREEZE button: the loop is held (locked)
  bool reverse;       // reverse delay
  bool freeze;        // FREEZE jack: delay + reverb hold (not saved)
};

inline float* ParamPtr(State* s, int param) {
  return IsLaneParam(param) ? &s->lane[s->lane_index & 3][param]
                            : &s->global[param - kGlobalBase];
}

inline float ParamValue(const State& s, int param) {
  return IsLaneParam(param) ? s.lane[s.lane_index & 3][param]
                            : s.global[param - kGlobalBase];
}

// Middle of step i of n.
inline float StepValue(int i, int n) {
  return (static_cast<float>(i) + 0.5f) / static_cast<float>(n);
}

// Knob value for an attack (1 ms .. 8 s) or release (30 ms .. 12 s) time.
float AttackValue(float seconds);
float ReleaseValue(float seconds);

void DefaultState(State* s);

const uint8_t kRecordMagic = 0xd5;   // Overcast's is 0xb7
const uint8_t kRecordVersion = 2;   // 2: delay sends per lane

struct Record {
  uint8_t magic;
  uint8_t version;
  uint8_t lane_index;
  uint8_t fx_page;
  uint8_t screen;
  uint8_t flags;              // bit 0: octave lock, 1: hold, 2: reverse
  uint8_t reserved[2];
  uint8_t lane[kNumLanes][12];
  uint8_t global[40];
  uint8_t padding[8];
};
static_assert(sizeof(Record) == 104, "record size");
static_assert(LANE_PARAM_LAST <= 12, "lane record too small");
static_assert(G_LAST <= 40, "global record too small");

void PackRecord(const State& s, Record* r);
// False if the record is not ours (Overcast's, older, garbage).
bool UnpackRecord(const Record& r, State* s);

}  // namespace rain

#endif  // RAIN_STATE_H_
