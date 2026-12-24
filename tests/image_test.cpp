// keep conversion checks active in release builds
#undef NDEBUG
#include "img/img.h"
#include "img/stb_image.h"
#include "img/stb_image_write.h"
#include <algorithm>
#include <array>
#include <cassert>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <vector>
#include <webp/decode.h>
#include <webp/encode.h>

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

  const auto webp = (directory / "output.webp").string();
  constexpr int side = 32;
  std::array<unsigned char, side * side * 3> rgb{};
  for (int i = 0; i < side * side; ++i)
    std::fill_n(rgb.begin() + i * 3, 3, (i * 37) % 256);
  assert(stbi_write_png(png.string().c_str(), side, side, 3, rgb.data(), side * 3));
  assert(image.load(png.string()));
  auto webp_error = [&](int quality) {
    assert(image.convert(webp, quality));
    std::ifstream file(webp, std::ios::binary);
    const std::vector<unsigned char> encoded{std::istreambuf_iterator<char>(file),
                                             std::istreambuf_iterator<char>()};
    int width, height;
    auto *data = WebPDecodeRGB(encoded.data(), encoded.size(), &width, &height);
    assert(data && width == side && height == side);
    int error = 0;
    for (std::size_t i = 0; i < rgb.size(); ++i)
      error += std::abs(data[i] - rgb[i]);
    WebPFree(data);
    return error;
  };
  const int low_quality_error = webp_error(5);
  assert(webp_error(95) < low_quality_error);
  assert(image.load(webp));
  assert(image.channels() == 3 && !image.isHdr());

  const unsigned char rgba[] = {100, 150, 200, 0, 100, 150, 200, 127,
                                100, 150, 200, 255};
  assert(stbi_write_png(png.string().c_str(), 3, 1, 4, rgba, 12));
  assert(image.load(png.string()));
  const std::string transparent = argc > 2 ? argv[2] : webp;
  assert(image.convert(transparent));
  auto check_alpha = [&](const std::string &path) {
    assert(image.load(path) && image.channels() == 4);
    assert(image.convert(png.string()));
    int width, height, channels;
    auto *data = stbi_load(png.string().c_str(), &width, &height, &channels, 0);
    assert(data && width == 3 && height == 1 && channels == 4);
    for (int i = 3; i < 12; i += 4)
      assert(data[i] == rgba[i]);
    for (int i = 8; i < 11; ++i)
      assert(std::abs(data[i] - rgba[i]) < 5);
    stbi_image_free(data);
  };
  check_alpha(transparent);

  // Clear VP8L's optional alpha hint without changing the actual pixels.
  unsigned char *encoded = nullptr;
  const auto size = WebPEncodeLosslessRGBA(rgba, 3, 1, 12, &encoded);
  assert(size > 24 && encoded[20] == 0x2f && (encoded[24] & 0x10));
  encoded[24] &= ~0x10;
  std::ofstream(webp, std::ios::binary)
      .write(reinterpret_cast<const char *>(encoded), size);
  WebPFree(encoded);
  check_alpha(webp);

  std::filesystem::resize_file(webp, 12);
  assert(!image.load(webp));
  assert(stbi_write_jpg(webp.c_str(), 3, 1, 4, rgba, 90));
  assert(!image.load(webp));

  std::filesystem::remove_all(directory);
}
