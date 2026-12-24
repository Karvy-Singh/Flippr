#include "tiff_io.h"
#include <algorithm>
#include <climits>
#include <cstdarg>
#include <cstdio>
#include <fstream>
#include <memory>
#include <tiffio.h>

namespace {
std::string last_error;

void save_error(const char *, const char *format, va_list args) {
  char text[256];
  std::vsnprintf(text, sizeof(text), format, args);
  last_error = text;
}

using File = std::unique_ptr<TIFF, decltype(&TIFFClose)>;

File open(const std::string &path, const char *mode) {
  last_error = "damaged TIFF file";
  TIFFSetWarningHandler(nullptr);
  TIFFSetErrorHandler(save_error);
  return File(TIFFOpen(path.c_str(), mode), TIFFClose);
}

int field(TIFF *file, std::uint32_t tag) {
  std::uint16_t value = 0;
  TIFFGetFieldDefaulted(file, tag, &value);
  return value;
}

// TIFF can store colors already multiplied by alpha, the other formats do not.
void unpremultiply(Tiff::Pixels &pixels) {
  const int colors = pixels.channels - 1;
  for (std::size_t i = 0; i < pixels.data.size(); i += pixels.channels) {
    const int alpha = pixels.data[i + colors];
    for (int c = 0; alpha > 0 && c < colors; ++c) {
      const int value = (pixels.data[i + c] * 255 + alpha / 2) / alpha;
      pixels.data[i + c] = static_cast<std::uint8_t>(std::min(value, 255));
    }
  }
}
}

namespace Tiff {
bool detect(const std::string &path) {
  std::string start(4, ' ');
  std::ifstream(path, std::ios::binary).read(&start[0], 4);
  // The last two are BigTIFF.
  return start == std::string("II*\0", 4) || start == std::string("MM\0*", 4) ||
         start == std::string("II+\0", 4) || start == std::string("MM\0+", 4);
}

std::string read(const std::string &path, Pixels &pixels) {
  const File owner = open(path, "r");
  TIFF *file = owner.get();
  if (!file)
    return last_error;

  if (!TIFFLastDirectory(file))
    return "multi-page TIFF is not supported";
  if (field(file, TIFFTAG_BITSPERSAMPLE) != 8 ||
      field(file, TIFFTAG_SAMPLEFORMAT) != SAMPLEFORMAT_UINT)
    return "only TIFF with 8-bit unsigned samples is supported";

  std::uint16_t photometric = PHOTOMETRIC_MINISWHITE;
  TIFFGetField(file, TIFFTAG_PHOTOMETRIC, &photometric);
  if (photometric != PHOTOMETRIC_RGB && photometric != PHOTOMETRIC_MINISBLACK)
    return "only RGB and grayscale TIFF is supported";

  const int colors = photometric == PHOTOMETRIC_RGB ? 3 : 1;
  const int channels = field(file, TIFFTAG_SAMPLESPERPIXEL);
  std::uint16_t extra_count = 0;
  std::uint16_t *extra = nullptr;
  TIFFGetFieldDefaulted(file, TIFFTAG_EXTRASAMPLES, &extra_count, &extra);
  const int alpha = extra_count == 1 ? extra[0] : EXTRASAMPLE_UNSPECIFIED;
  if (channels != colors &&
      (channels != colors + 1 || alpha == EXTRASAMPLE_UNSPECIFIED))
    return "TIFF with extra channels other than alpha is not supported";

  if (TIFFIsTiled(file))
    return "tiled TIFF is not supported";
  if (channels > 1 && field(file, TIFFTAG_PLANARCONFIG) != PLANARCONFIG_CONTIG)
    return "TIFF with separate color planes is not supported";
  if (field(file, TIFFTAG_ORIENTATION) != ORIENTATION_TOPLEFT)
    return "rotated or mirrored TIFF is not supported";
  if (!TIFFIsCODECConfigured(
          static_cast<std::uint16_t>(field(file, TIFFTAG_COMPRESSION))))
    return "TIFF compression is not supported by this libtiff";

  std::uint32_t width = 0;
  std::uint32_t height = 0;
  TIFFGetField(file, TIFFTAG_IMAGEWIDTH, &width);
  TIFFGetField(file, TIFFTAG_IMAGELENGTH, &height);
  if (width == 0 || height == 0 || height > INT_MAX / channels / width)
    return "TIFF dimensions are invalid or too large";

  // Grow row by row, a damaged file can claim a huge size.
  const std::size_t stride = static_cast<std::size_t>(width) * channels;
  for (std::uint32_t y = 0; y < height; ++y) {
    pixels.data.resize(stride * (y + 1));
    if (TIFFReadScanline(file, &pixels.data[y * stride], y, 0) != 1)
      return last_error;
  }

  pixels.width = static_cast<int>(width);
  pixels.height = static_cast<int>(height);
  pixels.channels = channels;
  if (channels != colors && alpha == EXTRASAMPLE_ASSOCALPHA)
    unpremultiply(pixels);
  return {};
}

bool write(const std::string &path, Pixels pixels) {
  const File owner = open(path, "w");
  TIFF *file = owner.get();
  if (!file)
    return false;

  const int channels = pixels.channels;
  TIFFSetField(file, TIFFTAG_IMAGEWIDTH, pixels.width);
  TIFFSetField(file, TIFFTAG_IMAGELENGTH, pixels.height);
  TIFFSetField(file, TIFFTAG_BITSPERSAMPLE, 8);
  TIFFSetField(file, TIFFTAG_SAMPLESPERPIXEL, channels);
  TIFFSetField(file, TIFFTAG_PHOTOMETRIC,
               channels < 3 ? PHOTOMETRIC_MINISBLACK : PHOTOMETRIC_RGB);
  if (channels == 2 || channels == 4) {
    const std::uint16_t alpha = EXTRASAMPLE_UNASSALPHA;
    TIFFSetField(file, TIFFTAG_EXTRASAMPLES, 1, &alpha);
  }
  TIFFSetField(file, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG);
  TIFFSetField(file, TIFFTAG_COMPRESSION, COMPRESSION_LZW);
  TIFFSetField(file, TIFFTAG_PREDICTOR, PREDICTOR_HORIZONTAL);
  TIFFSetField(file, TIFFTAG_ROWSPERSTRIP, TIFFDefaultStripSize(file, 0));

  const std::size_t stride = static_cast<std::size_t>(pixels.width) * channels;
  for (int y = 0; y < pixels.height; ++y)
    if (TIFFWriteScanline(file, &pixels.data[y * stride], y, 0) != 1)
      return false;
  // TIFFClose cannot report a failed write.
  return TIFFFlush(file) == 1;
}
}
