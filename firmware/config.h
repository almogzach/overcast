// Poly-4 — user-configurable settings block (MIT License).
//
// The block lives at a fixed flash address (section .poly4_config, right
// after the vector table at 0x08008200) so that an external configurator can
// patch it into the firmware image and regenerate the update WAV without a
// compiler. It is protected by a magic number, a version, its size and a
// CRC32 (zlib polynomial) over every byte that precedes the crc field. If
// any check fails, the firmware falls back to a built-in copy of the
// defaults.

#ifndef POLY4_CONFIG_H_
#define POLY4_CONFIG_H_

#include <cstddef>

#include "stmlib/stmlib.h"

#include "poly4/params.h"

namespace poly4 {

const uint32_t kConfigMagic = 0x46433450;  // "P4CF" little-endian.
const uint16_t kConfigVersion = 4;

struct Config {
  uint32_t magic;
  uint16_t version;
  uint16_t size;
  int16_t chord_table[kNumTables][kNumChords][kNumVoices];  // cents
  uint16_t note_value_milli[kNumNoteValues];  // beats x 1000 (1/4 = 1000)
  uint8_t slot_engine[kNumSlots];             // EngineId per save slot
  // v4: every engine setting (the first kNumSlotParams ParamIds) starts per
  // slot, and each slot has its own play mode.
  uint8_t slot_param[kNumSlots][kNumSlotParams];  // 0..255
  uint8_t slot_drone[kNumSlots];              // 1 = drone, 0 = triggered
  uint8_t layer_map[LAYER_LAST][kNumLayeredKnobs];  // ParamId or kParamNone
  uint8_t cv_map[3];                          // ParamId for SIZE/TEXTURE/BLEND CV
  uint8_t chord_cv_mode;                      // 0 = 1 chord per semitone, 1 = wide
  uint8_t clock_ppqn;                         // clock pulses per quarter note
  uint8_t octave_lock_default;
  uint8_t root_at_noon;                       // MIDI note: PITCH at noon, 0 V
  uint8_t led_brightness;                     // 0..255
  uint8_t output_level;                       // 0..255 -> 0..1 of full scale
  uint8_t voct_quantize;                      // 1 = snap the V/OCT root to semitones
  uint8_t param_default[kMaxParams];          // 0..255, global parameters
                                              // (slot entries unused in v4)
  // Starting values: 0 keeps the saved panel state (as before v0.8). Any
  // other value makes the module start from the starting values above until
  // a save made with this same id exists. The configurator picks a fresh
  // random id when asked to start from new values.
  uint16_t defaults_id;
  uint8_t reserved[98];                       // room to grow without a new layout
  uint32_t crc;
};

static_assert(sizeof(Config) == 640, "Config layout changed: update the generator and configurator");
static_assert(offsetof(Config, slot_param) == 420, "slot_param offset (configurator)");
static_assert(offsetof(Config, root_at_noon) == 500, "root_at_noon offset (configurator)");
static_assert(offsetof(Config, defaults_id) == 536, "defaults_id offset (configurator)");

// Firmware image footer, appended by poly4/tools/finalize_bin.py right after
// the last byte of the image (4-byte aligned). The CRC32 (zlib) covers the
// whole image except the config block, so the configurator can patch the
// config without re-stamping the image.
struct ImageFooter {
  uint32_t magic;
  uint32_t length;        // bytes from the application base to the footer
  uint32_t crc;
  uint32_t crc_inverse;   // ~crc
};
const uint32_t kImageMagic = 0x4d493450;  // "P4IM" little-endian.
const uint32_t kConfigOffset = 0x200;     // config block offset in the image

// Checks the application image against its footer.
bool VerifyImage(const uint8_t* base, const ImageFooter* footer);

// Header, CRC and every index the firmware dereferences.
bool ConfigIsValid(const Config& c);

// Returns the validated config from flash, or the built-in defaults.
const Config& GetConfig();
bool ConfigFromFlashIsValid();
uint32_t Crc32(const void* data, size_t size);
uint32_t Crc32Update(uint32_t crc, const void* data, size_t size);

// Built-in defaults (identical to what the generator writes into the flash
// block before it is finalized).
extern const Config kDefaultConfig;

}  // namespace poly4

#endif  // POLY4_CONFIG_H_
