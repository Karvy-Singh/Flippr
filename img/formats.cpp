#include "formats.h"
#include <algorithm>
#include <cctype>
#include <filesystem>
#include <webp/encode.h>

namespace {
constexpr int no_limit = 1 << 24; // stb_image doesn't read larger images

const Format *find(const std::string &name) {
  for (const auto &format : formats())
    if (format.name == name)
      return &format;
  return nullptr;
}
}

const std::vector<Format> &formats() {
  // JPEG and TGA have 16-bit size fields. The encoder would cut larger numbers.
  static const std::vector<Format> all = {
      {"bmp", true, true, false, no_limit},
      {"dib", true, false, false, no_limit},
      {"gif", true, false, false, no_limit},
      {"hdr", true, true, false, no_limit},
      {"jpeg", true, true, true, 65535},
      {"jpg", true, true, true, 65535},
      {"jpe", true, false, true, 65535},
      {"pgm", true, false, false, no_limit},
      {"pic", true, false, false, no_limit},
      {"png", true, true, false, no_limit},
      {"ppm", true, false, false, no_limit},
      {"psd", true, false, false, no_limit},
      {"tga", true, true, false, 65535},
      {"webp", true, true, true, WEBP_MAX_DIMENSION},
#ifdef FLIPPR_HAS_TIFF
      {"tif", true, true, false, no_limit},
      {"tiff", true, true, false, no_limit},
#endif
  };
  return all;
}

bool supports(const std::string &name, bool output) {
  const auto *format = find(name);
  return format && (output ? format->output : format->input);
}

bool lossy(const std::string &name) {
  const auto *format = find(name);
  return format && format->lossy;
}

int max_side(const std::string &name) {
  const auto *format = find(name);
  return format ? format->max_side : no_limit;
}

// BMP and TIFF only keep the alpha channel of color images.
bool keeps_alpha(const std::string &name, int channels) {
  if (name == "bmp" || name == "tif" || name == "tiff")
    return channels == 4;
  return name == "png" || name == "tga" || name == "webp";
}

std::string extension(const std::string &path) {
  std::string result = std::filesystem::path(path).extension().string();
  if (!result.empty())
    result.erase(result.begin());
  std::transform(result.begin(), result.end(), result.begin(),
                 [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return result;
}
