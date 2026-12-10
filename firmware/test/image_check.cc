// Poly-4 — runs the firmware's own boot checks on a flash image file:
// VerifyImage (footer CRC) and ConfigIsValid (config block at 0x200).
//   image_check <image.bin>   (application image, base 0x08008000)
// Exit 0 when both pass. Prints the config fields the configurator writes.
#include <cstdio>
#include <cstring>
#include <vector>

#include "poly4/config.h"

using namespace poly4;

int main(int argc, char** argv) {
  if (argc < 2) { fprintf(stderr, "usage: image_check image.bin\n"); return 2; }
  FILE* f = fopen(argv[1], "rb");
  if (!f) { perror(argv[1]); return 2; }
  std::vector<uint8_t> image;
  uint8_t buffer[4096];
  size_t n;
  while ((n = fread(buffer, 1, sizeof(buffer), f)) > 0) image.insert(image.end(), buffer, buffer + n);
  fclose(f);
  // The footer is the last 16 bytes of a finalized image.
  if (image.size() < kConfigOffset + sizeof(Config) + sizeof(ImageFooter)) {
    printf("image too small\n");
    return 1;
  }
  std::vector<uint8_t> aligned(image);  // keep 4-byte alignment for the structs
  const ImageFooter* footer = reinterpret_cast<const ImageFooter*>(
      &aligned[aligned.size() - sizeof(ImageFooter)]);
  bool image_ok = VerifyImage(&aligned[0], footer);
  Config config;
  memcpy(&config, &aligned[kConfigOffset], sizeof(config));
  bool config_ok = ConfigIsValid(config);
  printf("image %s, config %s (v%d, defaults_id %u, engines %d%d%d%d, modes %d%d%d%d, noon %d, ppqn %d, out %d)\n",
         image_ok ? "OK" : "BAD", config_ok ? "OK" : "BAD", config.version,
         config.defaults_id, config.slot_engine[0], config.slot_engine[1],
         config.slot_engine[2], config.slot_engine[3], config.slot_drone[0],
         config.slot_drone[1], config.slot_drone[2], config.slot_drone[3],
         config.root_at_noon, config.clock_ppqn, config.output_level);
  return image_ok && config_ok ? 0 : 1;
}
