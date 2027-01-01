#include "img.h"
#include "atomic_write.h"
#include "formats.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <memory>
#include <string>
#include <type_traits>
#include <webp/decode.h>
#include <webp/encode.h>
#ifdef FLIPPR_HAS_TIFF
#include <tiffio.h>
#endif
#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"

namespace {
// stb's file functions ignore write errors, but a stream remembers them.
void writeBytes(void *stream, void *data, int size) {
  static_cast<std::ofstream *>(stream)->write(static_cast<const char *>(data),
                                              size);
}

bool finish(std::ofstream &file) {
  file.close();
  return file.good();
}

// The two source pixels an output pixel falls between, along one axis.
struct Neighbours {
  int first;
  int second;
  double weight; // of the second pixel
};

std::vector<Neighbours> neighbours(int source, int target) {
  std::vector<Neighbours> result(target);
  for (int i = 0; i < target; ++i) {
    // Pixel centres are aligned, and positions past the edge use the edge.
    const double position =
        std::clamp((i + 0.5) * source / target - 0.5, 0.0, source - 1.0);
    const int first = static_cast<int>(position);
    result[i] = {first, std::min(first + 1, source - 1), position - first};
  }
  return result;
}

template <typename T>
std::vector<T> bilinear(const std::vector<T> &source, int source_width,
                        int source_height, int width, int height,
                        int channels) {
  const auto columns = neighbours(source_width, width);
  const auto rows = neighbours(source_height, height);
  const bool has_alpha = channels == 2 || channels == 4;
  const int colours = has_alpha ? channels - 1 : channels;
  std::vector<T> result(static_cast<std::size_t>(width) * height * channels);
  T *out = result.data();
  for (const auto &row : rows) {
    for (const auto &column : columns) {
      auto pixel = [&](int x, int y) {
        return &source[(static_cast<std::size_t>(y) * source_width + x) *
                       channels];
      };
      const T *pixels[] = {
          pixel(column.first, row.first), pixel(column.second, row.first),
          pixel(column.first, row.second), pixel(column.second, row.second)};
      double weights[] = {(1 - column.weight) * (1 - row.weight),
                          column.weight * (1 - row.weight),
                          (1 - column.weight) * row.weight,
                          column.weight * row.weight};
      auto blend = [&](int channel) {
        double value = 0;
        for (int i = 0; i < 4; ++i)
          value += weights[i] * pixels[i][channel];
        return value;
      };
      auto store = [&](int channel, double value) {
        out[channel] =
            static_cast<T>(std::is_integral<T>::value ? value + 0.5 : value);
      };
      if (has_alpha) {
        const double alpha = blend(colours);
        store(colours, alpha);
        // Transparent pixels must not tint the visible ones next to them.
        if (alpha > 0)
          for (int i = 0; i < 4; ++i)
            weights[i] *= pixels[i][colours] / alpha;
      }
      for (int channel = 0; channel < colours; ++channel)
        store(channel, blend(channel));
      out += channels;
    }
  }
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

// Expects pixels whose last channel is alpha.
bool hasTransparency(const std::uint8_t *pixels, size_t count, int channels) {
  for (size_t i = 1; i <= count; ++i)
    if (pixels[channels * i - 1] != 255)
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
  if (rgba && !features.has_alpha && !hasTransparency(data.get(), count, 4)) {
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

bool writeWebP(const std::filesystem::path &path, const std::uint8_t *pixels,
               int width, int height, int channels, int quality) {
  if (quality < 1 || quality > 100)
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
  std::ofstream file(path, std::ios::binary);
  file.write(reinterpret_cast<const char *>(buffer.get()), size);
  return finish(file);
}

#ifdef FLIPPR_HAS_TIFF
using TiffFile = std::unique_ptr<TIFF, decltype(&TIFFClose)>;

bool readTiff(const std::string &path, std::vector<std::uint8_t> &pixels,
              int &width, int &height, int &channels) {
  TiffFile file(TIFFOpen(path.c_str(), "r"), TIFFClose);
  TIFF *tif = file.get();
  if (!tif)
    return false;
  if (!TIFFLastDirectory(tif)) {
    std::cerr << "Multi-page TIFF is not supported\n";
    return false;
  }

  std::uint16_t bits, format, samples, photo, layout, orientation, extras;
  const std::uint16_t *types = nullptr;
  std::uint32_t w, h;
  TIFFGetFieldDefaulted(tif, TIFFTAG_BITSPERSAMPLE, &bits);
  TIFFGetFieldDefaulted(tif, TIFFTAG_SAMPLEFORMAT, &format);
  if (bits != 8 || format != SAMPLEFORMAT_UINT) {
    std::cerr << "TIFF requires unsigned 8-bit samples\n";
    return false;
  }
  TIFFGetFieldDefaulted(tif, TIFFTAG_SAMPLESPERPIXEL, &samples);
  TIFFGetFieldDefaulted(tif, TIFFTAG_EXTRASAMPLES, &extras, &types);
  const bool rgb = samples == 3 && extras == 0;
  const bool rgba = samples == 4 && extras == 1 && types &&
                    types[0] == EXTRASAMPLE_UNASSALPHA;
  if (!TIFFGetField(tif, TIFFTAG_PHOTOMETRIC, &photo) ||
      photo != PHOTOMETRIC_RGB || (!rgb && !rgba)) {
    std::cerr << "TIFF requires RGB or RGBA with unassociated alpha\n";
    return false;
  }
  TIFFGetFieldDefaulted(tif, TIFFTAG_PLANARCONFIG, &layout);
  TIFFGetFieldDefaulted(tif, TIFFTAG_ORIENTATION, &orientation);
  if (TIFFIsTiled(tif) || layout != PLANARCONFIG_CONTIG ||
      orientation != ORIENTATION_TOPLEFT) {
    std::cerr << "TIFF requires top-left, interleaved strips\n";
    return false;
  }
  if (!TIFFGetField(tif, TIFFTAG_IMAGEWIDTH, &w) ||
      !TIFFGetField(tif, TIFFTAG_IMAGELENGTH, &h) || !w || !h ||
      w > (std::numeric_limits<int>::max)() / samples / h ||
      TIFFScanlineSize64(tif) != w * samples) {
    std::cerr << "Invalid or oversized TIFF dimensions\n";
    return false;
  }

  const size_t stride = w * samples;
  // Grow as rows decode so a truncated file can't reserve the entire image.
  for (std::uint32_t y = 0; y < h; ++y) {
    pixels.resize((y + 1) * stride);
    if (TIFFReadScanline(tif, pixels.data() + y * stride, y) != 1) {
      pixels.clear();
      return false;
    }
  }
  width = static_cast<int>(w);
  height = static_cast<int>(h);
  channels = samples;
  return true;
}

bool writeTiff(const std::string &path, const std::uint8_t *pixels,
               int width, int height, int channels) {
  TiffFile file(TIFFOpen(path.c_str(), "w"), TIFFClose);
  TIFF *tif = file.get();
  std::uint16_t alpha = EXTRASAMPLE_UNASSALPHA;
  if (!tif || !TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, width) ||
      !TIFFSetField(tif, TIFFTAG_IMAGELENGTH, height) ||
      !TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, 8) ||
      !TIFFSetField(tif, TIFFTAG_COMPRESSION, COMPRESSION_NONE) ||
      !TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, channels) ||
      !TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_RGB) ||
      !TIFFSetField(tif, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG) ||
      !TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, TIFFDefaultStripSize(tif, 0)) ||
      (channels == 4 && !TIFFSetField(tif, TIFFTAG_EXTRASAMPLES, 1, &alpha)))
    return false;

  // libtiff may modify the scanline passed to the writer.
  std::vector<std::uint8_t> row(static_cast<size_t>(width) * channels);
  for (int y = 0; y < height; ++y) {
    std::copy_n(pixels + y * row.size(), row.size(), row.data());
    if (TIFFWriteScanline(tif, row.data(), y) != 1)
      return false;
  }
  return TIFFWriteDirectory(tif) != 0;
}
#endif
}

