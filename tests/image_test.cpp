// keep conversion checks active in release builds
#undef NDEBUG
#include "img/img.h"
#include "img/stb_image.h"
#include "img/stb_image_write.h"
#include <algorithm>
#include <array>
#include <cassert>
#include <filesystem>
#include <fstream>

int main(int argc, char *argv[]) {
  const auto directory = std::filesystem::temp_directory_path() / "flippr-test";
  std::filesystem::create_directories(directory);
  const auto input = directory / "input.ppm";
  const auto png = directory / "output.png";
  const auto hdr = directory / "output.hdr";

  {
    std::ofstream file(input, std::ios::binary);
    const unsigned char pixels[] = {255, 0, 0, 0, 255, 0};
    file << "P6\n2 1\n255\n";
    file.write(reinterpret_cast<const char *>(pixels), sizeof(pixels));
  }

  Image image;
  assert(image.load(input.string()));
  assert(image.width() == 2);
  assert(image.height() == 1);
  assert(!image.isHdr());
  assert(image.resize(4, 2));
  assert(image.width() == 4);
  assert(image.height() == 2);
  assert(image.convert(png.string()));
  assert(image.convert(hdr.string()));

  Image hdr_image;
  assert(hdr_image.load(hdr.string()));
  assert(hdr_image.isHdr());
  assert(hdr_image.width() == 4);
  assert(hdr_image.height() == 2);
  assert(hdr_image.convert((directory / "roundtrip.png").string()));

  const float pixels[] = {0, 0.25f, 0.5f, 1, 2, 4, 1e30f, 0, 0};
  const std::string bright = argc > 1 ? argv[1] : hdr.string();
  assert(stbi_write_hdr(bright.c_str(), 3, 1, 3, pixels));
  assert(hdr_image.load(bright));
  auto check_pixels = [&](const std::array<unsigned char, 9> &expected) {
    int width, height, channels;
    auto *data = stbi_load(png.string().c_str(), &width, &height, &channels, 0);
    assert(data && width == 3 && height == 1 && channels == 3);
    assert(std::equal(expected.begin(), expected.end(), data));
    stbi_image_free(data);
  };

  assert(hdr_image.convert(png.string()));
  check_pixels({0, 64, 128, 255, 255, 255, 255, 0, 0});
  assert(hdr_image.convert(png.string(), 90, {-2, ToneMap::Clamp}));
  check_pixels({0, 16, 32, 64, 128, 255, 255, 0, 0});
  assert(hdr_image.convert(png.string(), 90, {0, ToneMap::Reinhard}));
  check_pixels({0, 51, 85, 128, 170, 204, 255, 0, 0});
  assert(hdr_image.convert(png.string(), 90, {1, ToneMap::Reinhard}));
  check_pixels({0, 85, 128, 170, 204, 227, 255, 0, 0});

  std::filesystem::remove_all(directory);
}
