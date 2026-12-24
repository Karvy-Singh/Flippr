#ifndef FLIPPR_TIFF_IO_H
#define FLIPPR_TIFF_IO_H

#include <cstdint>
#include <string>
#include <vector>

namespace Tiff {
struct Pixels {
  std::vector<std::uint8_t> data;
  int width = 0;
  int height = 0;
  int channels = 0;
};

bool detect(const std::string &path);
// Returns why the file could not be read, or an empty string.
std::string read(const std::string &path, Pixels &pixels);
bool write(const std::string &path, Pixels pixels);
}

#endif