Size scale(Size from, int width, int height) {
  auto side = [](std::int64_t given, int wanted, int own) {
    return static_cast<int>(std::min<std::int64_t>(
        given * wanted / own, (std::numeric_limits<int>::max)()));
  };
  if (width <= 0)
    width = side(height, from.width, from.height);
  if (height <= 0)
    height = side(width, from.height, from.width);
  return {width, height};
}

Image::Image() : width_(0), height_(0), channels_(0), hdr_(false) {}

Image::~Image() = default;

bool Image::load(const std::string &input) {
  ldr_.clear();
  hdr_data_.clear();
  width_ = height_ = channels_ = 0;
  hdr_ = false;
#ifdef FLIPPR_HAS_TIFF
  const auto ext = extension(input);
  if (ext == "tif" || ext == "tiff")
    return readTiff(input, ldr_, width_, height_, channels_);
#endif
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

bool Image::isTransparent() const {
  return (channels_ == 2 || channels_ == 4) &&
         hasTransparency(ldr_.data(), ldr_.size() / channels_, channels_);
}

std::string Image::outputProblem(const std::string &format) const {
  if (std::max(width_, height_) > max_side(format))
    return '.' + format + " output is limited to " +
           std::to_string(max_side(format)) + " pixels per side, and this image has " +
           std::to_string(width_) + 'x' + std::to_string(height_);
  if ((format == "tif" || format == "tiff") && (channels_ == 1 || channels_ == 2))
    return "TIFF output requires RGB or RGBA pixels";
  return {};
}

std::size_t Image::clippedPixels(double exposure) const {
  const double scale = std::exp2(exposure);
  std::size_t count = 0;
  for (std::size_t i = 0; i < hdr_data_.size(); i += channels_)
    count += std::any_of(hdr_data_.data() + i, hdr_data_.data() + i + channels_,
                         [scale](float value) { return value * scale > 1; });
  return count;
}

bool Image::roundsAsHdr() const {
  const std::size_t size = hdr_ ? hdr_data_.size() : ldr_.size();
  for (std::size_t i = 0; i < size; i += channels_) {
    float color[3], stored[3];
    for (int channel = 0; channel < 3; ++channel) {
      const std::size_t index = i + (channels_ < 3 ? 0 : channel);
      color[channel] = hdr_ ? hdr_data_[index] : ldr_[index] / 255.0f;
    }
    // A pixel becomes three 8-bit numbers and an exponent. This is what stb
    // does when it writes them and reads them again.
    unsigned char bytes[4];
    stbiw__linear_to_rgbe(bytes, color);
    stbi__hdr_convert(stored, bytes, 3);
    if (!std::equal(color, color + 3, stored))
      return true;
  }
  return false;
}

bool Image::convert(const std::string &output, int quality,
                    HdrOptions hdr, const OutputCheck &check) const {
  const auto format = extension(output);
  const auto problem = outputProblem(format);
  if (!problem.empty()) {
    std::cerr << problem << '\n';
    return false;
  }
  return write_atomically(output, [&](const std::filesystem::path &path) {
    return write(path, format, quality, hdr) && (!check || check(path));
  });
}

bool Image::write(const std::filesystem::path &path, const std::string &ext,
                  int quality, HdrOptions hdr) const {
  if (ext == "hdr") {
    std::vector<float> data;
    if (hdr_) {
      data = hdr_data_;
    } else {
      data.resize(ldr_.size());
      std::transform(ldr_.begin(), ldr_.end(), data.begin(),
                     [](std::uint8_t value) { return value / 255.0f; });
    }
    std::ofstream file(path, std::ios::binary);
    return stbi_write_hdr_to_func(writeBytes, &file, width_, height_, channels_,
                                  data.data()) &&
           finish(file);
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

#ifdef FLIPPR_HAS_TIFF
  if (ext == "tif" || ext == "tiff")
    return writeTiff(path.string(), data.data(), width_, height_, channels_);
#endif
  if (ext == "webp")
    return writeWebP(path, data.data(), width_, height_, channels_, quality);

  std::ofstream file(path, std::ios::binary);
  int encoded = 0;
  if (ext == "png")
    encoded = stbi_write_png_to_func(writeBytes, &file, width_, height_,
                                     channels_, data.data(), width_ * channels_);
  else if (ext == "jpg" || ext == "jpeg")
    encoded = stbi_write_jpg_to_func(writeBytes, &file, width_, height_,
                                     channels_, data.data(), quality);
  else if (ext == "bmp")
    encoded = stbi_write_bmp_to_func(writeBytes, &file, width_, height_,
                                     channels_, data.data());
  else if (ext == "tga")
    encoded = stbi_write_tga_to_func(writeBytes, &file, width_, height_,
                                     channels_, data.data());
  return encoded && finish(file);
}

bool Image::canResize(int width, int height) const {
  return width > 0 && height > 0 && width_ > 0 && height_ > 0 &&
         width <= (std::numeric_limits<int>::max)() / channels_ / height;
}

bool Image::resize(int width, int height, ResizeFilter filter) {
  if (!canResize(width, height))
    return false;
  const int channels = channels_;
  if (filter == ResizeFilter::Bilinear) {
    if (hdr_)
      hdr_data_ =
          bilinear(hdr_data_, width_, height_, width, height, channels);
    else
      ldr_ = bilinear(ldr_, width_, height_, width, height, channels);
  } else if (hdr_) {
    std::vector<float> result(width * height * channels);
    for (int y = 0; y < height; ++y) {
      const int source_y = static_cast<int>(std::int64_t{y} * height_ / height);
      for (int x = 0; x < width; ++x) {
        const int source_x = static_cast<int>(std::int64_t{x} * width_ / width);
        for (int c = 0; c < channels; ++c)
          result[(y * width + x) * channels + c] =
              hdr_data_[(source_y * width_ + source_x) * channels + c];
      }
    }
    hdr_data_ = std::move(result);
  } else {
    std::vector<std::uint8_t> result(width * height * channels);
    for (int y = 0; y < height; ++y) {
      const int source_y = static_cast<int>(std::int64_t{y} * height_ / height);
      for (int x = 0; x < width; ++x) {
        const int source_x = static_cast<int>(std::int64_t{x} * width_ / width);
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
