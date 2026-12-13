// Rain — complete signal chain (MIT License).
//
// four lanes + external audio in -> delay (a send: each lane chooses how
// much goes in; the echoes return on the DELAY page's BLEND) -> chorus ->
// plate reverb (equal-power mix) -> global dry/wet against the dry lanes ->
// master (width, volume, tape, DJ filter, limiter) -> codec. The effects and
// the master are Overcast's (poly4/dsp), unchanged; this file follows
// poly4/dsp/processor.cc with the lanes in place of the chord synth.

#ifndef RAIN_DSP_RAIN_PROCESSOR_H_
#define RAIN_DSP_RAIN_PROCESSOR_H_

#include "stmlib/stmlib.h"

#include "poly4/dsp/chorus.h"
#include "poly4/dsp/master.h"
#include "poly4/dsp/plate_reverb.h"
#include "poly4/dsp/tape_delay.h"
#include "rain/dsp/lane.h"
#include "rain/generator.h"

namespace rain {

struct ShortFrame {
  short l;
  short r;
};

struct ProcessorParams {
  LaneSoundParams lane[kNumLanes];
  // How much of each lane, and of the audio input, goes into the delay.
  float delay_send[kNumLanes];
  float delay_send_input;
  poly4::ChorusParams chorus;
  poly4::DelayParams delay;
  poly4::ReverbParams reverb;
  float reverb_mix;
  float global_mix;
  poly4::MasterParams master;
  bool freeze;
};

// Lanes level before external audio is summed in (as Overcast's kSynthGain).
const float kLanesGain = 0.5f;
const size_t kLaneBufferSize = 512;  // floats per lane (= kEnsembleBufferSize)
// CPU governor: above this load (measured on the module, per block) the
// quietest sounding lane fades out (4 ms), at most every kShedCooldown blocks.
const float kShedLoad = 0.85f;
const int32_t kShedCooldown = 6;

class Processor {
 public:
  Processor() { }
  ~Processor() { }

  // lane_buffers: kNumLanes x kLaneBufferSize floats.
  void Init(uint8_t* delay_buffer, size_t delay_buffer_size,
            int16_t* reverb_buffer, int16_t* predelay_buffer,
            float* chorus_buffer, float* lane_buffers);

  void NoteOn(int lane, const NoteEvent& e) { lane_[lane].NoteOn(e); }

  void Process(const ProcessorParams& p, const ShortFrame* input,
               ShortFrame* output, size_t size, float output_level);

  inline void set_mute(bool mute) { mute_ = mute; }
  // CPU load of the last block (0..1), from the cycle counter.
  inline void set_load(float load) { load_ = load; }
  inline uint32_t shed_count() const { return shed_count_; }
  inline float peak() const { return peak_; }
  inline float max_delay() const { return delay_.max_delay(); }
  inline const Lane& lane(int l) const { return lane_[l]; }

 private:
  Lane lane_[kNumLanes];
  poly4::Chorus chorus_;
  poly4::TapeDelay delay_;
  poly4::PlateReverb reverb_;
  poly4::Master master_;
  bool mute_;
  float mute_gain_;
  float load_;
  int32_t shed_cooldown_;
  uint32_t shed_count_;
  float reverb_mix_;
  float global_mix_;
  float peak_;

  StereoFrame buffer_[kBlockSize];
  StereoFrame lane_out_[kBlockSize];
  StereoFrame delay_bus_[kBlockSize];
  float delay_return_;
  StereoFrame dry_[kBlockSize];
  StereoFrame wet_[kBlockSize];

  DISALLOW_COPY_AND_ASSIGN(Processor);
};

}  // namespace rain

#endif  // RAIN_DSP_RAIN_PROCESSOR_H_
