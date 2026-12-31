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
#include <string>
#include <vector>
#ifndef _WIN32
#include <csignal>
#include <sys/resource.h>
#endif
#include <webp/decode.h>
#include <webp/encode.h>
#ifdef FLIPPR_HAS_TIFF
#include <tiffio.h>

static void test_tiff(const std::filesystem::path &directory) {
  const auto png = (directory / "pixels.png").string();
  const auto tif = (directory / "pixels.tif").string();
  const auto tiff = (directory / "pixels.tiff").string();
  const unsigned char pixels[] = {10, 20, 30, 0, 40, 50, 60, 127,
                                  70, 80, 90, 255, 100, 110, 120, 1};
  Image image;
  for (int channels : {3, 4}) {
    assert(stbi_write_png(png.c_str(), 2, 2, channels, pixels, 2 * channels));
    assert(image.load(png) && image.convert(tif));
    assert(image.load(tif) && image.convert(tiff));
    assert(image.load(tiff) && image.channels() == channels);
    assert(image.convert(png));
    int w, h, c;
    auto *data = stbi_load(png.c_str(), &w, &h, &c, 0);
    assert(data && w == 2 && h == 2 && c == channels);
    assert(std::equal(pixels, pixels + 4 * channels, data));
    stbi_image_free(data);
  }

  auto write_page = [](TIFF *file, int bits) {
    unsigned char row[6] = {};
    assert(TIFFSetField(file, TIFFTAG_IMAGEWIDTH, 1));
    assert(TIFFSetField(file, TIFFTAG_IMAGELENGTH, 1));
    assert(TIFFSetField(file, TIFFTAG_SAMPLESPERPIXEL, 3));
    assert(TIFFSetField(file, TIFFTAG_BITSPERSAMPLE, bits));
    assert(TIFFSetField(file, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_RGB));
    assert(TIFFWriteScanline(file, row, 0) == 1);
    assert(TIFFWriteDirectory(file));
  };
  TIFF *file = TIFFOpen(tif.c_str(), "w");
  assert(file);
  write_page(file, 16);
  TIFFClose(file);
  assert(!image.load(tif));
  file = TIFFOpen(tif.c_str(), "w");
  assert(file);
  write_page(file, 8);
  write_page(file, 8);
  TIFFClose(file);
  assert(!image.load(tif));
}
#endif

static void test_atomic_output(const std::filesystem::path &parent) {
  namespace fs = std::filesystem;
  const auto directory = parent / "atomic";
  fs::remove_all(directory);
  fs::create_directories(directory);
  const auto photo = directory / "photo.jpg";
  auto contents = [](const fs::path &path) {
    std::ifstream file(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(file), {});
  };
  // Also catches temporary files that were left behind.
  auto file_count = [&] {
    return std::distance(fs::directory_iterator(directory), {});
  };

  Image image;
  {
    std::ofstream file(parent / "source.ppm", std::ios::binary);
    file << "P6\n64 64\n255\n";
    for (int i = 0; i < 64 * 64 * 3; ++i)
      file.put(static_cast<char>(i * 31 % 251));
  }
  assert(image.load((parent / "source.ppm").string()));
  assert(image.convert(photo.string()));
  const auto original = contents(photo);
  assert(!original.empty() && file_count() == 1);

  // The encoder rejects an image without pixels after opening its output.
  assert(!Image().convert(photo.string()));
  assert(contents(photo) == original && file_count() == 1);
  assert(!Image().convert((directory / "new.jpg").string()));
  assert(file_count() == 1);

  assert(image.convert(photo.string(), 10));
  assert(!contents(photo).empty() && contents(photo) != original);
  assert(file_count() == 1);

  // Read-only files stay protected (unless the test runs as root).
  fs::permissions(photo, fs::perms::owner_read);
  if (!std::ofstream(photo, std::ios::app)) {
    const auto locked = contents(photo);
    assert(!image.convert(photo.string()));
    assert(contents(photo) == locked && file_count() == 1);
  }
  fs::permissions(photo, fs::perms::owner_read | fs::perms::owner_write);

#ifndef _WIN32
  assert(image.convert(photo.string()));
  assert(fs::status(photo).permissions() ==
         (fs::perms::owner_read | fs::perms::owner_write));

  fs::create_symlink("photo.jpg", directory / "link.jpg");
  assert(image.convert((directory / "link.jpg").string(), 20));
  assert(fs::is_symlink(directory / "link.jpg"));
  assert(contents(photo) != original && file_count() == 2);
  fs::remove(directory / "link.jpg");

  // A file size limit makes writes fail the way a full disk does.
  std::vector<std::string> formats = {"png", "jpg", "bmp", "tga", "hdr", "webp"};
#ifdef FLIPPR_HAS_TIFF
  formats.push_back("tif");
#endif
  std::signal(SIGXFSZ, SIG_IGN);
  rlimit limit;
  assert(getrlimit(RLIMIT_FSIZE, &limit) == 0);
  for (const auto &format : formats) {
    const auto output = directory / ("photo." + format);
    std::ofstream(output) << "previous";
    const auto files = file_count();
    const rlimit small = {100, limit.rlim_max};
    assert(setrlimit(RLIMIT_FSIZE, &small) == 0);
    const bool converted = image.convert(output.string());
    assert(setrlimit(RLIMIT_FSIZE, &limit) == 0);
    assert(!converted);
    assert(contents(output) == "previous" && file_count() == files);
  }
#endif
}

