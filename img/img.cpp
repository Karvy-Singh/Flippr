#include "img.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <iostream>
#include <string>
#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"
#ifdef FLIPPR_HAS_TIFF
#include "tiff_io.h"
#endif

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
}

Image::Image() : width_(0), height_(0), channels_(0), hdr_(false) {}

Image::~Image() = default;

bool Image::load(const std::string &input) {
  ldr_.clear();
  hdr_data_.clear();
  width_ = height_ = channels_ = 0;
  hdr_ = stbi_is_hdr(input.c_str()) != 0;

#ifdef FLIPPR_HAS_TIFF
  if (Tiff::detect(input)) {
    Tiff::Pixels pixels;
    const std::string error = Tiff::read(input, pixels);
    if (!error.empty()) {
      std::cerr << "Failed to load image: " << input << " (" << error << ")\n";
      return false;
    }
    ldr_ = std::move(pixels.data);
    width_ = pixels.width;
    height_ = pixels.height;
    channels_ = pixels.channels;
    return true;
  }
#endif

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

  std::vector<std::uint8_t> data;
  if (hdr_) {
    const double scale = std::exp2(hdr.exposure);
    data.resize(hdr_data_.size());
    auto to_byte = [scale, hdr](float value) {
      double x = std::max(0.0, value * scale);
      if (hdr.tone_map == ToneMap::Reinhard && std::isfinite(x))
        x /= 1.0 + x;
      return static_cast<std::uint8_t>(std::min(x, 1.0) * 255 + 0.5);
    };
    std::transform(hdr_data_.begin(), hdr_data_.end(), data.begin(), to_byte);
  } else {
    data = ldr_;
  }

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
#ifdef FLIPPR_HAS_TIFF
  if (ext == "tif" || ext == "tiff")
    return Tiff::write(output, {std::move(data), width_, height_, channels_});
#endif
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
