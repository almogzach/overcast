// Rain — one lane: a sound (engine) playing the generator's notes, with its
// own note envelopes, Juno filter and level (MIT License).

#ifndef RAIN_DSP_LANE_H_
#define RAIN_DSP_LANE_H_

#include "stmlib/stmlib.h"

#include "rain/dsp/mono_juno_filter.h"
#include "rain/dsp/lane_dx.h"
#include "rain/dsp/lane_engines.h"
#include "rain/generator.h"
#include "rain/rain_params.h"

namespace rain {

using poly4::StereoFrame;
using poly4::kBlockSize;
using poly4::kSampleRate;

// Per-lane sound parameters (block rate).
struct LaneSoundParams {
  int sound;           // Sound
  float timbre;        // 0..1
  float character;     // 0..1
  float cutoff;        // 0..1 (250 Hz .. 14.4 kHz)
  float attack;        // 0..1 (1 ms .. 8 s)
  float release;       // 0..1 (30 ms .. 12 s)
  float filter_env;    // 0..1: note envelope -> cutoff, up to 3 octaves
};

const float kAttackMin = 0.001f;    // seconds
const float kAttackMax = 8.0f;
const float kReleaseMin = 0.03f;
const float kReleaseMax = 12.0f;
const float kStealFade = 0.004f;    // seconds: a stolen voice fades this fast
const float kLaneSilent = 0.02f;    // envelope level counted as silent
const float kNothingToShed = 10.0f;

enum VoiceStage {
  VOICE_IDLE,
  VOICE_ATTACK,
  VOICE_SUSTAIN,
  VOICE_RELEASE,
  VOICE_STEAL    // fading out fast, then plays the waiting note
};

class Lane {
 public:
  Lane() { }
  ~Lane() { }

  // fx_buffer: kEnsembleBufferSize floats for the engines' ensemble or
  // rotary stage (one engine plays at a time).
  void Init(float* fx_buffer, const poly4::fm::Algorithms<6>* algorithms);

  void NoteOn(const NoteEvent& e);

  // CPU governor: fades the sounding voice out fast (4 ms). Returns false if
  // nothing was sounding.
  bool Shed();
  // The level of the lane's quietest sounding voice, + 1 unless it is
  // releasing (kNothingToShed: none sounds).
  float SheddableLevel() const;

  // Adds the lane into out.
  void Render(const LaneSoundParams& p, StereoFrame* out, size_t size);

  inline int sound() const { return sound_; }
  inline float level() const { return latest_envelope_; }
  // Test hooks.
  inline const lane::DxLaneEngine& dx() const { return dx_; }
  inline VoiceStage stage(int v) const { return voice_[v].stage; }
  inline float voice_note(int v) const { return voice_[v].note; }

 private:
  struct Voice {
    VoiceStage stage;
    float envelope;      // 0..1
    float gain;          // last block's gain
    float note;
    float pan;
    float velocity;
    int32_t gate;        // blocks left with the key down
    bool strike;
    uint32_t age;
    NoteEvent waiting;   // played once a stolen voice has faded
    float steal_step;
  };

  void StartVoice(Voice* v, const NoteEvent& e);
  void SwitchSound(int sound);
  float TrimDb(const LaneSoundParams& p) const;

  lane::StringsEngine strings_;
  lane::OrganEngine organ_;
  lane::ChoirEngine choir_;
  lane::FmEngine fm_;
  lane::DxLaneEngine dx_;
  MonoJunoFilter mono_filter_;
  float* fx_buffer_;

  int sound_;
  float fade_;         // sound switch crossfade (0..1)
  float trim_;
  float post_gain_;
  Voice voice_[kLaneVoices];
  uint32_t age_;
  float latest_envelope_;
  int latest_voice_;
  float pan_l_;        // last block's pan gains (-1: none yet)
  float pan_r_;

  StereoFrame buffer_[kBlockSize];
  float mono_[kBlockSize];

  DISALLOW_COPY_AND_ASSIGN(Lane);
};

}  // namespace rain

#endif  // RAIN_DSP_LANE_H_