static void test_resize(const std::filesystem::path &directory) {
  const auto png = (directory / "resize.png").string();
  const auto hdr = (directory / "resize.hdr").string();
  using Bytes = std::vector<unsigned char>;
  auto resized = [&](int width, int height, int channels, const Bytes &pixels,
                     int new_width, int new_height, ResizeFilter filter) {
    assert(stbi_write_png(png.c_str(), width, height, channels, pixels.data(),
                          width * channels));
    Image image;
    assert(image.load(png) && image.channels() == channels);
    assert(image.resize(new_width, new_height, filter));
    assert(image.width() == new_width && image.height() == new_height);
    assert(image.convert(png));
    int w, h, c;
    auto *data = stbi_load(png.c_str(), &w, &h, &c, 0);
    assert(data && w == new_width && h == new_height && c == channels);
    const Bytes result(data, data + w * h * c);
    stbi_image_free(data);
    return result;
  };
  const auto nearest = ResizeFilter::Nearest;
  const auto bilinear = ResizeFilter::Bilinear;

  // The edges keep their value and the pixels between them are blended.
  const Bytes edge = {0, 200};
  assert(resized(2, 1, 1, edge, 4, 1, nearest) == Bytes({0, 0, 200, 200}));
  assert(resized(2, 1, 1, edge, 4, 1, bilinear) == Bytes({0, 50, 150, 200}));
  assert(resized(1, 2, 1, edge, 1, 4, bilinear) == Bytes({0, 50, 150, 200}));
  assert(resized(2, 1, 3, {0, 40, 255, 200, 80, 0}, 4, 1, bilinear) ==
         Bytes({0, 40, 255, 50, 50, 191, 150, 70, 64, 200, 80, 0}));
  assert(resized(2, 2, 1, {0, 100, 200, 40}, 3, 3, bilinear) ==
         Bytes({0, 50, 100, 100, 85, 70, 200, 120, 40}));
  assert(resized(2, 2, 1, {0, 100, 200, 40}, 1, 1, bilinear) == Bytes(1, 85));
  assert(resized(2, 1, 1, {0, 255}, 1, 1, bilinear) == Bytes(1, 128));
  assert(resized(1, 1, 1, Bytes(1, 77), 3, 2, bilinear) == Bytes(6, 77));
  assert(resized(3, 2, 1, Bytes(6, 255), 7, 5, bilinear) == Bytes(35, 255));

  // The colour hidden in a transparent pixel doesn't reach visible ones.
  const Bytes rgba = {255, 0, 0, 255, 0, 255, 0, 0};
  assert(resized(2, 1, 4, rgba, 1, 1, bilinear) == Bytes({255, 0, 0, 128}));
  assert(resized(2, 1, 4, rgba, 4, 1, bilinear) ==
         Bytes({255, 0, 0, 255, 255, 0, 0, 191, 255, 0, 0, 64, 0, 255, 0, 0}));
  assert(resized(2, 1, 4, rgba, 2, 1, bilinear) == rgba);
  assert(resized(2, 1, 2, {200, 255, 0, 0}, 1, 1, bilinear) ==
         Bytes({200, 128}));

  // HDR values aren't rounded or limited to 1.
  const float bright[] = {0, 0, 0, 4, 8, 0.5f};
  auto resized_hdr = [&](ResizeFilter filter) {
    assert(stbi_write_hdr(hdr.c_str(), 2, 1, 3, bright));
    Image image;
    assert(image.load(hdr) && image.isHdr());
    assert(image.resize(4, 1, filter) && image.isHdr() && image.convert(hdr));
    int w, h, c;
    float *data = stbi_loadf(hdr.c_str(), &w, &h, &c, 0);
    assert(data && w == 4 && h == 1 && c == 3);
    const std::vector<float> result(data, data + 12);
    stbi_image_free(data);
    return result;
  };
  assert(resized_hdr(nearest) ==
         std::vector<float>({0, 0, 0, 0, 0, 0, 4, 8, 0.5f, 4, 8, 0.5f}));
  assert(resized_hdr(bilinear) ==
         std::vector<float>({0, 0, 0, 1, 2, 0.125f, 3, 6, 0.375f, 4, 8, 0.5f}));

  Image image;
  assert(!image.resize(2, 2, bilinear));
  assert(image.load(hdr));
  assert(!image.resize(0, 2, bilinear) && !image.resize(2, -1, bilinear));
  assert(image.width() == 4 && image.height() == 1);
}

int main(int argc, char *argv[]) {
  const auto directory = std::filesystem::temp_directory_path() / "flippr-test";
  std::filesystem::create_directories(directory);
#ifdef FLIPPR_HAS_TIFF
  test_tiff(directory);
#endif
  test_atomic_output(directory);
  test_resize(directory);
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

  // An alpha channel only counts as transparency if a pixel isn't opaque.
  auto is_transparent = [&](const std::string &path, int channels,
                            const std::vector<unsigned char> &two_pixels) {
    assert(stbi_write_png(path.c_str(), 2, 1, channels, two_pixels.data(),
                          2 * channels));
    assert(image.load(path) && image.channels() == channels);
    return image.isTransparent();
  };
  const std::string gray = argc > 3 ? argv[3] : png.string();
  const std::string opaque = argc > 4 ? argv[4] : png.string();
  assert(is_transparent(gray, 2, {90, 255, 90, 254}));
  assert(!is_transparent(opaque, 4, {9, 8, 7, 255, 6, 5, 4, 255}));
  assert(!is_transparent(png.string(), 2, {90, 255, 0, 255}));
  assert(!is_transparent(png.string(), 3, {9, 8, 7, 6, 5, 4}));
  assert(!is_transparent(png.string(), 1, {0, 90}));
  assert(!hdr_image.isTransparent() && !Image().isTransparent());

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
