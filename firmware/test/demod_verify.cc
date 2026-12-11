// Host-side verification of a Clouds firmware-update WAV.
// Links the *real* stm_audio_bootloader QPSK demodulator + packet decoder and
// replays clouds/bootloader/bootloader.cc's main loop, then compares the
// reconstructed flash image byte-for-byte with the original .bin.
//
// Erase/program stalls are simulated by dropping incoming samples after every
// 16 KB block (as the real MCU loses DMA samples while flash is busy).
//
// Build (from the eurorack repo root):
//   g++ -O2 -I. -o build/poly4_test/demod_verify poly4/test/demod_verify.cc \
//       stm_audio_bootloader/qpsk/demodulator.cc stm_audio_bootloader/qpsk/packet_decoder.cc
// Usage:
//   demod_verify firmware.wav firmware.bin [gain=1.0] [sector_erase_s=1.0] [write_s=0.07]

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cstdint>
#include <vector>

#include "stm_audio_bootloader/qpsk/packet_decoder.h"
#include "stm_audio_bootloader/qpsk/demodulator.h"

using namespace stm_audio_bootloader;

static const double kSampleRate = 48000.0;
static const double kModulationRate = 6000.0;
static const double kBitRate = 12000.0;
static const uint32_t kStartAddress = 0x08008000;
static const uint32_t kBlockSize = 16384;
static const uint16_t kPacketsPerBlock = kBlockSize / kPacketSize;
static const uint32_t kSectorBase[] = {
  0x08000000, 0x08004000, 0x08008000, 0x0800C000, 0x08010000, 0x08020000,
  0x08040000, 0x08060000, 0x08080000, 0x080A0000, 0x080C0000, 0x080E0000 };

static std::vector<int16_t> ReadWav(const char* path) {
  FILE* f = fopen(path, "rb");
  if (!f) { perror(path); exit(1); }
  std::vector<uint8_t> raw;
  uint8_t buf[65536];
  size_t n;
  while ((n = fread(buf, 1, sizeof(buf), f)) > 0) raw.insert(raw.end(), buf, buf + n);
  fclose(f);
  // Minimal RIFF walk: find "data" chunk.
  size_t p = 12;
  while (p + 8 <= raw.size()) {
    uint32_t sz;
    memcpy(&sz, &raw[p + 4], 4);
    if (!memcmp(&raw[p], "data", 4)) {
      std::vector<int16_t> s(sz / 2);
      memcpy(s.data(), &raw[p + 8], (sz / 2) * 2);
      return s;
    }
    p += 8 + sz;
  }
  fprintf(stderr, "no data chunk\n");
  exit(1);
}

int main(int argc, char** argv) {
  if (argc < 3) {
    fprintf(stderr, "usage: %s fw.wav fw.bin [gain] [sector_erase_s] [write_s]\n", argv[0]);
    return 2;
  }
  std::vector<int16_t> wav = ReadWav(argv[1]);
  FILE* fb = fopen(argv[2], "rb");
  if (!fb) { perror(argv[2]); return 1; }
  std::vector<uint8_t> bin;
  { uint8_t b[65536]; size_t n; while ((n = fread(b, 1, sizeof(b), fb)) > 0) bin.insert(bin.end(), b, b + n); }
  fclose(fb);
  double gain = argc > 3 ? atof(argv[3]) : 1.0;
  double erase_s = argc > 4 ? atof(argv[4]) : 1.0;
  double write_s = argc > 5 ? atof(argv[5]) : 0.07;

  static PacketDecoder decoder;
  static Demodulator demodulator;
  std::vector<uint8_t> flash(1024 * 1024, 0xff);
  static uint8_t rx_buffer[kBlockSize];

  // InitializeReception()
  decoder.Init(20000);
  demodulator.Init(
      kModulationRate / kSampleRate * 4294967296.0,
      kSampleRate / kModulationRate,
      2.0 * kSampleRate / kBitRate);
  demodulator.SyncCarrier(true);
  decoder.Reset();
  uint32_t current_address = kStartAddress;
  uint16_t packet_index = 0;

  size_t discard_samples = 8000;
  size_t pos = 0;
  size_t drop = 0;
  bool done = false, error = false;
  int blocks = 0;
  while (pos < wav.size() && !done && !error) {
    // "ISR": one 32-sample codec block.
    for (int k = 0; k < 32 && pos < wav.size(); ++k, ++pos) {
      if (drop) { --drop; continue; }   // MCU stalled on flash erase/program
      int32_t s = static_cast<int32_t>(wav[pos] * gain);
      if (s > 32767) s = 32767;
      if (s < -32768) s = -32768;
      int32_t sample = (s >> 4) + 2048;
      if (!discard_samples) demodulator.PushSample(sample);
      else --discard_samples;
    }
    // "Main loop" iteration.
    if (demodulator.state() == DEMODULATOR_STATE_OVERFLOW) { error = true; break; }
    demodulator.ProcessAtLeast(32);
    while (demodulator.available() && !error && !done) {
      uint8_t symbol = demodulator.NextSymbol();
      PacketDecoderState state = decoder.ProcessSymbol(symbol);
      switch (state) {
        case PACKET_DECODER_STATE_OK:
          memcpy(rx_buffer + (packet_index % kPacketsPerBlock) * kPacketSize,
                 decoder.packet_data(), kPacketSize);
          ++packet_index;
          if ((packet_index % kPacketsPerBlock) == 0) {
            bool is_sector = false;
            for (uint32_t b : kSectorBase) if (b == current_address) is_sector = true;
            memcpy(&flash[current_address - 0x08000000], rx_buffer, kBlockSize);
            current_address += kBlockSize;
            ++blocks;
            drop = static_cast<size_t>((is_sector ? erase_s : 0.0) * kSampleRate
                                       + write_s * kSampleRate);
            decoder.Reset();
            demodulator.SyncCarrier(false);
          } else {
            decoder.Reset();
            demodulator.SyncDecision();
          }
          break;
        case PACKET_DECODER_STATE_ERROR_SYNC:
        case PACKET_DECODER_STATE_ERROR_CRC:
          fprintf(stderr, "decoder error %d at packet %u (wav pos %.2fs)\n",
                  state, packet_index, pos / kSampleRate);
          error = true;
          break;
        case PACKET_DECODER_STATE_END_OF_TRANSMISSION:
          done = true;
          break;
        default:
          break;
      }
    }
  }

  size_t mismatches = 0;
  for (size_t i = 0; i < bin.size(); ++i) {
    if (flash[(kStartAddress - 0x08000000) + i] != bin[i]) ++mismatches;
  }
  printf("packets=%u blocks=%d eot=%s error=%s bin=%zu B mismatches=%zu gain=%.3f erase=%.2fs\n",
         packet_index, blocks, done ? "yes" : "no", error ? "yes" : "no",
         bin.size(), mismatches, gain, erase_s);
  return (done && !error && mismatches == 0) ? 0 : 1;
}
