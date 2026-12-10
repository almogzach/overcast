// Poly-4 — stereo delay, clean digital to worn tape (MIT License).

#include "poly4/dsp/tape_delay.h"

#include <cstring>

#include "stmlib/utils/random.h"

namespace poly4 {

using namespace stmlib;

static const float kXfadeStep = 1.0f / 1024.0f;  // 32 ms head crossfade

#ifdef TEST
uint32_t delay_decode_ram[2048];
#else
uint32_t delay_decode_ram[2048] __attribute__((section(".ccmdata")));
#endif

void TapeDelay::Init(uint8_t* buffer, size_t buffer_size_bytes) {
  for (int32_t code = 0; code < 2048; ++code) {
    union { uint32_t i; float f; } u;
    u.f = Decode(code);
    delay_decode_ram[code] = u.i;
  }
  buffer_ = buffer;
  num_frames_ = static_cast<int32_t>(buffer_size_bytes / 3);
  memset(buffer_, 0, static_cast<size_t>(num_frames_) * 3);
  write_ = 0;
  head_a_ = head_b_ = 12000.0f;
  xfade_ = 0.0f;
  xfading_ = false;
  reverse_length_[0] = reverse_length_[1] = 12000;
  reverse_counter_[0] = 0;
  reverse_counter_[1] = 6000;
  for (int h = 0; h < 2; ++h) {
    reverse_increment_[h] = 2147483648u / 12000u;
    reverse_phase_[h] = reverse_increment_[h] *
        static_cast<uint32_t>(reverse_counter_[h]);
  }
  lp_[0] = lp_[1] = 0.0f;
  hp_[0] = hp_[1] = 0.0f;
  lp_coefficient_ = 1.0f;
  hp_coefficient_ = 0.004f;
  modulation_ = 0.0f;
  wow_phase_ = 0.0f;
  flutter_phase_ = 0.0f;
  drift_ = drift_target_ = 0.0f;
  mix_ = 0.0f;
}

void TapeDelay::Process(const DelayParams& p, StereoFrame* in_out, size_t size) {
  float target = p.time;
  CONSTRAIN(target, 16.0f, max_delay());
  float inverse_size = 1.0f / static_cast<float>(size);

  if (p.freeze) {
    // Freeze uses a single, static, integer head: finish any crossfade now.
    if (xfading_) {
      head_a_ = head_b_;
      xfading_ = false;
    }
  } else if (!xfading_ && fabsf(target - head_a_) > 0.5f) {
    head_b_ = target;
    xfade_ = 0.0f;
    xfading_ = true;
  }

  int pattern = p.reverse ? DELAY_PATTERN_REVERSE : DELAY_PATTERN_PING_PONG;

  // --- Record path tone: left of noon more bass (treble rolled off), right
  // of noon more treble (bass rolled off). One-pole filters, 6 dB/oct.
  float tone = p.tone;
  float lp_hz = 16000.0f;
  float hp_hz = 20.0f;
  if (tone < 0.48f) {
    lp_hz = ExpMap(tone / 0.48f, 1200.0f, 16000.0f);
  } else if (tone > 0.52f) {
    hp_hz = ExpMap((tone - 0.52f) / 0.48f, 20.0f, 700.0f);
  }
  float lp_target = OnePoleCoefficient(kSampleRate / (6.2831853f * lp_hz));
  float hp_target = OnePoleCoefficient(kSampleRate / (6.2831853f * hp_hz));
  float lp_coefficient = lp_coefficient_;
  float lp_step = (lp_target - lp_coefficient_) * inverse_size;
  float hp_coefficient = hp_coefficient_;
  float hp_step = (hp_target - hp_coefficient_) * inverse_size;
  lp_coefficient_ = lp_target;
  hp_coefficient_ = hp_target;

  float gain = FeedbackGain(p.feedback);

  // --- Wow and flutter (head modulation, samples). First half of the knob:
  // wow (0.6 Hz + a slower sine + random drift), up to +-6 cents at noon and
  // +-10 cents at the end. Second half adds flutter (5.5 Hz), up to 0.3%.
  float block = static_cast<float>(size);
  wow_phase_ += 0.6f * block / kSampleRate;
  if (wow_phase_ >= 1.0f) wow_phase_ -= 1.0f;
  flutter_phase_ += 5.5f * block / kSampleRate;
  if (flutter_phase_ >= 1.0f) flutter_phase_ -= 1.0f;
  if (Random::GetWord() % 400 == 0) {
    drift_target_ = Random::GetFloat() * 2.0f - 1.0f;
  }
  drift_ += 0.003f * (drift_target_ - drift_);
  float w = p.wow;
  CONSTRAIN(w, 0.0f, 1.0f);
  float wow_depth, flutter_depth;
  if (w < 0.5f) {
    wow_depth = 30.0f * (2.0f * w) * (2.0f * w);
    flutter_depth = 0.0f;
  } else {
    wow_depth = 30.0f + 18.0f * (2.0f * w - 1.0f);
    flutter_depth = 2.8f * (2.0f * w - 1.0f);
  }
  float target_modulation =
      wow_depth * (0.6f * SineF(wow_phase_) +
                   0.25f * SineF(1.61f * wow_phase_ + 0.3f) + 0.15f * drift_) +
      flutter_depth * SineF(flutter_phase_);
  float modulation = modulation_;
  float modulation_step = (target_modulation - modulation_) * inverse_size;
  modulation_ = target_modulation;

  // Equal-power dry/wet: gains computed at the block edges, ramped linearly.
  float dry_gain, wet_gain, dry_end, wet_end;
  EqualPower(mix_, &dry_gain, &wet_gain);
  EqualPower(p.mix, &dry_end, &wet_end);
  float dry_step = (dry_end - dry_gain) * inverse_size;
  float wet_step = (wet_end - wet_gain) * inverse_size;
  mix_ = p.mix;

  int32_t reverse_target = static_cast<int32_t>(head_a_);
  CONSTRAIN(reverse_target, 800, (num_frames_ - 16) / 2);

  for (size_t n = 0; n < size; ++n) {
    float in_l = in_out[n].l;
    float in_r = in_out[n].r;
    float wet_l, wet_r;
    dry_gain += dry_step;
    wet_gain += wet_step;
    lp_coefficient += lp_step;
    hp_coefficient += hp_step;
    modulation += modulation_step;

    if (p.freeze) {
      int32_t d = static_cast<int32_t>(head_a_ + 0.5f);
      const uint8_t* src = &buffer_[Wrap(write_ - d) * 3];
      uint8_t* dst = &buffer_[write_ * 3];
      dst[0] = src[0];  // bit-exact loop
      dst[1] = src[1];
      dst[2] = src[2];
      ReadFrame(write_, &wet_l, &wet_r);
    } else {
      float offset = modulation;
      float y_l = 0.0f, y_r = 0.0f;
      if (pattern != DELAY_PATTERN_REVERSE) {
        Read(SafeDelay(head_a_ + offset), &y_l, &y_r);
      }
      if (xfading_ && pattern != DELAY_PATTERN_REVERSE) {
        float b_l, b_r;
        Read(SafeDelay(head_b_ + offset), &b_l, &b_r);
        y_l += (b_l - y_l) * xfade_;
        y_r += (b_r - y_r) * xfade_;
        xfade_ += kXfadeStep;
        if (xfade_ >= 1.0f) {
          head_a_ = head_b_;
          xfading_ = false;
          xfade_ = 0.0f;
        }
      } else if (xfading_) {
        head_a_ = head_b_;  // reverse heads pick up the new time themselves
        xfading_ = false;
      }

      float w_l, w_r;
      float send_l, send_r;
      switch (pattern) {
        case DELAY_PATTERN_MONO:
          {
            float m = 0.5f * (y_l + y_r);
            wet_l = wet_r = m;
            send_l = send_r = m;
            w_l = w_r = 0.5f * (in_l + in_r);
          }
          break;
        case DELAY_PATTERN_PING_PONG:
          wet_l = y_l;
          wet_r = y_r;
          send_l = y_r;  // cross feedback
          send_r = y_l;
          w_l = 0.5f * (in_l + in_r);
          w_r = 0.0f;
          break;
        case DELAY_PATTERN_MULTI_TAP:
          {
            float a_l, a_r, b_l, b_r;
            Read(SafeDelay(0.5f * head_a_ + offset), &a_l, &a_r);
            Read(SafeDelay(0.75f * head_a_ + offset), &b_l, &b_r);
            wet_l = 0.8f * (y_l + 0.38f * a_l);
            wet_r = 0.8f * (y_r + 0.62f * b_r);
            send_l = y_l;
            send_r = y_r;
            w_l = in_l;
            w_r = in_r;
          }
          break;
        default:  // DELAY_PATTERN_REVERSE
          {
            float r_l = 0.0f, r_r = 0.0f, window_sum = 0.0f;
            for (int h = 0; h < 2; ++h) {
              int32_t c = reverse_counter_[h];
              int32_t length = reverse_length_[h];
              float l, r;
              ReadFrame(Wrap(write_ - (2 * c + 2)), &l, &r);
              // sin^2(pi c / length) from an integer phase (no division).
              float window = Sine(reverse_phase_[h]);
              reverse_phase_[h] += reverse_increment_[h];
              window *= window;
              window_sum += window;
              r_l += window * l;
              r_r += window * r;
              if (++c >= length) {
                c = 0;
                reverse_length_[h] = reverse_target;
                reverse_phase_[h] = 0;
                reverse_increment_[h] = 2147483648u /
                    static_cast<uint32_t>(reverse_target);
              }
              reverse_counter_[h] = c;
            }
            // The two heads are 180 degrees apart (windows sum to 1); after a
            // time change their lengths differ until both restart, so
            // normalize to keep the gain at or below unity.
            if (window_sum > 1.0f) {
              float normalize = 1.0f / window_sum;
              r_l *= normalize;
              r_r *= normalize;
            }
            wet_l = r_l;
            wet_r = r_r;
            send_l = r_l;
            send_r = r_r;
            w_l = in_l;
            w_r = in_r;
          }
          break;
      }

      // Record path: input + feedback -> tone (high-pass, low-pass) ->
      // transparent knee -> 12-bit float.
      w_l += gain * send_l;
      w_r += gain * send_r;
      hp_[0] += hp_coefficient * (w_l - hp_[0]);
      lp_[0] += lp_coefficient * ((w_l - hp_[0]) - lp_[0]);
      hp_[1] += hp_coefficient * (w_r - hp_[1]);
      lp_[1] += lp_coefficient * ((w_r - hp_[1]) - lp_[1]);
      float o_l = lp_[0];
      float o_r = lp_[1];
      WriteCodes(write_, Encode(KneeClip(o_l, 0.7f)), Encode(KneeClip(o_r, 0.7f)));
    }

    in_out[n].l = in_l * dry_gain + wet_l * wet_gain;
    in_out[n].r = in_r * dry_gain + wet_r * wet_gain;

    if (++write_ >= num_frames_) write_ = 0;
  }
}

}  // namespace poly4
