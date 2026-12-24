// keep conversion checks active in release builds
#undef NDEBUG
#include "img/img.h"
#include "img/stb_image.h"
#include "img/stb_image_write.h"
#include <cassert>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <sstream>
#include <string>
#include <tiffio.h>
#include <vector>

namespace {
using Bytes = std::vector<std::uint8_t>;
using Change = std::function<void(TIFF *)>;
constexpr int width = 3;
constexpr int height = 2;

Bytes sample(int channels) {
  Bytes pixels(width * height * channels);
  for (std::size_t i = 0; i < pixels.size(); ++i)
    pixels[i] = static_cast<std::uint8_t>(i * 37 + 11);
  return pixels;
}

Change set(std::uint32_t tag, int value) {
  return [=](TIFF *file) { assert(TIFFSetField(file, tag, value)); };
}

Change set_extra(std::uint16_t type) {
  return [=](TIFF *file) {
    assert(TIFFSetField(file, TIFFTAG_EXTRASAMPLES, 1, &type));
  };
}

// Saves uncompressed 8-bit pages, `change` adjusts the tags first.
void save(const std::string &path, int channels, Bytes pixels,
          const Change &change = [](TIFF *) {}, const char *mode = "w",
          int pages = 1) {
  TIFF *file = TIFFOpen(path.c_str(), mode);
  assert(file);
  while (pages-- > 0) {
    TIFFSetField(file, TIFFTAG_IMAGEWIDTH, width);
    TIFFSetField(file, TIFFTAG_IMAGELENGTH, height);
    TIFFSetField(file, TIFFTAG_BITSPERSAMPLE, 8);
    TIFFSetField(file, TIFFTAG_SAMPLESPERPIXEL, channels);
    TIFFSetField(file, TIFFTAG_PHOTOMETRIC,
                 channels < 3 ? PHOTOMETRIC_MINISBLACK : PHOTOMETRIC_RGB);
    TIFFSetField(file, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG);
    change(file);

    const bool tiled = TIFFIsTiled(file) != 0;
    const tmsize_t size = tiled ? TIFFTileSize(file) : TIFFStripSize(file);
    pixels.resize(size);
    if (tiled) {
      assert(TIFFWriteEncodedTile(file, 0, pixels.data(), size) == size);
    } else {
      for (std::uint32_t i = 0; i < TIFFNumberOfStrips(file); ++i)
        assert(TIFFWriteEncodedStrip(file, i, pixels.data(), size) == size);
    }
    assert(TIFFWriteDirectory(file));
  }
  TIFFClose(file);
}

Bytes read_png(const std::string &path, int channels) {
  int w, h, c;
  auto *data = stbi_load(path.c_str(), &w, &h, &c, 0);
  assert(data && w == width && h == height && c == channels);
  Bytes pixels(data, data + w * h * c);
  stbi_image_free(data);
  return pixels;
}
}

int main() {
  const std::filesystem::path directory = "flippr-tiff-test";
  std::filesystem::create_directories(directory);
  const std::string tiff = (directory / "image.tiff").string();
  const std::string png = (directory / "image.png").string();

  auto tiff_to_png = [&](int channels) {
    Image image;
    assert(image.load(tiff));
    assert(image.width() == width && image.height() == height);
    assert(image.channels() == channels && !image.isHdr());
    assert(image.convert(png));
    return read_png(png, channels);
  };

  // Gray and RGB, with and without alpha, survive PNG -> TIFF -> PNG.
  for (int channels = 1; channels <= 4; ++channels) {
    const Bytes pixels = sample(channels);
    assert(stbi_write_png(png.c_str(), width, height, channels, pixels.data(),
                          width * channels));
    Image image;
    assert(image.load(png));
    assert(image.convert(tiff));
    assert(tiff_to_png(channels) == pixels);
    assert(image.convert((directory / "image.tif").string()));
    assert(!image.convert((directory / "missing" / "image.tif").string()));
  }

  // Both byte orders, TIFF and BigTIFF.
  for (const char *mode : {"wl", "wb", "wl8", "wb8"}) {
    for (int compression :
         {COMPRESSION_NONE, COMPRESSION_LZW, COMPRESSION_PACKBITS}) {
      save(tiff, 3, sample(3), set(TIFFTAG_COMPRESSION, compression), mode);
      assert(tiff_to_png(3) == sample(3));
    }
  }

  // Colors stored multiplied by alpha come back as normal colors.
  save(tiff, 4,
       {128, 64, 0, 128, 10, 20, 30, 255, 0, 0, 0, 0,
        50, 25, 5, 50, 1, 1, 1, 2, 255, 0, 9, 255},
       set_extra(EXTRASAMPLE_ASSOCALPHA));
  assert(tiff_to_png(4) == Bytes({255, 128, 0, 128, 10, 20, 30, 255, 0, 0, 0, 0,
                                  255, 128, 26, 50, 128, 128, 128, 2,
                                  255, 0, 9, 255}));

  // Unsupported and damaged files are rejected with the reason.
  std::ostringstream errors;
  auto *console = std::cerr.rdbuf(errors.rdbuf());
  auto rejects = [&](const std::string &reason) {
    errors.str("");
    Image image;
    return !image.load(tiff) &&
           errors.str().find("(" + reason) != std::string::npos;
  };

  const struct {
    int channels;
    const char *reason;
    Change change;
  } unsupported[] = {
      {3, "only TIFF with 8-bit", set(TIFFTAG_BITSPERSAMPLE, 16)},
      {3, "only TIFF with 8-bit", set(TIFFTAG_SAMPLEFORMAT, SAMPLEFORMAT_INT)},
      {4, "only RGB", set(TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_SEPARATED)},
      {1, "only RGB", set(TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_MINISWHITE)},
      {4, "TIFF with extra channels", set_extra(EXTRASAMPLE_UNSPECIFIED)},
      {3, "TIFF with separate color planes",
       set(TIFFTAG_PLANARCONFIG, PLANARCONFIG_SEPARATE)},
      {3, "rotated", set(TIFFTAG_ORIENTATION, ORIENTATION_RIGHTTOP)},
      {3, "tiled TIFF",
       [](TIFF *file) {
         TIFFSetField(file, TIFFTAG_TILEWIDTH, 16);
         TIFFSetField(file, TIFFTAG_TILELENGTH, 16);
       }},
  };
  for (const auto &file : unsupported) {
    save(tiff, file.channels, sample(file.channels), file.change);
    assert(rejects(file.reason));
  }

  save(tiff, 3, sample(3), [](TIFF *) {}, "w", 2);
  assert(rejects("multi-page TIFF"));

  save(tiff, 3, sample(3), set(TIFFTAG_COMPRESSION, COMPRESSION_LZW));
  std::fstream(tiff, std::ios::in | std::ios::out | std::ios::binary)
      .seekp(8)
      .write("\xff\xff\xff\xff", 4);
  assert(rejects(""));
  std::filesystem::resize_file(tiff, 6);
  assert(rejects(""));
  std::cerr.rdbuf(console);

  std::filesystem::remove_all(directory);
}
