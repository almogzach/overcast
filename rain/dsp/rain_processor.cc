// Rain — complete signal chain (MIT License).

#include "rain/dsp/rain_processor.h"

#include <cstring>

#include "poly4/resources.h"

namespace poly4 {

// Overcast keeps its sine table in CCM (poly4/dsp/processor.cc, not linked
// here): the same table for the shared engines and effects.
#ifdef TEST
float lut_sine_ram[kSineLutSize + 1];
#else
float lut_sine_ram[kSineLutSize + 1] __attribute__((section(".ccmdata")));
#endif

void InitSineTable() {
  memcpy(lut_sine_ram, lut_sine, sizeof(lut_sine_ram));
}

}  // namespace poly4

namespace rain {

using namespace poly4;

// The DX7 algorithm table (3 KB), shared by the four lanes, in CCM.
#ifdef TEST
static fm::Algorithms<6> dx_algorithms;
#else
static fm::Algorithms<6> dx_algorithms __attribute__((section(".ccmdata")));
#endif

void Processor::Init(uint8_t* delay_buffer, size_t delay_buffer_size,
                     int16_t* reverb_buffer, int16_t* predelay_buffer,
                     float* chorus_buffer, float* lane_buffers) {
  InitSineTable();
  dx_algorithms.Init();
  for (int l = 0; l < kNumLanes; ++l) {
    lane_[l].Init(lane_buffers + l * kLaneBufferSize, &dx_algorithms);
  }
  chorus_.Init(chorus_buffer);
  delay_.Init(delay_buffer, delay_buffer_size);
  reverb_.Init(reverb_buffer, predelay_buffer);
  master_.Init();
  mute_ = false;
  mute_gain_ = 0.0f;
  load_ = 0.0f;
  shed_cooldown_ = 0;
  shed_count_ = 0;
  reverb_mix_ = 0.0f;
  delay_return_ = 0.0f;
  global_mix_ = 1.0f;
  peak_ = 0.0f;
}

void Processor::Process(const ProcessorParams& p, const ShortFrame* input,
                        ShortFrame* output, size_t size, float output_level) {
  // 0. CPU governor: past kShedLoad, the quietest lane fades out.
  if (shed_cooldown_ > 0) --shed_cooldown_;
  if (load_ > kShedLoad && shed_cooldown_ == 0) {
    int quietest = -1;
    float level = kNothingToShed;
    for (int l = 0; l < kNumLanes; ++l) {
      float x = lane_[l].SheddableLevel();
      if (x < level) {
        level = x;
        quietest = l;
      }
    }
    if (quietest >= 0 && lane_[quietest].Shed()) {
      ++shed_count_;
      shed_cooldown_ = kShedCooldown;
    }
  }

  // 1. Lanes (each with its own filter and envelopes) and the audio input,
  // into the main bus and, as much as each one sends, the delay bus.
  const float kInputScale = 1.0f / 32768.0f;
  for (size_t n = 0; n < size; ++n) {
    buffer_[n].l = buffer_[n].r = 0.0f;
    delay_bus_[n].l = delay_bus_[n].r = 0.0f;
  }
  for (int l = 0; l < kNumLanes; ++l) {
    float send = p.delay_send[l];
    CONSTRAIN(send, 0.0f, 1.0f);
    if (send <= 0.0f) {
      lane_[l].Render(p.lane[l], buffer_, size);
      continue;
    }
    for (size_t n = 0; n < size; ++n) lane_out_[n].l = lane_out_[n].r = 0.0f;
    lane_[l].Render(p.lane[l], lane_out_, size);
    for (size_t n = 0; n < size; ++n) {
      buffer_[n].l += lane_out_[n].l;
      buffer_[n].r += lane_out_[n].r;
      delay_bus_[n].l += lane_out_[n].l * send;
      delay_bus_[n].r += lane_out_[n].r * send;
    }
  }
  float input_send = p.delay_send_input;
  CONSTRAIN(input_send, 0.0f, 1.0f);
  for (size_t n = 0; n < size; ++n) {
    float in_l = static_cast<float>(input[n].l) * kInputScale;
    float in_r = static_cast<float>(input[n].r) * kInputScale;
    buffer_[n].l = buffer_[n].l * kLanesGain + in_l;
    buffer_[n].r = buffer_[n].r * kLanesGain + in_r;
    delay_bus_[n].l = delay_bus_[n].l * kLanesGain + in_l * input_send;
    delay_bus_[n].r = delay_bus_[n].r * kLanesGain + in_r * input_send;
  }
  for (size_t n = 0; n < size; ++n) dry_[n] = buffer_[n];

  // 2. Delay, as a send: Overcast's tape delay, fully wet, on the delay bus;
  // the echoes return at the DELAY page's BLEND (equal-power wet gain: the
  // same echo level as Overcast's mix knob, the dry lanes untouched).
  DelayParams delay = p.delay;
  delay.freeze = p.freeze;
  delay.mix = 1.0f;
  delay_.Process(delay, delay_bus_, size);
  float unused, return_end;
  EqualPower(p.delay.mix, &unused, &return_end);
  float return_gain = delay_return_;
  float inverse_size = 1.0f / static_cast<float>(size);
  float return_step = (return_end - delay_return_) * inverse_size;
  delay_return_ = return_end;
  for (size_t n = 0; n < size; ++n) {
    return_gain += return_step;
    buffer_[n].l += delay_bus_[n].l * return_gain;
    buffer_[n].r += delay_bus_[n].r * return_gain;
  }

  // 3. Chorus (every lane, and the echoes).
  chorus_.Process(p.chorus, buffer_, size);

  // 4. Plate reverb (wet only), equal-power crossfade.
  ReverbParams reverb = p.reverb;
  reverb.freeze = p.freeze;
  reverb_.Process(reverb, buffer_, wet_, size);
  float dry_gain, wet_gain, dry_end, wet_end;
  EqualPower(reverb_mix_, &dry_gain, &wet_gain);
  EqualPower(p.reverb_mix, &dry_end, &wet_end);
  float dry_step = (dry_end - dry_gain) * inverse_size;
  float wet_step = (wet_end - wet_gain) * inverse_size;
  reverb_mix_ = p.reverb_mix;
  for (size_t n = 0; n < size; ++n) {
    dry_gain += dry_step;
    wet_gain += wet_step;
    buffer_[n].l = buffer_[n].l * dry_gain + wet_[n].l * wet_gain;
    buffer_[n].r = buffer_[n].r * dry_gain + wet_[n].r * wet_gain;
  }

  // 5. Global dry/wet: the dry lanes against the whole effects chain.
  float global = global_mix_;
  float global_step = (p.global_mix - global_mix_) * inverse_size;
  global_mix_ = p.global_mix;
  for (size_t n = 0; n < size; ++n) {
    global += global_step;
    buffer_[n].l = dry_[n].l + (buffer_[n].l - dry_[n].l) * global;
    buffer_[n].r = dry_[n].r + (buffer_[n].r - dry_[n].r) * global;
  }

  // 6. Master: width, volume, tape, DJ filter, limiter.
  master_.Process(p.master, buffer_, size);

  // 7. Mute ramp (flash writes), level meter, output.
  float level = output_level * 32767.0f;
  float mute_target = mute_ ? 0.0f : 1.0f;
  const float kMuteStep = 1.0f / (0.004f * kSampleRate);
  float peak = peak_ * 0.995f;
  for (size_t n = 0; n < size; ++n) {
    if (mute_gain_ < mute_target) {
      mute_gain_ += kMuteStep;
      if (mute_gain_ > mute_target) mute_gain_ = mute_target;
    } else if (mute_gain_ > mute_target) {
      mute_gain_ -= kMuteStep;
      if (mute_gain_ < mute_target) mute_gain_ = mute_target;
    }
    float l = buffer_[n].l * mute_gain_;
    float r = buffer_[n].r * mute_gain_;
    float a = fabsf(l) > fabsf(r) ? fabsf(l) : fabsf(r);
    if (a > peak) peak = a;
    output[n].l = static_cast<short>(l * level);
    output[n].r = static_cast<short>(r * level);
  }
  peak_ = peak;
}

}  // namespace rain
