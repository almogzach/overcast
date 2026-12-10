// Poly-4 — shared chord envelope (MIT License).
//
// Attack / sustain / release envelope driven by a gate. A short trigger still
// produces a complete attack (attack always runs to the top before release),
// so both triggers and gates work. In drone mode the gate is held high.

#ifndef POLY4_DSP_ENVELOPE_H_
#define POLY4_DSP_ENVELOPE_H_

#include "stmlib/stmlib.h"

#include "poly4/dsp/dsp_util.h"

namespace poly4 {

enum EnvelopeStage {
  ENV_STAGE_IDLE,
  ENV_STAGE_ATTACK,
  ENV_STAGE_SUSTAIN,
  ENV_STAGE_RELEASE
};

class Envelope {
 public:
  Envelope() { }
  ~Envelope() { }

  void Init() {
    value_ = 0.0f;
    stage_ = ENV_STAGE_IDLE;
    attack_increment_ = 0.001f;
    release_coefficient_ = 0.999f;
    gate_ = false;
  }

  // attack_seconds / release_seconds: block-rate parameters.
  void Configure(float attack_seconds, float release_seconds) {
    attack_increment_ = 1.0f / (attack_seconds * kSampleRate);
    // -60 dB (x 0.001) over the release time.
    float coefficient = 1.0f - 6.9078f / (release_seconds * kSampleRate);
    CONSTRAIN(coefficient, 0.9f, 0.9999995f);
    release_coefficient_ = coefficient;
  }

  // Rising edge (re)starts the attack from the current value: no clicks.
  void Trigger() {
    stage_ = ENV_STAGE_ATTACK;
  }

  void set_gate(bool gate) {
    if (gate && !gate_) {
      Trigger();
    }
    gate_ = gate;
    if (!gate_ && stage_ == ENV_STAGE_SUSTAIN) {
      stage_ = ENV_STAGE_RELEASE;
    }
  }

  inline float Next() {
    switch (stage_) {
      case ENV_STAGE_ATTACK:
        value_ += attack_increment_;
        if (value_ >= 1.0f) {
          value_ = 1.0f;
          stage_ = gate_ ? ENV_STAGE_SUSTAIN : ENV_STAGE_RELEASE;
        }
        break;
      case ENV_STAGE_RELEASE:
        value_ *= release_coefficient_;
        if (value_ < 1.0e-5f) {
          value_ = 0.0f;
          stage_ = ENV_STAGE_IDLE;
        }
        break;
      default:
        break;
    }
    return value_;
  }

  // Ends an attack or sustain now: straight to the release stage from the
  // current level (v1.0: switching to a triggered slot).
  void Release() {
    if (stage_ == ENV_STAGE_ATTACK || stage_ == ENV_STAGE_SUSTAIN) {
      stage_ = ENV_STAGE_RELEASE;
    }
  }

  inline float value() const { return value_; }
  inline EnvelopeStage stage() const { return stage_; }

 private:
  float value_;
  EnvelopeStage stage_;
  float attack_increment_;
  float release_coefficient_;
  bool gate_;

  DISALLOW_COPY_AND_ASSIGN(Envelope);
};

}  // namespace poly4

#endif  // POLY4_DSP_ENVELOPE_H_
