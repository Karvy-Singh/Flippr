#include "trial.h"
#include "img/formats.h"
#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <iomanip>
#include <random>
#include <sstream>
#include <vector>

namespace {
namespace fs = std::filesystem;

// Disappears with everything in it.
struct TempFolder {
  fs::path path;

  TempFolder() {
    std::ostringstream name;
    name << "flippr-trial-" << std::hex << std::random_device{}();
    path = fs::temp_directory_path() / name.str();
    fs::create_directories(path);
  }
  ~TempFolder() {
    std::error_code error;
    fs::remove_all(path, error);
  }
};

using Pixels = std::vector<std::uint8_t>; // 8-bit RGBA

bool read_pixels(const Image &image, HdrOptions hdr, const fs::path &folder,
                 Pixels &pixels) {
  if (image.isHdr()) {
    const auto preview = (folder / "preview.png").string();
    Image mapped;
    return image.convert(preview, 90, hdr) && mapped.load(preview) &&
           read_pixels(mapped, hdr, folder, pixels);
  }
  const int channels = image.channels();
  const auto *source = image.pixels().data();
  pixels.clear();
  for (std::size_t i = 0; i < image.pixels().size(); i += channels) {
    for (int color = 0; color < 3; ++color)
      pixels.push_back(source[i + (channels < 3 ? 0 : color)]);
    pixels.push_back(channels % 2 ? 255 : source[i + channels - 1]);
  }
  return true;
}

struct Error {
  double sum = 0;
  std::size_t count = 0;
  int largest = 0;

  void add(int error) {
    sum += error;
    ++count;
    largest = std::max(largest, error);
  }
};

struct Errors {
  Error all, edges, gradients;
};

// Compares 8x8 blocks, because that's how JPEG and WebP artifacts spread.
Errors compare(const Pixels &original, const Pixels &copy, int width, int height) {
  constexpr int sharp = 48; // brightness step to the next pixel
  constexpr int smooth = 6;
  auto brightness = [&](int x, int y) {
    const auto *p = &original[4 * (static_cast<std::size_t>(y) * width + x)];
    return (2 * p[0] + 5 * p[1] + p[2]) * p[3] / (8 * 255);
  };
  Errors errors;
  for (int top = 0; top < height; top += 8) {
    for (int left = 0; left < width; left += 8) {
      const int bottom = std::min(top + 8, height);
      const int right = std::min(left + 8, width);
      int step = 0;
      Error block;
      for (int y = top; y < bottom; ++y) {
        for (int x = left; x < right; ++x) {
          if (x + 1 < right)
            step = std::max(step, std::abs(brightness(x, y) - brightness(x + 1, y)));
          if (y + 1 < bottom)
            step = std::max(step, std::abs(brightness(x, y) - brightness(x, y + 1)));
          const auto i = 4 * (static_cast<std::size_t>(y) * width + x);
          for (int color = 0; color < 3; ++color) // as visible as the pixel
            block.add(std::abs(original[i + color] - copy[i + color]) *
                      original[i + 3] / 255);
        }
      }
      auto merge = [&block](Error &error) {
        error.sum += block.sum;
        error.count += block.count;
        error.largest = std::max(error.largest, block.largest);
      };
      merge(errors.all);
      if (step >= sharp)
        merge(errors.edges);
      else if (step > 0 && step <= smooth)
        merge(errors.gradients);
    }
  }
  return errors;
}

struct Attempt {
  std::string format;
  int quality;
};

// The requested output, other qualities of it, and the usual alternatives.
std::vector<Attempt> attempts(const Image &image, const std::string &format,
                              int quality) {
  std::vector<Attempt> result = {{format, quality}};
  if (image.isHdr() && format == "hdr")
    return result; // nothing else keeps the range
  if (lossy(format))
    for (const int other : {95, 75, 50})
      if (other != quality)
        result.push_back({format, other});
  auto loses_alpha = [&image](const std::string &name) {
    return image.isTransparent() && !keeps_alpha(name, image.channels());
  };
  for (const std::string name : {"webp", "jpg", "png"}) {
    const bool same = name == format || (name == "jpg" && format == "jpeg");
    if (!same && image.outputProblem(name).empty() &&
        (!loses_alpha(name) || loses_alpha(format)))
      result.push_back({name, quality});
  }
  return result;
}

void print(std::ostream &out, const char *area, const Error &error) {
  if (error.count)
    out << ", " << area << ' ' << std::fixed << std::setprecision(1)
        << error.sum / error.count << " / " << error.largest;
}
}

void trial(std::ostream &out, const Image &image, const std::string &input,
           const std::string &format, int quality, HdrOptions hdr) {
  const TempFolder folder;
  Pixels original, copy;
  if (!read_pixels(image, hdr, folder.path, original))
    return;
  out << "Trial encodes (average / largest error, of 255):\n"
      << "  input: " << fs::file_size(input) << " bytes\n";
  for (const auto &attempt : attempts(image, format, quality)) {
    const auto file = (folder.path / ("trial." + attempt.format)).string();
    Image result;
    out << "  ." << attempt.format;
    if (lossy(attempt.format))
      out << ", quality " << attempt.quality;
    if (!image.convert(file, attempt.quality, hdr) || !result.load(file) ||
        !read_pixels(result, hdr, folder.path, copy) ||
        copy.size() != original.size()) {
      out << ": failed\n";
      continue;
    }
    const auto errors = compare(original, copy, image.width(), image.height());
    out << ": " << fs::file_size(file) << " bytes";
    if (errors.all.largest == 0) {
      out << ", exact";
    } else {
      print(out, "all pixels", errors.all);
      print(out, "text and edges", errors.edges);
      print(out, "gradients", errors.gradients);
    }
    out << '\n';
  }
}
