#include "img.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iostream>
#include <memory>
#include <string>
#include <webp/decode.h>
#include <webp/encode.h>
#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"

namespace {
std::string extension(const std::string &path) {
  const auto dot = path.find_last_of('.');
  if (dot == std::string::npos)
    return {};
  std::string result = path.substr(dot + 1);
  std::transform(result.begin(), result.end(), result.begin(),
                 [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return result;
}

using WebPBuffer = std::unique_ptr<std::uint8_t, decltype(&WebPFree)>;

std::vector<std::uint8_t> readWebP(std::ifstream &file,
                                  const std::uint8_t *header) {
  // the little-endian RIFF length excludes the first eight bytes
  std::streamoff size = 0;
  for (int i = 7; i >= 4; --i)
    size = size * 256 + header[i];
  size += 8;
  file.seekg(0, std::ios::end);
  std::vector<std::uint8_t> bytes;
  if (size < 12 || size > file.tellg() ||
      static_cast<std::uint64_t>(size) > bytes.max_size())
    return {};
  bytes.resize(static_cast<size_t>(size));
  file.seekg(0);
  if (!file.read(reinterpret_cast<char *>(bytes.data()), size))
    return {};
  return bytes;
}

bool hasTransparency(const std::uint8_t *rgba, size_t count) {
  for (size_t i = 0; i < count; ++i)
    if (rgba[4 * i + 3] != 255)
      return true;
  return false;
}

bool decodeWebP(const std::vector<std::uint8_t> &bytes,
                std::vector<std::uint8_t> &pixels, int &width, int &height,
                int &channels) {
  WebPBitstreamFeatures features;
  if (bytes.empty() ||
      WebPGetFeatures(bytes.data(), bytes.size(), &features) != VP8_STATUS_OK)
    return false;
  if (features.has_animation) {
    std::cerr << "Animated WebP is not supported\n";
    return false;
  }

  // VP8L's alpha flag is only a hint, so check the decoded pixels too.
  const bool rgba = features.has_alpha || features.format == 2;
  const auto decode = rgba ? WebPDecodeRGBA : WebPDecodeRGB;
  WebPBuffer data(decode(bytes.data(), bytes.size(), nullptr, nullptr), WebPFree);
  if (!data)
    return false;
  width = features.width;
  height = features.height;
  const size_t count = static_cast<size_t>(width) * height;
  if (rgba && !features.has_alpha && !hasTransparency(data.get(), count)) {
    channels = 3;
    pixels.resize(count * 3);
    for (size_t i = 0; i < count; ++i)
      std::copy_n(data.get() + 4 * i, 3, pixels.data() + 3 * i);
  } else {
    channels = rgba ? 4 : 3;
    pixels.assign(data.get(), data.get() + count * channels);
  }
  return true;
}

bool writeWebP(const std::string &output, const std::uint8_t *pixels,
               int width, int height, int channels, int quality) {
  if (quality < 1 || quality > 100 || width > WEBP_MAX_DIMENSION ||
      height > WEBP_MAX_DIMENSION)
    return false;

  std::vector<std::uint8_t> rgb;
  if (channels == 1 || channels == 2) {
    rgb.reserve(width * height * (channels + 2));
    for (int i = 0; i < width * height * channels; i += channels) {
      rgb.insert(rgb.end(), 3, pixels[i]);
      if (channels == 2)
        rgb.push_back(pixels[i + 1]);
    }
    pixels = rgb.data();
    channels += 2;
  }

  std::uint8_t *encoded = nullptr;
  const auto encode = channels == 4 ? WebPEncodeRGBA : WebPEncodeRGB;
  const size_t size = encode(pixels, width, height, width * channels,
                             static_cast<float>(quality), &encoded);
  WebPBuffer buffer(encoded, WebPFree);
  if (!size)
    return false;
  std::ofstream file(output, std::ios::binary);
  file.write(reinterpret_cast<const char *>(buffer.get()), size);
  file.close();
  return file.good();
}
}

Image::Image() : width_(0), height_(0), channels_(0), hdr_(false) {}

Image::~Image() = default;

bool Image::load(const std::string &input) {
  ldr_.clear();
  hdr_data_.clear();
  width_ = height_ = channels_ = 0;
  hdr_ = false;
  std::ifstream file(input, std::ios::binary);
  std::uint8_t header[12];
  const bool webp =
      file.read(reinterpret_cast<char *>(header), sizeof(header)) &&
      std::memcmp(header, "RIFF", 4) == 0 &&
      std::memcmp(header + 8, "WEBP", 4) == 0;
  if (webp || extension(input) == "webp") {
    if (webp && decodeWebP(readWebP(file, header), ldr_, width_, height_, channels_))
      return true;
    std::cerr << "Failed to load WebP image: " << input << '\n';
    return false;
  }

  hdr_ = stbi_is_hdr(input.c_str()) != 0;
  if (hdr_) {
    float *data = stbi_loadf(input.c_str(), &width_, &height_, &channels_, 0);
    if (data) {
      hdr_data_.assign(data, data + width_ * height_ * channels_);
      stbi_image_free(data);
    }
  } else {
    unsigned char *data =
        stbi_load(input.c_str(), &width_, &height_, &channels_, 0);
    if (data) {
      ldr_.assign(data, data + width_ * height_ * channels_);
      stbi_image_free(data);
    }
  }

  if (ldr_.empty() && hdr_data_.empty()) {
    std::cerr << "Failed to load image: " << input;
    if (const char *reason = stbi_failure_reason())
      std::cerr << " (" << reason << ")";
    std::cerr << '\n';
    return false;
  }
  return true;
}

bool Image::convert(const std::string &output, int quality,
                    HdrOptions hdr) const {
  const std::string ext = extension(output);
  if (ext == "hdr") {
    std::vector<float> data;
    if (hdr_) {
      data = hdr_data_;
    } else {
      data.resize(ldr_.size());
      std::transform(ldr_.begin(), ldr_.end(), data.begin(),
                     [](std::uint8_t value) { return value / 255.0f; });
    }
    return stbi_write_hdr(output.c_str(), width_, height_, channels_,
                          data.data()) != 0;
  }

  std::vector<std::uint8_t> mapped;
  if (hdr_) {
    const double scale = std::exp2(hdr.exposure);
    mapped.resize(hdr_data_.size());
    auto to_byte = [scale, hdr](float value) {
      double x = std::max(0.0, value * scale);
      if (hdr.tone_map == ToneMap::Reinhard && std::isfinite(x))
        x /= 1.0 + x;
      return static_cast<std::uint8_t>(std::min(x, 1.0) * 255 + 0.5);
    };
    std::transform(hdr_data_.begin(), hdr_data_.end(), mapped.begin(), to_byte);
  }
  const auto &data = hdr_ ? mapped : ldr_;

  if (ext == "webp")
    return writeWebP(output, data.data(), width_, height_, channels_, quality);
  if (ext == "png")
    return stbi_write_png(output.c_str(), width_, height_, channels_, data.data(),
                          width_ * channels_) != 0;
  if (ext == "jpg" || ext == "jpeg")
    return stbi_write_jpg(output.c_str(), width_, height_, channels_, data.data(),
                          quality) != 0;
  if (ext == "bmp")
    return stbi_write_bmp(output.c_str(), width_, height_, channels_,
                          data.data()) != 0;
  if (ext == "tga")
    return stbi_write_tga(output.c_str(), width_, height_, channels_,
                          data.data()) != 0;
  return false;
}

bool Image::resize(int width, int height) {
  if (width <= 0 || height <= 0 || width_ <= 0 || height_ <= 0)
    return false;
  const int channels = channels_;
  if (hdr_) {
    std::vector<float> result(width * height * channels);
    for (int y = 0; y < height; ++y) {
      const int source_y = y * height_ / height;
      for (int x = 0; x < width; ++x) {
        const int source_x = x * width_ / width;
        for (int c = 0; c < channels; ++c)
          result[(y * width + x) * channels + c] =
              hdr_data_[(source_y * width_ + source_x) * channels + c];
      }
    }
    hdr_data_ = std::move(result);
  } else {
    std::vector<std::uint8_t> result(width * height * channels);
    for (int y = 0; y < height; ++y) {
      const int source_y = y * height_ / height;
      for (int x = 0; x < width; ++x) {
        const int source_x = x * width_ / width;
        for (int c = 0; c < channels; ++c)
          result[(y * width + x) * channels + c] =
              ldr_[(source_y * width_ + source_x) * channels + c];
      }
    }
    ldr_ = std::move(result);
  }
  width_ = width;
  height_ = height;
  return true;
}

Image::Image(Image &&other) noexcept
    : ldr_(std::move(other.ldr_)), hdr_data_(std::move(other.hdr_data_)),
      width_(other.width_), height_(other.height_), channels_(other.channels_),
      hdr_(other.hdr_) {
  other.width_ = other.height_ = other.channels_ = 0;
  other.hdr_ = false;
}

Image &Image::operator=(Image &&other) noexcept {
  if (this != &other) {
    ldr_ = std::move(other.ldr_);
    hdr_data_ = std::move(other.hdr_data_);
    width_ = other.width_;
    height_ = other.height_;
    channels_ = other.channels_;
    hdr_ = other.hdr_;
    other.width_ = other.height_ = other.channels_ = 0;
    other.hdr_ = false;
  }
  return *this;
}
