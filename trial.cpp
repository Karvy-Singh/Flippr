#include "trial.h"
#include "img/formats.h"
#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <iomanip>
#include <random>
#include <sstream>
#include <stdexcept>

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

// The requested output, other qualities of it, and the usual alternatives.
std::vector<Trial> attempts(const Image &image, const std::string &format,
                            const PlanOptions &options) {
  std::vector<Trial> result = {{format, options.quality}};
  if (lossy(format))
    for (const int other : {95, 75, 50})
      if (other != options.quality)
        result.push_back({format, other});
  if (image.isHdr() && format == "hdr" && options.purpose != "web")
    return result; // nothing else keeps the range
  auto loses_alpha = [&image](const std::string &name) {
    return image.isTransparent() && !keeps_alpha(name, image.channels());
  };
  for (const std::string name : {"webp", "jpg", "png"}) {
    const bool same = name == format || (name == "jpg" && format == "jpeg");
    if (!same && image.outputProblem(name).empty() &&
        (!loses_alpha(name) || loses_alpha(format)))
      result.push_back({name, options.quality});
  }
  return result;
}

std::string text(const char *area, const Error &error) {
  std::ostringstream result;
  if (error.count)
    result << ", " << area << ' ' << std::fixed << std::setprecision(1)
           << error.sum / error.count << " / " << error.largest;
  return result.str();
}

// What the errors don't show, because they are about 8-bit colors.
std::string losses(const Image &image, const Pixels &original, const Image &result,
                   const Pixels &copy) {
  std::string text;
  for (std::size_t i = 3; i < original.size(); i += 4) {
    if (original[i] != copy[i]) {
      text += ", transparency lost";
      break;
    }
  }
  if (image.isHdr() && !result.isHdr())
    text += ", HDR range lost";
  if (result.isHdr() && image.roundsAsHdr())
    text += ", values rounded";
  return text;
}
}

std::vector<Trial> trial(const Image &image, const std::string &format,
                         const PlanOptions &options) {
  const TempFolder folder;
  Pixels original, copy;
  if (!read_pixels(image, options.hdr, folder.path, original))
    throw std::runtime_error("can't write to " + folder.path.string());
  auto trials = attempts(image, format, options);
  for (auto &one : trials) {
    const auto file = (folder.path / ("trial." + one.format)).string();
    Image result;
    if (!image.convert(file, one.quality, options.hdr) || !result.load(file) ||
        !read_pixels(result, options.hdr, folder.path, copy) ||
        copy.size() != original.size())
      continue;
    const auto errors = compare(original, copy, image.width(), image.height());
    one.bytes = fs::file_size(file);
    one.errors = text("all pixels", errors.all);
    if (errors.all.largest)
      one.errors += text("text and edges", errors.edges) +
                    text("gradients", errors.gradients);
    one.losses = losses(image, original, result, copy);
    one.exact = original == copy && one.losses.empty();
  }
  return trials;
}
