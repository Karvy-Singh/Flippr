// Compares what flippr plan says with what the conversion really does.
// keep the checks active in release builds
#undef NDEBUG
#include "img/file_info.h"
#include "img/formats.h"
#include "img/stb_image.h"
#include "img/stb_image_write.h"
#include "plan.h"
#include <algorithm>
#include <cassert>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <random>
#include <sstream>

namespace {
namespace fs = std::filesystem;
using Bytes = std::vector<unsigned char>;

const fs::path directory =
    fs::temp_directory_path() /
    ("flippr-plan-test-" + std::to_string(std::random_device{}()));

std::string path(const std::string &name) { return (directory / name).string(); }

void check(bool passed, const std::string &expected, const std::string &report) {
  if (passed)
    return;
  std::cerr << "expected: " << expected << "\nin:\n" << report << '\n';
  std::exit(1);
}

bool has(const std::string &report, const std::string &text) {
  return report.find('\n' + text) != std::string::npos;
}

// ---- Input files ----

Bytes bytes(const std::string &text) { return {text.begin(), text.end()}; }

Bytes operator+(Bytes left, const Bytes &right) {
  left.insert(left.end(), right.begin(), right.end());
  return left;
}

Bytes number(std::uint32_t value, int length, bool little = false) {
  Bytes result(length);
  for (int i = 0; i < length; ++i)
    result[little ? i : length - 1 - i] = static_cast<unsigned char>(value >> 8 * i);
  return result;
}

std::string save(const std::string &name, const Bytes &content) {
  std::ofstream(path(name), std::ios::binary)
      .write(reinterpret_cast<const char *>(content.data()), content.size());
  return path(name);
}

Bytes load(const std::string &file) {
  std::ifstream stream(file, std::ios::binary);
  return {std::istreambuf_iterator<char>(stream), {}};
}

Bytes insert(const Bytes &file, std::size_t at, const Bytes &part) {
  return Bytes(file.begin(), file.begin() + at) + part +
         Bytes(file.begin() + at, file.end());
}

// The decoder doesn't look at the checksums of PNG files.
Bytes chunk(const std::string &type, const Bytes &data) {
  return number(static_cast<std::uint32_t>(data.size()), 4) + bytes(type) + data +
         Bytes(4);
}

Bytes uncompressed_zlib(const Bytes &data) {
  const auto size = static_cast<std::uint32_t>(data.size());
  return Bytes{0x78, 1, 1} + number(size, 2, true) + number(~size, 2, true) + data +
         Bytes(4);
}

Bytes png(int width, int height, int bits, int color_type, const Bytes &rows,
          const Bytes &chunks = {}) {
  return bytes("\x89PNG\r\n\x1a\n") +
         chunk("IHDR", number(width, 4) + number(height, 4) +
                           Bytes{static_cast<unsigned char>(bits),
                                 static_cast<unsigned char>(color_type), 0, 0, 0}) +
         chunks + chunk("IDAT", uncompressed_zlib(rows)) + chunk("IEND", {});
}

std::string save_png(const std::string &name, int width, int height, int channels,
                     const Bytes &pixels, const Bytes &chunks = {}) {
  assert(stbi_write_png(path(name).c_str(), width, height, channels, pixels.data(),
                        width * channels));
  return save(name, insert(load(path(name)), 33, chunks));
}

Bytes segment(int marker, const Bytes &data) { // of a JPEG file
  return Bytes{0xff, static_cast<unsigned char>(marker)} +
         number(static_cast<std::uint32_t>(data.size() + 2), 2) + data;
}

// Needs to be rotated, and has a resolution of 300 DPI and a GPS position.
Bytes exif(bool little) {
  auto entry = [little](int tag, int type, std::uint32_t value) {
    const int size = type == 3 ? 2 : 4;
    return number(tag, 2, little) + number(type, 2, little) + number(1, 4, little) +
           number(value, size, little) + Bytes(4 - size);
  };
  return bytes(little ? "II" : "MM") + number(42, 2, little) + number(8, 4, little) +
         number(5, 2, little) + entry(0x112, 3, 6) + entry(0x11a, 5, 74) +
         entry(0x128, 3, 2) + entry(0x8769, 4, 82) + entry(0x8825, 4, 84) +
         Bytes(4) + number(600, 4, little) + number(2, 4, little) + Bytes(2) +
         number(1, 2, little) + entry(2, 5, 0) + Bytes(4);
}

Bytes profile(const std::string &name, const std::vector<double> &primaries) {
  Bytes tags = number(4, 4), values;
  auto tag = [&](const std::string &type, const Bytes &value) {
    tags = tags + bytes(type) +
           number(static_cast<std::uint32_t>(128 + 52 + values.size()), 4) +
           number(static_cast<std::uint32_t>(value.size()), 4);
    values = values + value;
  };
  Bytes text;
  for (const char letter : name)
    text = text + Bytes{0, static_cast<unsigned char>(letter)};
  tag("desc", bytes("mluc") + Bytes(4) + number(1, 4) + number(12, 4) +
                  bytes("enUS") + number(static_cast<std::uint32_t>(text.size()), 4) +
                  number(28, 4) + text);
  for (int color = 0; color < 3; ++color) {
    Bytes value = bytes("XYZ ") + Bytes(4);
    for (int i = 3 * color; i < 3 * color + 3; ++i)
      value = value + number(static_cast<std::uint32_t>(
                                 static_cast<std::int32_t>(primaries[i] * 65536)),
                             4);
    tag(std::string(1, "rgb"[color]) + "XYZ", value);
  }
  return Bytes(128) + tags + values;
}

Bytes iccp(const Bytes &icc) {
  return chunk("iCCP", bytes("icc") + Bytes(2) + uncompressed_zlib(icc));
}

const Bytes wide_profile =
    profile("Display P3", {0.51512, 0.2412, -0.00105, 0.29198, 0.69225, 0.04189,
                           0.1571, 0.06657, 0.78407});
const Bytes srgb_profile =
    profile("Web", {0.43607, 0.22249, 0.01392, 0.38515, 0.71687, 0.09708, 0.14307,
                    0.06061, 0.7141});

// One red and one green pixel, 0.1 and 0.2 seconds long.
Bytes gif() {
  auto frame = [](int delay, int code) {
    return Bytes{0x21, 0xf9, 4, 0, static_cast<unsigned char>(delay), 0, 0, 0} +
           Bytes{0x2c, 0, 0, 0, 0, 1, 0, 1, 0, 0} +
           Bytes{2, 2, static_cast<unsigned char>(code), 1, 0};
  };
  return bytes("GIF89a") + Bytes{1, 0, 1, 0, 0x80, 0, 0} +
         Bytes{255, 0, 0, 0, 255, 0} + frame(10, 0x44) + frame(20, 0x4c) + bytes(";");
}

// The merged image of two layers: a row of four pixels with an extra channel.
Bytes psd() {
  auto sized = [](const Bytes &data) {
    return number(static_cast<std::uint32_t>(data.size()), 4) + data;
  };
  const Bytes resolution = bytes("8BIM") + number(1005, 2) + Bytes(2) +
                           sized(number(72 << 16, 4) + Bytes(12));
  const Bytes iptc = bytes("8BIM") + number(1028, 2) + Bytes(2) + sized(Bytes{28, 2});
  return bytes("8BPS") + number(1, 2) + Bytes(6) + number(5, 2) + number(1, 4) +
         number(4, 4) + number(8, 2) + number(3, 2) + sized({}) +
         sized(resolution + iptc) + sized(sized(number(2, 2) + Bytes(20))) + Bytes(2) +
         Bytes{10, 20, 30, 40} + Bytes{50, 60, 70, 80} + Bytes{90, 100, 110, 120} +
         Bytes(4, 255) + Bytes(4, 7);
}

struct Scene {
  int width = 160, height = 100;
  Bytes photo, text, cutout; // the last one is RGBA

