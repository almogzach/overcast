// Overcast — DX7 engine: four 6-operator FM voices (MIT License).
//
// The FM voice code is Plaits' 6-op engine (poly4/dsp/dx, by Emilie Gillet).
// Unlike the held engines, this one is struck: each voice gets its own note-on
// (VoiceRender::strike) and plays the patch's own envelopes while the key is
// down (VoiceRender::gate). TIMBRE selects one of the 32 voices of the slot's
// bank, CHARACTER is brightness (modulator levels; noon = as programmed).

#ifndef POLY4_DSP_DX_ENGINE_H_
#define POLY4_DSP_DX_ENGINE_H_

#include <algorithm>

#include "stmlib/stmlib.h"

#include "poly4/dsp/dsp_util.h"
#include "poly4/dsp/dx/algorithms.h"
#include "poly4/dsp/dx/dx_banks.h"
#include "poly4/dsp/dx/lfo.h"
#include "poly4/dsp/dx/patch.h"
#include "poly4/dsp/dx/voice.h"
#include "poly4/dsp/engines.h"

namespace poly4 {

const float kDxVelocity = 0.75f;   // fixed: no velocity input on the panel
// Per voice. Plaits uses 0.25 for its two voices; four DX7 voices at 0.25
// sum to peaks of 3 to 4.5 (E.PIANO 1, BRASS 1 chords), deep into the soft
// clipper: an audibly distorted piano (beta 4). At 0.04, with each built-in
// voice at its calibrated level (kDxVoiceTrim), chords peak under 0.7; the
// engine trim makes up the level after the clipper.
const float kDxGain = 0.04f;
// The clipper is linear up to here (no distortion at all below it), then
// bends softly to +-1 (beta 5's cubic clipper bent everything a little:
// BRASS 1 chords measured 31 dB signal-to-distortion).
const float kDxClipKnee = 0.9f;

class DxEngine {
 public:
  // algorithms: the compiled algorithm table (3 KB), shared and initialized
  // by the caller (it lives in CCM on the module).
  void Init(const fm::Algorithms<6>* algorithms) {
    for (int v = 0; v < kNumVoices; ++v) {
      voice_[v].Init(algorithms, kSampleRate);
      fm::Voice<6>::Parameters* p = &parameters_[v];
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
    voice_trim_enabled_ = true;
    dc_blocker_.Init();
  }

  // Test hook (calibration): every voice at 0 dB.
  void set_voice_trim_enabled(bool enabled) {
    voice_trim_enabled_ = enabled;
    patch_index_ = -1;
  }

  // Patch index (0..31) from TIMBRE, with hysteresis.
  static int QuantizePatch(float timbre, int current) {
    float x = timbre * static_cast<float>(kDxVoicesPerBank);
    if (current < 0 || x < static_cast<float>(current) - 0.25f ||
        x > static_cast<float>(current) + 1.25f) {
      current = static_cast<int>(x);
    }
    CONSTRAIN(current, 0, kDxVoicesPerBank - 1);
    return current;
  }

  inline int patch_index() const { return patch_index_; }
  inline const fm::Patch& patch() const { return patch_; }

  void Render(const VoiceRender& r, StereoFrame* out, float* mono,
              size_t size) {
    // A new voice from the bank: load it into the four FM voices, and play it
    // at once if a key is down.
    int index = QuantizePatch(r.timbre, patch_index_);
    bool new_patch = false;
    if (r.bank != bank_ || index != patch_index_) {
      bank_ = r.bank;
      patch_index_ = index;
      patch_.Unpack(bank_ + index * kDxVoiceSize);
      for (int v = 0; v < kNumVoices; ++v) {
        voice_[v].SetPatch(&patch_);
      }
      lfo_.Set(patch_.modulations);
      new_patch = true;
      // The voice's calibrated level (built-in banks; user banks: 0 dB).
      patch_gain_ = 1.0f;
      for (int b = 0; b < kNumDxBuiltInBanks; ++b) {
        if (bank_ == kDxBuiltInBanks[b] && voice_trim_enabled_) {
          patch_gain_ = FastExp2(static_cast<float>(kDxVoiceTrim[b][index]) *
                                 (0.25f * 0.16609640f));
        }
      }
    }

    bool any_strike = false;
    for (int v = 0; v < kNumVoices; ++v) {
      any_strike = any_strike || r.strike[v];
    }
    if (any_strike || new_patch) {
      lfo_.Reset();
    }
    lfo_.Step(static_cast<float>(size));

    for (size_t n = 0; n < size; ++n) {
      out[n].l = out[n].r = 0.0f;
      mono[n] = 0.0f;
    }
    for (int v = 0; v < kNumVoices; ++v) {
      if (r.strike[v] || (new_patch && r.gate)) {
        voice_[v].Retrigger();
      }
      fm::Voice<6>::Parameters* p = &parameters_[v];
      p->gate = r.gate;
      p->note = r.note[v];
      p->brightness = r.character;
      p->pitch_mod = lfo_.pitch_mod();
      p->amp_mod = lfo_.amp_mod();
      // The carriers add into the first buffer (Plaits accumulates its
      // voices there), so it starts from silence for each voice.
      std::fill(&temp_[0], &temp_[3 * size], 0.0f);
      voice_[v].Render(*p, temp_, size);

      const float voice_gain = kDxGain * patch_gain_;
      float g = r.gain[v] * voice_gain;
      const float g_increment = r.gain_increment[v] * voice_gain;
      const float pan_l = r.pan_l[v];
      const float pan_r = r.pan_r[v];
      for (size_t n = 0; n < size; ++n) {
        float s = temp_[n] * g;
        g += g_increment;
        out[n].l += s * pan_l;
        out[n].r += s * pan_r;
        mono[n] += s;
      }
    }
    // Feedback operators can leave a DC offset (DX7II "Cello 1": more than
    // the signal's RMS), which would thump on every note and push one side
    // of the clipper: blocked before it.
    dc_blocker_.Process(out, size);
    for (size_t n = 0; n < size; ++n) {
      POLY4_PROBE(PROBE_DX_CLIP, out[n].l);
      POLY4_PROBE(PROBE_DX_CLIP, out[n].r);
      out[n].l = KneeClip(out[n].l, kDxClipKnee);
      out[n].r = KneeClip(out[n].r, kDxClipKnee);
      mono[n] *= 0.5f;
    }
  }

 private:
  fm::Voice<6> voice_[kNumVoices];
  fm::Voice<6>::Parameters parameters_[kNumVoices];
  fm::Lfo lfo_;
  fm::Patch patch_;
  const uint8_t* bank_;
  int patch_index_;
  float patch_gain_;          // the voice's calibrated level (linear)
  bool voice_trim_enabled_;
  DcBlocker dc_blocker_;
  float temp_[3 * kBlockSize];
};

}  // namespace poly4

#endif  // POLY4_DSP_DX_ENGINE_H_
