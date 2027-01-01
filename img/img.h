#ifndef IMAGE_H
#define IMAGE_H

#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

enum class ToneMap { Clamp, Reinhard };

enum class ResizeFilter { Nearest, Bilinear };

struct HdrOptions {
  double exposure = 0;
  ToneMap tone_map = ToneMap::Clamp;
};

struct Size {
  int width;
  int height;
};

// The size to resize to. A side that is 0 follows the proportions of from.
Size scale(Size from, int width, int height);

class Image {
public:
  Image();
  ~Image();

  bool load(const std::string &path);
  using OutputCheck = std::function<bool(const std::filesystem::path &)>;
  bool convert(const std::string &output, int quality = 90,
               HdrOptions hdr = {}, const OutputCheck &check = {}) const;
  bool resize(int width, int height,
              ResizeFilter filter = ResizeFilter::Nearest);
  bool canResize(int width, int height) const;

  int width() const { return width_; }
  int height() const { return height_; }
  int channels() const { return channels_; }
  bool isHdr() const { return hdr_; }
  bool isTransparent() const; // false if the alpha channel is fully opaque
  const std::vector<std::uint8_t> &pixels() const { return ldr_; } // not HDR

  // Why the image can't be saved in this format, or empty if it can.
  std::string outputProblem(const std::string &format) const;
  // How many HDR pixels are brighter than 8-bit white at this exposure.
  std::size_t clippedPixels(double exposure) const;
  // Whether .hdr output has to round the values.
  bool roundsAsHdr() const;

  Image(const Image &) = delete;
  Image &operator=(const Image &) = delete;

  Image(Image &&other) noexcept;
  Image &operator=(Image &&other) noexcept;

private:
  bool write(const std::filesystem::path &path, const std::string &ext,
             int quality, HdrOptions hdr) const;

  std::vector<std::uint8_t> ldr_;
  std::vector<float> hdr_data_;
  int width_;
  int height_;
  int channels_;
  bool hdr_;
};

#endif