  Scene() {
    for (int y = 0; y < height; ++y)
      for (int x = 0; x < width; ++x) {
        const int noise = (x * y / 37 + 13 * (x ^ y)) % 32;
        const Bytes pixel = {static_cast<unsigned char>(x + noise),
                             static_cast<unsigned char>(2 * y + noise),
                             static_cast<unsigned char>(200 - x + noise)};
        photo = photo_and(photo, pixel);
        text.insert(text.end(), 3, x / 3 % 4 == 0 && y / 10 % 2 ? 20 : 255);
        cutout = photo_and(cutout, pixel);
        cutout.push_back(static_cast<unsigned char>(std::min(2 * x, 255)));
      }
  }
  static Bytes photo_and(Bytes &pixels, const Bytes &pixel) {
    pixels.insert(pixels.end(), pixel.begin(), pixel.end());
    return std::move(pixels);
  }
};

// ---- Comparing a report with the real conversion ----

// 8-bit RGBA. HDR files are read like flippr convert does.
Bytes rgba(const Image &image) {
  if (image.isHdr()) {
    Image converted;
    assert(image.convert(path("rgba.png")) && converted.load(path("rgba.png")));
    return rgba(converted);
  }
  Bytes result;
  const int channels = image.channels();
  for (std::size_t i = 0; i < image.pixels().size(); i += channels) {
    const auto *pixel = &image.pixels()[i];
    for (int color = 0; color < 3; ++color)
      result.push_back(pixel[channels < 3 ? 0 : color]);
    result.push_back(channels % 2 ? 255 : pixel[channels - 1]);
  }
  return result;
}

int largest_difference(const Bytes &a, const Bytes &b, bool alpha) {
  assert(a.size() == b.size());
  int largest = 0;
  for (std::size_t i = 0; i < a.size(); ++i)
    if (alpha == (i % 4 == 3))
      largest = std::max(largest, std::abs(a[i] - b[i]));
  return largest;
}

std::vector<float> hdr_values(const std::string &file) {
  int width, height, channels;
  float *data = stbi_loadf(file.c_str(), &width, &height, &channels, 3);
  assert(data);
  const std::vector<float> result(data, data + 3 * width * height);
  stbi_image_free(data);
  return result;
}

// Every claim of the report has to be true for the file that Flippr writes.
std::string verify(const std::string &input, const std::string &format,
                   const PlanOptions &options = {}) {
  const std::string output = path("copy." + format);
  Image planned, image, copy;
  assert(planned.load(input) && image.load(input));
  std::ostringstream out;
  const int code = plan(out, planned, input, output, options);
  const std::string report = out.str();
  if (options.width || options.height) {
    const Size size =
        scale({image.width(), image.height()}, options.width, options.height);
    assert(image.resize(size.width, size.height, options.filter));
  }
  fs::remove(output);
  const bool converted = image.convert(output, options.quality, options.hdr);
  check(code == (converted ? 0 : 1), "the same result as the conversion", report);
  if (!converted)
    return report;

  assert(copy.load(output));
  const std::string size =
      std::to_string(copy.width()) + 'x' + std::to_string(copy.height());
  check(copy.width() == image.width() && copy.height() == image.height() &&
            report.find(size) != std::string::npos,
        "the size " + size, report);
  check(has(report, "HDR: preserved\n") == copy.isHdr() || !image.isHdr(),
        "whether the copy is HDR", report);
  const Bytes before = rgba(image), after = rgba(copy);
  if (has(report, "Encoding: lossless\n"))
    check(before == after, "the same pixels", report);
  if (has(report, "Transparency: will be lost"))
    check(image.isTransparent() && !copy.isTransparent(), "transparency", report);
  else
    check(largest_difference(before, after, true) == 0, "the same alpha", report);
  if (has(report, "HDR: preserved\n"))
    check(hdr_values(input) == hdr_values(output), "the same HDR values", report);
  if (has(report, "Color: grayscale"))
    check(has(report, "Color: grayscale, preserved") == (copy.channels() < 3),
          "how grayscale is stored", report);
  const FileInfo file = read_file_info(output);
  check(!file.profile && !file.exif && !file.gps && !file.iptc && !file.xmp &&
            !file.text && !file.dpi && file.orientation == 1 && file.frames == 1,
        "no metadata, profile or animation in the copy", report);

  for (const auto &other : formats()) {
    const std::string start = "Alternative: ." + other.name + " keeps ";
    if (!has(report, start))
      continue;
    const std::string kept = path("kept." + other.name);
    check(supports(other.name, true) && image.convert(kept) && copy.load(kept),
          "an output that works instead of ." + other.name, report);
    const Bytes pixels = rgba(copy);
    if (has(report, start + "it (loss"))
      check(largest_difference(before, pixels, true) == 0, "the same alpha", report);
    if (has(report, start + "it (lossless") || has(report, start + "them exactly"))
      check(before == pixels, "the same pixels in ." + other.name, report);
    if (has(report, start + "the full range"))
      check(hdr_values(input) == hdr_values(kept), "the same HDR values", report);
  }
  return report;
}

void expect(const std::string &report, const std::vector<std::string> &lines) {
  for (const auto &line : lines)
    check(has(report, line + '\n'), line, report);
}

void refuse(const std::string &report, const std::string &text) {
  check(!has(report, text), "no \"" + text + '"', report);
}

// ---- Tests ----

void test_transparency(const Scene &scene) {
  const auto cutout =
      save_png("cutout.png", scene.width, scene.height, 4, scene.cutout);
  const auto gray = save_png("gray-alpha.png", 2, 1, 2, {90, 255, 80, 254});
  const auto opaque = save_png("opaque.png", 2, 1, 4, {9, 8, 7, 255, 6, 5, 4, 255});
  const std::string png = "Alternative: .png keeps it (lossless)\n";
  const std::string webp = "Alternative: .webp keeps it (lossy)\n";
  const std::string tif = supports("tif", true)
                              ? "Alternative: .tif keeps it (lossless, uncompressed)\n"
                              : "";
  auto advice = [](const std::string &report) {
    const auto start = report.find("Warning: ");
    return start == std::string::npos ? "" : report.substr(start);
  };
  auto same = [&](const std::string &report, const std::string &expected) {
    check(advice(report) == expected, expected, report);
  };
  same(verify(cutout, "jpg"),
       "Warning: .jpg output drops the transparency\n" + png + webp + tif);
  same(verify(gray, "jpeg"),
       "Warning: .jpeg output drops the transparency\n" + png + webp);
  same(verify(gray, "bmp"), "Warning: .bmp output drops the transparency\n" + png);
  expect(verify(cutout, "hdr"), {"Warning: .hdr output drops the transparency"});
  for (const char *format : {"png", "webp", "tga", "bmp"})
    same(verify(cutout, format), "");
  for (const char *format : {"jpg", "bmp", "webp"})
    same(verify(opaque, format), "");
}

void test_sizes() {
  for (const int width : {16383, 16384, 20000, 65535, 65536}) {
    const auto wide = save_png("wide.png", width, 1, 4, Bytes(4 * width, 100));
    for (const auto &format : formats())
      if (format.output)
        verify(wide, format.name); // fails where the conversion fails
  }
  expect(verify(path("wide.png"), "png"),
         {"Resolution: preserved (65536x1, 65536:1)"});
}

void test_geometry(const Scene &scene) {
  const auto photo = save_png("photo.png", scene.width, scene.height, 3, scene.photo);
  PlanOptions options;
  options.width = 320;
  options.height = 50;
  expect(verify(photo, "png", options),
         {"Resolution: 160x100 (8:5) -> 320x50 (32:5)",
          "Scale: 200% of the width and 50% of the height, nothing is cropped",
          "Warning: 320x50 stretches the image from 8:5 to 32:5",
          "Alternative: --width 320 alone keeps the proportions (320x200)",
          "Alternative: --height 50 alone keeps the proportions (80x50)",
          "Warning: the image is enlarged, which adds pixels but no detail"});
  options.height = 0;
  auto report = verify(photo, "png", options);
  expect(report, {"Resolution: 160x100 (8:5) -> 320x200",
                  "Scale: 200%, nothing is cropped",
                  "Alternative: --filter bilinear gives photos smoother edges"});
  refuse(report, "Warning: 320x200 stretches");
  options.width = 33; // 33x20.625 has to be rounded
  options.filter = ResizeFilter::Bilinear;
  report = verify(photo, "png", options);
  expect(report, {"Resolution: 160x100 (8:5) -> 33x20",
                  "Scale: 21%, nothing is cropped",
                  "Encoding: lossless, after the changes listed below"});
  refuse(report, "Warning");
  expect(verify(photo, "png"),
         {"Resolution: preserved (160x100, 8:5)", "Encoding: lossless"});

  Image image;
  assert(image.load(photo) && !image.resize(1 << 24, 1 << 24));
  Bytes column(60000);
  for (std::size_t i = 0; i < column.size(); ++i)
    column[i] = static_cast<unsigned char>(i / 1000);
  assert(image.load(save_png("column.png", 1, 60000, 1, column)));
  assert(image.resize(1, 50000));
  assert(image.pixels().front() == 0 && image.pixels()[25000] == 30 &&
         image.pixels().back() == 59);
}

void test_precision() {
  Bytes deep = {0}, exact = {0}; // each row starts with its filter
  for (int i = 0; i < 256; ++i) {
    deep = deep + number(i * 64, 2);
    exact = exact + number(i * 257, 2);
  }
  const auto file = save("deep.png", png(256, 1, 16, 0, deep));
  for (const char *format : {"png", "webp", "hdr"})
    expect(verify(file, format),
           {"Warning: Flippr reads 16-bit values as 8-bit, so fine gradations are "
            "lost in every output"});
  expect(verify(file, "png"), {"Precision: 16 bits per channel are reduced to 8",
                               "Encoding: lossless, after the changes listed below"});
  Image copy;
  assert(copy.load(path("copy.png")));
  for (int i = 0; i < 256; ++i)
    assert(copy.pixels()[i] == i * 64 / 256); // four values become the same one
  const auto report = verify(save("exact.png", png(256, 1, 16, 0, exact)), "png");
  expect(report, {"Precision: 8 bits per channel", "Encoding: lossless"});
  refuse(report, "Warning");

  expect(verify(path("photo.png"), "hdr"),
         {"Precision: 8 bits per channel, rounded for .hdr",
          "Warning: .hdr output rounds 8-bit values, by up to 2 of 255",
          "Alternative: .png keeps them exactly"});
  Image image;
  assert(image.load(path("photo.png")) && copy.load(path("copy.hdr")));
  const int rounding = largest_difference(rgba(image), rgba(copy), false);
  assert(rounding > 0 && rounding <= 2);
}

void test_hdr() {
  std::vector<float> bright(300, 0.25f), dim(300, 0.25f);
  for (int i = 0; i < 12; ++i)
    bright[3 * i] = i % 2 ? 2.f : 4.f;
  assert(stbi_write_hdr(path("bright.hdr").c_str(), 10, 10, 3, bright.data()));
  assert(stbi_write_hdr(path("dim.hdr").c_str(), 10, 10, 3, dim.data()));
  Image copy;
  auto highlights = [&copy] { // how the pixels with 4 and 2 are stored
    assert(copy.load(path("copy.png")));
    return Bytes{copy.pixels()[0], copy.pixels()[3]};
  };
  const std::string reinhard =
      "Alternative: --tone-map reinhard compresses highlights instead of clipping them";

  PlanOptions options;
  expect(verify(path("bright.hdr"), "png", options),
         {"Encoding: lossless, after the changes listed below",
          "Precision: 32-bit HDR is reduced to 8 bits per channel",
          "HDR: at 0 EV, 12% of pixels would clip",
          "Alternative: .hdr keeps the full range, but fewer programs can open it",
          "Warning: at 0 EV, 12% of pixels would clip", reinhard});
  assert(highlights() == Bytes({255, 255}));
  options.hdr.tone_map = ToneMap::Reinhard;
  refuse(verify(path("bright.hdr"), "png", options), "Alternative: --tone-map");
  assert(highlights() == Bytes({204, 170}));
  options.hdr.tone_map = ToneMap::Clamp;
  options.hdr.exposure = -2;
  options.exposure = "-2";
  auto report = verify(path("bright.hdr"), "png", options);
  expect(report, {"HDR: at -2 EV, no pixels would clip", "Exposure: -2 EV"});
  refuse(report, "Alternative: --tone-map");
  assert(highlights() == Bytes({255, 128}));
  options.hdr.exposure = -1;
  options.exposure = "-1.0";
  expect(verify(path("bright.hdr"), "png", options),
         {"HDR: at -1.0 EV, 6.0% of pixels would clip", reinhard});

  refuse(verify(path("dim.hdr"), "png"), "Alternative: --tone-map");
  assert(highlights() == Bytes({64, 64}));
  options = {};
  options.hdr.tone_map = ToneMap::Reinhard;
  expect(verify(path("dim.hdr"), "png", options),
         {"Warning: reinhard darkens the image, although at 0 EV, no pixels would clip",
          "Alternative: --tone-map clamp keeps its brightness"});
  assert(highlights() == Bytes({51, 51}));
  report = verify(path("bright.hdr"), "hdr");
  expect(report, {"Precision: 32-bit HDR, preserved", "Encoding: lossless"});
  refuse(report, "Warning");
}

void test_structure() {
  Image copy;
  expect(verify(save("frames.gif", gif()), "png"),
         {"Structure: 2 frames, 0.30 seconds", "Color: palette of 2 colors, stored as RGB",
          "Warning: .png output keeps only the first GIF frame"});
  assert(copy.load(path("copy.png")));
  assert(rgba(copy) == Bytes({255, 0, 0, 255}));

  const auto frame = [](int delay) { // the divisor 0 means 1/100 seconds
    return chunk("fcTL", Bytes(20) + number(delay, 2) + Bytes(6));
  };
  expect(verify(save_png("frames.png", 1, 1, 3, {1, 2, 3},
                         chunk("acTL", number(3, 4) + Bytes(4)) + frame(10) +
                             frame(20) + frame(120)),
                "webp"),
         {"Structure: 3 frames, 1.50 seconds",
          "Warning: .webp output keeps only the still image of this animated PNG"});

  expect(verify(save("layers.psd", psd()), "png"),
         {"Structure: 2 layers and 1 extra channel",
          "Metadata: IPTC and 72 DPI will be dropped",
          "Warning: .png output keeps only the merged image, without its 2 layers and "
          "1 extra channel"});
  assert(copy.load(path("copy.png")));
  const Bytes merged = rgba(copy);
  assert(Bytes(merged.begin(), merged.begin() + 8) ==
         Bytes({10, 50, 90, 255, 20, 60, 100, 255}));
}

void test_metadata(const Scene &scene) {
  const auto xmp = bytes("http://ns.adobe.com/xap/1.0/") + Bytes(1) + bytes("<x/>");
  const auto iptc = bytes("Photoshop 3.0") + Bytes(1) + bytes("8BIM") +
                    number(1028, 2) + Bytes(2) + number(2, 4) + Bytes{28, 2};
  assert(stbi_write_jpg(path("phone.jpg").c_str(), scene.width, scene.height, 3,
                        scene.photo.data(), 90));
  const Bytes jpeg = load(path("phone.jpg"));
  const std::string rotated =
      "Warning: the rotation tag will be dropped, so the image will be on its side";
  for (const bool little : {true, false}) {
    save("phone.jpg", insert(jpeg, 2,
                             segment(0xe1, bytes("Exif") + Bytes(2) + exif(little)) +
                                 segment(0xe1, xmp) + segment(0xed, iptc) +
                                 segment(0xfe, bytes("hi"))));
    for (const char *format : {"png", "jpg", "webp", "bmp"})
      expect(verify(path("phone.jpg"), format),
             {"Metadata: rotation tag, EXIF, GPS position, IPTC, XMP, text and "
              "300 DPI will be dropped",
              rotated, "Alternative: apply the rotation to the pixels first"});
    // EXIF data is a small TIFF file.
    const FileInfo file = read_file_info(save("tags.tif", exif(little)));
    assert(file.orientation == 6 && file.exif && file.gps && file.dpi == 300);
  }
  expect(verify(save_png("tags.png", 1, 1, 3, {1, 2, 3},
                         chunk("eXIf", exif(true)) +
                             chunk("pHYs", number(3780, 4) + number(3780, 4) +
                                               Bytes{1}) +
                             chunk("iTXt", bytes("XML:com.adobe.xmp") + Bytes(5)) +
                             chunk("tEXt", bytes("a") + Bytes(1))),
                "png"),
         {"Metadata: rotation tag, EXIF, GPS position, XMP, text and 96 DPI will be "
          "dropped",
          rotated});
  const auto part = [](const std::string &type, const Bytes &data) {
    return bytes(type) + number(static_cast<std::uint32_t>(data.size()), 4, true) +
           data + Bytes(data.size() % 2);
  };
  const FileInfo webp = read_file_info(
      save("tags.webp", bytes("RIFF") + Bytes(4) + bytes("WEBP") +
                            part("ICCP", srgb_profile) + part("EXIF", exif(true)) +
                            part("XMP ", bytes("<x/>"))));
  assert(webp.profile && webp.srgb && webp.orientation == 6 && webp.xmp);
}

void test_color(const Scene &scene) {
  const Bytes pixels = {200, 30, 10, 0, 90, 255};
  auto report =
      verify(save_png("wide-gamut.png", 2, 1, 3, pixels, iccp(wide_profile)), "png");
  expect(report, {"Color profile: Display P3, will be dropped", "Encoding: lossless",
                  "Warning: the color profile is dropped, but the colors aren't "
                  "converted, so they will look paler"});
  report = verify(save_png("srgb.png", 2, 1, 3, pixels, iccp(srgb_profile)), "png");
  expect(report, {"Color profile: Web, dropped without a visible change"});
  refuse(report, "Warning");
  assert(stbi_write_jpg(path("wide-gamut.jpg").c_str(), 2, 1, 3, pixels.data(), 90));
  const auto half = wide_profile.begin() + 150; // large profiles are split
  save("wide-gamut.jpg",
       insert(load(path("wide-gamut.jpg")), 2,
              segment(0xe2, bytes("ICC_PROFILE") + Bytes{0, 1, 2} +
                                Bytes(wide_profile.begin(), half)) +
                  segment(0xe2, bytes("ICC_PROFILE") + Bytes{0, 2, 2} +
                                    Bytes(half, wide_profile.end()))));
  expect(verify(path("wide-gamut.jpg"), "webp"),
         {"Color profile: Display P3, will be dropped"});

  expect(verify(save("palette.png",
                     png(2, 1, 8, 3, {0, 1, 0}, chunk("PLTE", {1, 2, 3, 40, 50, 60}))),
                "png"),
         {"Color: palette of 2 colors, stored as RGB", "Encoding: lossless"});
  const auto gray = save_png("gray.png", 3, 1, 1, {0, 90, 255});
  for (const auto &format : formats())
    if (format.output)
      verify(gray, format.name);
  expect(verify(gray, "png"), {"Color: grayscale, preserved"});
  expect(verify(gray, "bmp"), {"Color: grayscale, stored as RGB"});
  // Four color channels, without the pixels.
  assert(read_file_info(save("cmyk.jpg", Bytes{0xff, 0xd8} +
                                             segment(0xc0, {8, 0, 1, 0, 1, 4})))
             .cmyk);

  // All kinds of images in all formats.
  save_png("text.png", scene.width, scene.height, 3, scene.text);
  for (const char *input : {"cutout.png", "photo.png", "text.png", "phone.jpg",
                            "frames.gif", "layers.psd", "deep.png", "bright.hdr"})
    for (const auto &format : formats())
      if (format.output)
        verify(path(input), format.name);
}

void test_purposes() {
  auto advice = [](const char *input, const char *format, const char *purpose) {
    PlanOptions options;
    options.purpose = purpose;
    return verify(path(input), format, options);
  };
  expect(advice("text.png", "jpg", "web"),
         {"For the web: use .png, because .jpg blurs the edges of text and logos"});
  expect(advice("text.png", "png", "web"), {"For the web: .png fits"});
  expect(advice("photo.png", "webp", "web"), {"For the web: .webp fits"});
  expect(advice("photo.png", "png", "web"),
         {"For the web: .png fits, but photos are much smaller as .webp or .jpg"});
  const auto size = [](const char *format) {
    Image image;
    const auto file = path(std::string("size.") + format);
    assert(image.load(path("photo.png")) && image.convert(file));
    return fs::file_size(file);
  };
  assert(2 * size("webp") < size("png") && 2 * size("jpg") < size("png"));
  expect(advice("photo.png", "tga", "web"),
         {"For the web: use .webp or .jpg, because most browsers don't show .tga"});
  expect(advice("cutout.png", "jpg", "web"),
         {"For the web: use .webp, because .jpg drops the transparency"});
  expect(advice("phone.jpg", "webp", "web"),
         {"For the web: the copy doesn't contain the GPS position"});

  const std::string lossless = supports("tif", true) ? ".png or .tif" : ".png";
  expect(advice("photo.png", "jpg", "edit"),
         {"For editing: use " + lossless +
          ", because every save as .jpg loses more detail"});
  expect(advice("photo.png", "png", "edit"),
         {"For editing: .png fits, saving it again loses nothing"});
  for (const char *input : {"deep.png", "bright.hdr", "layers.psd"})
    refuse(advice(input, "png", "edit"), "For editing: .png fits");
  expect(advice("layers.psd", "png", "archive"),
         {"For archiving: keep the original too, the copy doesn't have the 2 layers "
          "and 1 extra channel or the metadata"});
  expect(advice("photo.png", "png", "archive"),
         {"For archiving: .png fits, every pixel is kept"});
  expect(advice("phone.jpg", "webp", "archive"),
         {"For archiving: use " + lossless + ", because .webp is lossy",
          "For archiving: keep the original too, the copy doesn't have the metadata"});
}

void test_trial() {
  const auto folders = [] {
    return std::count_if(
        fs::directory_iterator(fs::temp_directory_path()), {}, [](const auto &entry) {
          return entry.path().filename().string().rfind("flippr-trial-", 0) == 0;
        });
  };
  const auto before = folders();
  PlanOptions options;
  options.quality = 80;
  options.trial = true;
  const auto report = verify(path("text.png"), "jpg", options);
  assert(folders() == before);
  Image image;
  assert(image.load(path("text.png")));
  const auto line = [&](const std::string &format, int quality) {
    const auto file = path("trial." + format);
    assert(image.convert(file, quality));
    return "  ." + format +
           (lossy(format) ? ", quality " + std::to_string(quality) : std::string()) +
           ": " + std::to_string(fs::file_size(file)) + " bytes, ";
  };
  for (const int quality : {80, 95, 75, 50})
    check(has(report, line("jpg", quality) + "all pixels "), "the size", report);
  check(has(report, line("webp", 80)), "WebP", report);
  expect(report, {line("png", 80) + "exact"});
  check(report.find(", text and edges ") != std::string::npos, "edges", report);
  // Other outputs must not lose transparency that the requested one keeps.
  const auto kept = verify(path("cutout.png"), "png", options);
  check(has(kept, "  .webp, quality 80: "), "WebP", kept);
  refuse(kept, "  .jpg");
  options.quality = 75;
  const auto same = verify(path("text.png"), "jpg", options);
  const std::string requested = "\n  .jpg, quality 75: ";
  check(same.find(requested) == same.rfind(requested), "quality 75 once", same);
}

// Damaged files must not make the reader crash or hang.
void test_damaged_files() {
  for (const char *name : {"phone.jpg", "wide-gamut.jpg", "tags.png", "wide-gamut.png",
                           "frames.png", "frames.gif", "layers.psd", "tags.webp",
                           "tags.tif"}) {
    Bytes file = load(path(name));
    file.resize(std::min<std::size_t>(file.size(), 1000));
    for (std::size_t i = 0; i < file.size(); i += 3) {
      read_file_info(save("cut", Bytes(file.begin(), file.begin() + i)));
      Bytes changed = file;
      changed[i] = 255;
      read_file_info(save("changed", changed));
    }
  }
}
}

int main() {
  fs::create_directories(directory);
  const Scene scene;
  test_transparency(scene);
  test_sizes();
  test_geometry(scene);
  test_precision();
  test_hdr();
  test_structure();
  test_metadata(scene);
  test_color(scene);
  test_purposes();
  test_trial();
  test_damaged_files();
  fs::remove_all(directory);
}
