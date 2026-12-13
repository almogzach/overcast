// Rain — scales (MIT License).
//
// Each scale lists its notes from the strongest to the weakest (root, fifth,
// third, then colour notes), the way Marbles' STEPS thins a scale: turning
// STEPS up keeps fewer, stronger notes, down to the root alone.

#ifndef RAIN_SCALES_H_
#define RAIN_SCALES_H_

#include "stmlib/stmlib.h"

#include "rain/rain_params.h"

namespace rain {

const int kMaxScaleNotes = 7;

struct Scale {
  int8_t count;
  int8_t note[kMaxScaleNotes];  // semitones above the root, strongest first
};

// The notes kept by STEPS (0 = the whole scale .. 1 = the root only), sorted
// upwards. Returns the number of notes (1..7).
inline int ActiveNotes(int scale, float steps, int8_t* out) {
  static const Scale kScales[kNumScales] = {
    { 7, { 0, 7, 4, 2, 9, 11, 5 } },   // Major (Ionian)
    { 7, { 0, 7, 3, 10, 2, 9, 5 } },   // Dorian
    { 7, { 0, 7, 3, 1, 10, 8, 5 } },   // Phrygian
    { 7, { 0, 7, 4, 6, 11, 2, 9 } },   // Lydian
    { 7, { 0, 7, 4, 10, 2, 9, 5 } },   // Mixolydian
    { 7, { 0, 7, 3, 10, 5, 8, 2 } },   // Minor (Aeolian)
    { 7, { 0, 7, 3, 11, 8, 2, 5 } },   // Harmonic minor
    { 5, { 0, 7, 4, 2, 9 } },          // Major pentatonic
    { 5, { 0, 7, 3, 10, 5 } },         // Minor pentatonic
    { 7, { 0, 7, 4, 1, 8, 10, 5 } },   // Hijaz (Phrygian dominant)
    { 5, { 0, 7, 5, 1, 10 } },         // In-sen
    { 6, { 0, 4, 8, 2, 6, 10 } },      // Whole tone
  };
  CONSTRAIN(scale, 0, kNumScales - 1);
  const Scale& s = kScales[scale];
  CONSTRAIN(steps, 0.0f, 1.0f);
  // Whole scale for the first fifth of the travel, the root alone for the
  // last tenth.
  float keep = 1.0f - (steps - 0.2f) / 0.7f;
  CONSTRAIN(keep, 0.0f, 1.0f);
  int count = 1 + static_cast<int>(keep * static_cast<float>(s.count - 1) + 0.5f);
  CONSTRAIN(count, 1, s.count);
  for (int i = 0; i < count; ++i) out[i] = s.note[i];
  // Insertion sort (7 notes at most).
  for (int i = 1; i < count; ++i) {
    int8_t x = out[i];
    int j = i - 1;
    while (j >= 0 && out[j] > x) {
      out[j + 1] = out[j];
      --j;
    }
    out[j + 1] = x;
  }
  return count;
}

// Semitones above the root of scale degree d (any integer: negative degrees
// go down octaves).
inline int DegreeToSemitones(const int8_t* notes, int count, int d) {
  int octave = d >= 0 ? d / count : -((-d + count - 1) / count);
  int index = d - octave * count;
  return 12 * octave + notes[index];
}

}  // namespace rain

#endif  // RAIN_SCALES_H_
