// Poly-4 — complete signal chain (MIT License).
//
// synth (4 voices, Juno filter, envelope) -> + external audio in -> chorus
// -> delay -> plate reverb (equal-power mix) -> global dry/wet against the
// dry synth -> master (width, volume, tape, DJ filter, limiter) -> codec.

#ifndef POLY4_DSP_PROCESSOR_H_
#define POLY4_DSP_PROCESSOR_H_

#include "stmlib/stmlib.h"

#include "poly4/config.h"
#include "poly4/dsp/chorus.h"
#include "poly4/dsp/dsp_util.h"
#include "poly4/dsp/master.h"
#include "poly4/dsp/plate_reverb.h"
#include "poly4/dsp/synth.h"
#include "poly4/dsp/tape_delay.h"

namespace poly4 {

struct ShortFrame {
  short l;
  short r;
};

struct ProcessorParams {
  SynthParams synth;
  ChorusParams chorus;
  DelayParams delay;
  ReverbParams reverb;
  float reverb_mix;      // 0..1
  float global_mix;      // 0..1 (dry synth .. whole effects chain)
  MasterParams master;
  bool freeze;
};

// Synth level before external audio is summed in (headroom for 4 voices).
const float kSynthGain = 0.5f;
// Reverb wet level, so that 100% wet sits near the dry level.
const float kReverbWetGain = 1.0f;

class Processor {
 public:
  Processor() { }
  ~Processor() { }

  void Init(uint8_t* delay_buffer, size_t delay_buffer_size,
            int16_t* reverb_buffer, int16_t* predelay_buffer,
            float* ensemble_buffer, float* rotary_buffer,
            float* chorus_buffer);

  void Process(const ProcessorParams& p, const Config& config,
               const ShortFrame* input, ShortFrame* output, size_t size);

  inline void set_mute(bool mute) { mute_ = mute; }
  inline float peak() const { return peak_; }
  inline float max_delay() const { return delay_.max_delay(); }
  inline Synth* mutable_synth() { return &synth_; }
  inline const Master& master() const { return master_; }

 private:
  Synth synth_;
  Chorus chorus_;
  TapeDelay delay_;
  PlateReverb reverb_;
  Master master_;
  volatile bool mute_;  // set by the main loop, read by the audio interrupt
  float mute_gain_;
  float reverb_mix_;
  float global_mix_;
  float peak_;

  StereoFrame buffer_[kBlockSize];
  StereoFrame dry_[kBlockSize];
  StereoFrame wet_[kBlockSize];

  DISALLOW_COPY_AND_ASSIGN(Processor);
};

}  // namespace poly4

#endif  // POLY4_DSP_PROCESSOR_H_
