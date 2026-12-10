// Poly-4 — complete signal chain (MIT License).

#include "poly4/dsp/processor.h"

#include <cstring>

namespace poly4 {

#ifdef TEST
float lut_sine_ram[kSineLutSize + 1];
#else
float lut_sine_ram[kSineLutSize + 1] __attribute__((section(".ccmdata")));
#endif

void InitSineTable() {
  memcpy(lut_sine_ram, lut_sine, sizeof(lut_sine_ram));
}

using namespace stmlib;

void Processor::Init(uint8_t* delay_buffer, size_t delay_buffer_size,
                     int16_t* reverb_buffer, int16_t* predelay_buffer,
                     float* ensemble_buffer, float* rotary_buffer,
                     float* chorus_buffer) {
  InitSineTable();
  synth_.Init(ensemble_buffer, rotary_buffer);
  chorus_.Init(chorus_buffer);
  delay_.Init(delay_buffer, delay_buffer_size);
  reverb_.Init(reverb_buffer, predelay_buffer);
  master_.Init();
  mute_ = false;
  mute_gain_ = 0.0f;
  reverb_mix_ = 0.0f;
  global_mix_ = 1.0f;
  peak_ = 0.0f;
}

void Processor::Process(const ProcessorParams& p, const Config& config,
                        const ShortFrame* input, ShortFrame* output,
                        size_t size) {
  // 1. Synth (filter + envelope included).
  synth_.Render(p.synth, config, buffer_, size);

  // 2. External audio joins after the synth filter.
  const float kInputScale = 1.0f / 32768.0f;
  for (size_t n = 0; n < size; ++n) {
    buffer_[n].l = buffer_[n].l * kSynthGain +
        static_cast<float>(input[n].l) * kInputScale;
    buffer_[n].r = buffer_[n].r * kSynthGain +
        static_cast<float>(input[n].r) * kInputScale;
  }

  for (size_t n = 0; n < size; ++n) dry_[n] = buffer_[n];

  // 3. Chorus.
  chorus_.Process(p.chorus, buffer_, size);

  // 4. Delay.
  DelayParams delay = p.delay;
  delay.freeze = p.freeze;
  delay_.Process(delay, buffer_, size);

  // 5. Plate reverb (wet only), blended with an equal-power crossfade.
  ReverbParams reverb = p.reverb;
  reverb.freeze = p.freeze;
  reverb_.Process(reverb, buffer_, wet_, size);
  float dry_gain, wet_gain, dry_end, wet_end;
  EqualPower(reverb_mix_, &dry_gain, &wet_gain);
  EqualPower(p.reverb_mix, &dry_end, &wet_end);
  float inverse_size = 1.0f / static_cast<float>(size);
  float dry_step = (dry_end - dry_gain) * inverse_size;
  float wet_step = (wet_end - wet_gain) * inverse_size;
  reverb_mix_ = p.reverb_mix;
  for (size_t n = 0; n < size; ++n) {
    dry_gain += dry_step;
    wet_gain += wet_step;
    float w = wet_gain * kReverbWetGain;
    buffer_[n].l = buffer_[n].l * dry_gain + wet_[n].l * w;
    buffer_[n].r = buffer_[n].r * dry_gain + wet_[n].r * w;
  }

  // 6. Global dry/wet: the dry synth against the whole effects chain
  // (linear: the chain already contains the dry signal).
  float global = global_mix_;
  float global_step = (p.global_mix - global_mix_) * inverse_size;
  global_mix_ = p.global_mix;
  for (size_t n = 0; n < size; ++n) {
    global += global_step;
    buffer_[n].l = dry_[n].l + (buffer_[n].l - dry_[n].l) * global;
    buffer_[n].r = dry_[n].r + (buffer_[n].r - dry_[n].r) * global;
  }

  // 7. Master: width, volume, tape, DJ filter, limiter.
  master_.Process(p.master, buffer_, size);

  // 8. Mute ramp (flash writes), level meter, output.
  float output_level = static_cast<float>(config.output_level) / 255.0f * 32767.0f;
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
    output[n].l = static_cast<short>(l * output_level);
    output[n].r = static_cast<short>(r * output_level);
  }
  peak_ = peak;
}

}  // namespace poly4
