// Overcast — DX7 voice banks (MIT License).

#ifndef POLY4_DSP_DX_DX_BANKS_H_
#define POLY4_DSP_DX_DX_BANKS_H_

#include "stmlib/stmlib.h"

namespace poly4 {

const int kDxVoicesPerBank = 32;
const int kDxVoiceSize = 128;                               // packed SysEx voice
const int kDxBankSize = kDxVoicesPerBank * kDxVoiceSize;    // 4096 bytes
const int kNumDxBuiltInBanks = 4;
const int kNumDxUserBanks = 3;                              // in the setup block
const int kNumDxBanks = kNumDxBuiltInBanks + kNumDxUserBanks;

extern const uint8_t kDxBuiltInBanks[kNumDxBuiltInBanks][kDxBankSize];

// Level of each built-in voice, in quarter dB (poly4/test/headroom_test.cc
// --calibrate-dx): every voice plays at the same loudness, with headroom
// under the engine's clipper. Voices of user banks play at 0 dB.
extern const int8_t kDxVoiceTrim[kNumDxBuiltInBanks][kDxVoicesPerBank];

}  // namespace poly4

#endif  // POLY4_DSP_DX_DX_BANKS_H_
