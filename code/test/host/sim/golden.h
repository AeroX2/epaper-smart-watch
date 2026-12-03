#pragma once
// Golden-image checks of what the firmware drew on the (fake) panel.
//
// Goldens are binary PBM files (P4, 240 x 240, 1 = black; any image viewer
// opens them) in test/host/sim/golden/. To regenerate them after a change
// to the drawing code that is meant:
//
//     SIM_UPDATE_GOLDEN=1 sh test/host/sim/run.sh
//
// and look at the changed files before committing them. On a mismatch the
// check writes <name>.mismatch.pbm (expected | actual | differing pixels,
// side by side) and <name>.actual.pbm to test/host/sim/out/.

#include <Arduino.h>

#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace golden {

constexpr int SIZE = 240;
constexpr size_t STRIDE = sim::PANEL_STRIDE;
constexpr size_t BYTES = STRIDE * SIZE;

inline std::string directory(const char* variable, const char* fallback) {
  const char* value = std::getenv(variable);
  return value != nullptr && value[0] != '\0' ? value : fallback;
}

inline bool writePbm(const std::string& path, const uint8_t* pixels,
                     int width_bytes) {
  std::FILE* file = std::fopen(path.c_str(), "wb");
  if (file == nullptr) return false;
  std::fprintf(file, "P4\n%d %d\n", width_bytes * 8, SIZE);
  const size_t size = static_cast<size_t>(width_bytes) * SIZE;
  const bool ok = std::fwrite(pixels, 1, size, file) == size;
  return std::fclose(file) == 0 && ok;
}

inline bool readPbm(const std::string& path, std::vector<uint8_t>& pixels) {
  std::FILE* file = std::fopen(path.c_str(), "rb");
  if (file == nullptr) return false;
  int width = 0;
  int height = 0;
  char newline = 0;
  bool ok = std::fscanf(file, "P4 %d %d%c", &width, &height, &newline) == 3 &&
            width == SIZE && height == SIZE;
  pixels.assign(BYTES, 0);
  ok = ok && std::fread(pixels.data(), 1, BYTES, file) == BYTES;
  std::fclose(file);
  return ok;
}

// True if the panel shows exactly the golden image of this name. Says why
// not on stderr.
inline bool matches(const std::string& name) {
  const std::string path =
      directory("SIM_GOLDEN_DIR", "test/host/sim/golden") + "/" + name +
      ".pbm";
  const char* update = std::getenv("SIM_UPDATE_GOLDEN");
  if (update != nullptr && update[0] == '1') {
    if (!writePbm(path, sim::panel, static_cast<int>(STRIDE))) {
      std::fprintf(stderr, "    golden: cannot write %s\n", path.c_str());
      return false;
    }
    std::printf("       (golden written: %s)\n", path.c_str());
    return true;
  }
  std::vector<uint8_t> expected;
  if (!readPbm(path, expected)) {
    std::fprintf(stderr,
                 "    golden: %s is missing or not a 240x240 PBM; create it "
                 "with SIM_UPDATE_GOLDEN=1 sh test/host/sim/run.sh\n",
                 path.c_str());
    return false;
  }
  int differing = 0;
  int left = SIZE, top = SIZE, right = -1, bottom = -1;
  // expected | actual | difference
  std::vector<uint8_t> side(3 * BYTES, 0);
  for (int y = 0; y < SIZE; ++y) {
    for (int x = 0; x < SIZE; ++x) {
      const size_t at = static_cast<size_t>(y) * STRIDE + x / 8;
      const uint8_t mask = static_cast<uint8_t>(0x80U >> (x & 7));
      const bool want = (expected[at] & mask) != 0;
      const bool have = (sim::panel[at] & mask) != 0;
      uint8_t* row = side.data() + static_cast<size_t>(y) * 3 * STRIDE;
      if (want) row[x / 8] |= mask;
      if (have) row[STRIDE + x / 8] |= mask;
      if (want != have) {
        row[2 * STRIDE + x / 8] |= mask;
        ++differing;
        left = x < left ? x : left;
        right = x > right ? x : right;
        top = y < top ? y : top;
        bottom = y > bottom ? y : bottom;
      }
    }
  }
  if (differing == 0) {
    return true;
  }
  const std::string out = directory("SIM_OUT_DIR", "test/host/sim/out");
  const std::string mismatch = out + "/" + name + ".mismatch.pbm";
  const std::string actual = out + "/" + name + ".actual.pbm";
  const bool written =
      writePbm(mismatch, side.data(), static_cast<int>(3 * STRIDE)) &&
      writePbm(actual, sim::panel, static_cast<int>(STRIDE));
  std::fprintf(stderr,
               "    golden: %s differs in %d pixels, x %d-%d, y %d-%d\n"
               "    golden: expected | actual | difference: %s%s\n"
               "    golden: if the change is meant: SIM_UPDATE_GOLDEN=1 sh "
               "test/host/sim/run.sh\n",
               path.c_str(), differing, left, right, top, bottom,
               mismatch.c_str(), written ? "" : " (could not be written)");
  return false;
}

}  // namespace golden
