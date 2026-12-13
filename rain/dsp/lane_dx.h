// Rain — DX7 engine for a lane (MIT License).
//
// Overcast's DxEngine (poly4/dsp/dx_engine.h: Plaits' 6-op FM voices) with
// what a lane needs: kLaneVoices voices, each with its own key (gate) and
// velocity, since a lane's notes overlap. TIMBRE picks one of the bank's 32
// voices (with hysteresis), CHARACTER is brightness (noon = as programmed).
// Same gain staging as Overcast: calibrated level per built-in voice, DC
// blocker, transparent knee clipper. Mono out: the lane filters it, then
// pans it.

#ifndef RAIN_DSP_LANE_DX_H_
#define RAIN_DSP_LANE_DX_H_

#include <algorithm>

#include "stmlib/stmlib.h"

#include "poly4/dsp/dsp_util.h"
#include "poly4/dsp/dx/algorithms.h"
#include "poly4/dsp/dx/dx_banks.h"
#include "poly4/dsp/dx/lfo.h"
#include "poly4/dsp/dx/patch.h"
#include "poly4/dsp/dx/voice.h"
#include "poly4/dsp/dx_engine.h"
#include "rain/dsp/lane_engines.h"

namespace rain {
namespace lane {

class DxLaneEngine {
 public:
  void Init(const poly4::fm::Algorithms<6>* algorithms) {
    for (int v = 0; v < kLaneVoices; ++v) {
      voice_[v].Init(algorithms, kSampleRate);
      poly4::fm::Voice<6>::Parameters* p = &parameters_[v];
      p->sustain = false;
      p->gate = false;
      p->note = 48.0f;
      p->velocity = kDxVelocity;
      p->brightness = 0.5f;
      p->envelope_control = 0.5f;
      p->pitch_mod = 0.0f;
      p->amp_mod = 0.0f;
    }
    lfo_.Init(kSampleRate);
    bank_ = NULL;
    patch_index_ = -1;
    patch_gain_ = 1.0f;
    dc_x_ = dc_y_ = 0.0f;
  }

  inline int patch_index() const { return patch_index_; }

  void Render(const LaneRender& r, float* out, size_t size) {
    int index = DxEngine::QuantizePatch(r.timbre, patch_index_);
    bool new_patch = false;
    if (r.bank != bank_ || index != patch_index_) {
      bank_ = r.bank;
      patch_index_ = index;
      patch_.Unpack(bank_ + index * kDxVoiceSize);
      for (int v = 0; v < kLaneVoices; ++v) {
        voice_[v].SetPatch(&patch_);
      }
      lfo_.Set(patch_.modulations);
      new_patch = true;
      patch_gain_ = 1.0f;
      for (int b = 0; b < kNumDxBuiltInBanks; ++b) {
        if (bank_ == kDxBuiltInBanks[b]) {
          patch_gain_ = FastExp2(static_cast<float>(kDxVoiceTrim[b][index]) *
                                 (0.25f * 0.16609640f));
        }
      }
    }

    bool any_strike = false;
    for (int v = 0; v < kLaneVoices; ++v) {
      any_strike = any_strike || r.strike[v];
    }
    if (any_strike || new_patch) {
      lfo_.Reset();
    }
    lfo_.Step(static_cast<float>(size));

    for (size_t n = 0; n < size; ++n) {
      out[n] = 0.0f;
    }
    for (int v = 0; v < kLaneVoices; ++v) {
      // A silent voice with its key up costs nothing.
      if (!r.gate[v] && !r.strike[v] && r.gain[v] <= 0.0f &&
          r.gain_increment[v] <= 0.0f) {
        continue;
      }
      if (r.strike[v] || (new_patch && r.gate[v])) {
        voice_[v].Retrigger();
      }
      poly4::fm::Voice<6>::Parameters* p = &parameters_[v];
      p->gate = r.gate[v];
      p->note = r.note[v];
      p->velocity = r.velocity[v];
      p->brightness = r.character;
      p->pitch_mod = lfo_.pitch_mod();
      p->amp_mod = lfo_.amp_mod();
      std::fill(&temp_[0], &temp_[3 * size], 0.0f);
      voice_[v].Render(*p, temp_, size);

      const float voice_gain = kDxGain * patch_gain_;
      float g = r.gain[v] * voice_gain;
      const float g_increment = r.gain_increment[v] * voice_gain;
      for (size_t n = 0; n < size; ++n) {
        out[n] += temp_[n] * g;
        g += g_increment;
      }
    }
    // DC blocker (10 Hz, as poly4::DcBlocker), then the knee clipper.
    const float r_coefficient = DcBlocker::coefficient();
    float x1 = dc_x_, y1 = dc_y_;
    for (size_t n = 0; n < size; ++n) {
      float x = out[n];
      float y = x - x1 + r_coefficient * y1;
      x1 = x;
      y1 = y;
      out[n] = KneeClip(y, kDxClipKnee);
    }
    dc_x_ = x1;
    dc_y_ = y1;
  }

 private:
  poly4::fm::Voice<6> voice_[kLaneVoices];
  poly4::fm::Voice<6>::Parameters parameters_[kLaneVoices];
  poly4::fm::Lfo lfo_;
  poly4::fm::Patch patch_;
  const uint8_t* bank_;
  int patch_index_;
  float patch_gain_;
  float dc_x_;
  float dc_y_;
  float temp_[3 * kBlockSize];
};

}  // namespace lane
}  // namespace rain

#endif  // RAIN_DSP_LANE_DX_H_
