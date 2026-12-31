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
#include <cmath>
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

Bytes fixed(double value) { // with 16 bits after the point
  return number(static_cast<std::uint32_t>(static_cast<std::int32_t>(value * 65536)), 4);
}

// Tone curves of profiles: a function of some type, or a table.
Bytes function(int type, const std::vector<double> &parameters) {
  Bytes result = bytes("para") + Bytes(4) + number(type, 2) + Bytes(2);
  for (const double parameter : parameters)
    result = result + fixed(parameter);
  return result;
}

double srgb_light(double value) {
  return value <= 0.04045 ? value / 12.92 : std::pow((value + 0.055) / 1.055, 2.4);
}

Bytes srgb_table(int size) {
  Bytes result = bytes("curv") + Bytes(4) + number(size, 4);
  for (int i = 0; i < size; ++i)
    result = result + number(static_cast<std::uint32_t>(
                                 65535 * srgb_light(1.0 * i / (size - 1)) + 0.5),
                             2);
  return result;
}

const Bytes srgb_curve =
    function(3, {2.4, 1 / 1.055, 0.055 / 1.055, 1 / 12.92, 0.04045});

Bytes profile(const std::string &name, const std::vector<double> &primaries,
              const Bytes &curve = srgb_curve, const std::string &extra = "cprt") {
  Bytes tags = number(8, 4), values;
  auto tag = [&](const std::string &type, const Bytes &value) {
    tags = tags + bytes(type) +
           number(static_cast<std::uint32_t>(128 + 100 + values.size()), 4) +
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
      value = value + fixed(primaries[i]);
    tag(std::string(1, "rgb"[color]) + "XYZ", value);
    tag(std::string(1, "rgb"[color]) + "TRC", curve);
  }
  tag(extra, bytes("text") + Bytes(8));
  return Bytes(16) + bytes("RGB XYZ ") + Bytes(104) + tags + values;
}

Bytes gray_profile(const Bytes &curve) {
  return Bytes(16) + bytes("GRAYXYZ ") + Bytes(104) + number(1, 4) + bytes("kTRC") +
         number(144, 4) + number(static_cast<std::uint32_t>(curve.size()), 4) + curve;
}

Bytes iccp(const Bytes &icc) {
  return chunk("iCCP", bytes("icc") + Bytes(2) + uncompressed_zlib(icc));
}

const Bytes wide_profile =
    profile("Display P3", {0.51512, 0.2412, -0.00105, 0.29198, 0.69225, 0.04189,
                           0.1571, 0.06657, 0.78407});
const std::vector<double> srgb_primaries = {
    0.43607, 0.22249, 0.01392, 0.38515, 0.71687, 0.09708, 0.14307, 0.06061, 0.7141};
const Bytes srgb_profile = profile("Web", srgb_primaries);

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

// The number that comes after a text, or -1.
double number_after(const std::string &report, const std::string &text) {
  const auto start = report.find(text);
  return start == std::string::npos ? -1 : std::atof(&report[start + text.size()]);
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
  const bool range =
      has(report, "HDR: preserved\n") || has(report, "HDR: range preserved\n");
  check(range == copy.isHdr() || !image.isHdr(), "whether the copy is HDR", report);
  const Bytes before = rgba(image), after = rgba(copy);
  if (has(report, "Encoding: lossless\n"))
    check(before == after, "the same pixels", report);
  if (has(report, "Transparency: will be lost"))
    check(image.isTransparent() && !copy.isTransparent(), "transparency", report);
  else
    check(largest_difference(before, after, true) == 0, "the same alpha", report);
  const bool resized = options.width || options.height;
  if (has(report, "HDR: preserved\n") && !resized)
    check(hdr_values(input) == hdr_values(output), "the same HDR values", report);
  if (has(report, "Color: grayscale"))
    check(has(report, "Color: grayscale, preserved") == (copy.channels() < 3),
          "how grayscale is stored", report);
  const FileInfo file = read_file_info(output);
  check(!file.profile && file.color_chunks.empty() && !file.exif && !file.gps &&
            !file.iptc && !file.xmp && !file.text && !file.other && !file.dpi &&
            file.orientation == 1 && file.frames == 1,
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
    if (has(report, start + "the full range") && !resized)
      check(hdr_values(input) == hdr_values(kept), "the same HDR values", report);
  }
  // The other sizes it suggests have to work too.
  for (const char *side : {"width", "height"}) {
    PlanOptions alone;
    alone.quality = options.quality;
    const int length = side == std::string("width") ? options.width : options.height;
    (side == std::string("width") ? alone.width : alone.height) = length;
    const std::string start = "Alternative: --" + std::string(side) + ' ' +
                              std::to_string(length) + " alone keeps the proportions (";
    const auto found = report.find('\n' + start);
    if (found == std::string::npos)
      continue;
    const auto size_start = found + 1 + start.size();
    const auto suggested =
        report.substr(size_start, report.find(')', size_start) - size_start);
    std::ostringstream again;
    assert(planned.load(input));
    check(plan(again, planned, input, output, alone) == 0 &&
              again.str().find(" -> " + suggested + '\n') != std::string::npos,
          "that --" + std::string(side) + " alone works", report);
  }
  // Trial encodes that are called exact have to be, in every respect.
  for (const auto &other : formats()) {
    const auto line = report.find("\n  ." + other.name + ": ");
    if (line == std::string::npos ||
        report.compare(report.find('\n', line + 1) - 7, 7, ", exact") != 0)
      continue;
    const std::string kept = path("exact." + other.name);
    assert(image.convert(kept, options.quality, options.hdr) && copy.load(kept));
    check(before == rgba(copy) && copy.isHdr() == image.isHdr() &&
              read_file_info(input).frames == 1,
          '.' + other.name + " to be exact", report);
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
  // Sizes without any pixels are no alternative.
  options.width = 10;
  options.height = 5;
  report = verify(save_png("strip.png", 100, 1, 3, Bytes(300, 90)), "png", options);
  expect(report, {"Warning: 10x5 stretches the image from 100:1 to 2:1",
                  "Alternative: --height 5 alone keeps the proportions (500x5)"});
  refuse(report, "Alternative: --width");
  // And neither are sizes that the format can't store, like 100000x50 as .jpg.
  options.width = 100;
  options.height = 50;
  const auto strip = save_png("strip.png", 2000, 1, 3, Bytes(6000, 90));
  refuse(verify(strip, "jpg", options), "Alternative: --height");
  expect(verify(strip, "png", options),
         {"Alternative: --height 50 alone keeps the proportions (100000x50)"});

  options.width = 1;
  expect(verify(strip, "png", options),
         {"Scale: less than 0.1% of the width and 5000% of the height, nothing is "
          "cropped"});

  options.height = 0;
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
  // Black and white have exact values in .hdr files.
  refuse(verify(save_png("two.png", 2, 1, 3, {0, 0, 0, 255, 255, 255}), "hdr"),
         "Warning");
  PlanOptions options;
  options.purpose = "archive";
  expect(verify(path("photo.png"), "hdr", options),
         {"For archiving: keep the original too, the copy doesn't have the exact pixel "
          "values"});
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
  // Blended values don't fit into the 8-bit numbers of .hdr files.
  options = {};
  options.width = 7;
  options.filter = ResizeFilter::Bilinear;
  expect(verify(path("bright.hdr"), "hdr", options),
         {"Precision: 32-bit HDR, rounded for .hdr", "HDR: range preserved"});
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
  assert(webp.profile && webp.shift == ColorShift::None && webp.orientation == 6 &&
         webp.xmp && !webp.other);

  // Data that Flippr doesn't know must not get lost without a word.
  assert(read_file_info(save("other.webp", bytes("RIFF") + Bytes(4) + bytes("WEBP") +
                                               part("VP8L", Bytes(4)) +
                                               part("abcd", Bytes(3))))
             .other);
  PlanOptions options;
  options.purpose = "archive";
  auto report = verify(save_png("other.png", 1, 1, 3, {1, 2, 3},
                                chunk("tIME", {7, 234, 12, 31, 23, 59, 59})),
                       "png", options);
  expect(report, {"Metadata: other PNG data will be dropped",
                  "For archiving: keep the original too, the copy doesn't have the "
                  "metadata"});
  for (const bool known : {true, false}) {
    save("other.jpg", insert(jpeg, 2, segment(known ? 0xee : 0xec, bytes("Adobe"))));
    expect(verify(path("other.jpg"), "png"),
           {known ? "Metadata: none found" : "Metadata: other JPEG data will be dropped"});
    const auto loop = Bytes{0x21, 0xff, 11} + bytes(known ? "NETSCAPE2.0" : "SOMETHING12") +
                      Bytes{3, 1, 0, 0, 0};
    assert(read_file_info(save("other.gif", insert(gif(), 19, loop))).other == !known);
    // A TIFF file with one tag: the compression, or a description.
    const FileInfo tiff = read_file_info(save(
        "other.tif", bytes("II") + number(42, 2, true) + number(8, 4, true) +
                         number(1, 2, true) + number(known ? 0x103 : 0x10e, 2, true) +
                         number(2, 2, true) + number(1, 4, true) + Bytes(8)));
    assert(tiff.other == !known);
  }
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

  // The right primaries aren't enough, the tone curve has to fit too.
  auto dropped = [&](const Bytes &icc) {
    const auto text = verify(save_png("curve.png", 2, 1, 3, pixels, iccp(icc)), "png");
    const std::string start = "aren't converted, so they ";
    const auto found = text.find(start);
    check((found == std::string::npos) ==
              (text.find("dropped without a visible change") != std::string::npos),
          "a warning or no visible change", text);
    return found == std::string::npos
               ? "nothing"
               : text.substr(found + start.size(), text.find('\n', found) - found -
                                                       start.size());
  };
  const auto web = [](const Bytes &curve, const char *extra = "cprt") {
    return profile("sRGB", srgb_primaries, curve, extra);
  };
  const Bytes linear = bytes("curv") + Bytes(8);
  const auto power = [](double gamma) {
    return bytes("curv") + Bytes(4) + number(1, 4) +
           number(static_cast<std::uint32_t>(gamma * 256), 2);
  };
  assert(dropped(web(srgb_curve)) == "nothing");
  assert(dropped(web(srgb_table(64))) == "nothing");
  assert(dropped(web(function(4, {2.4, 1 / 1.055, 0.055 / 1.055, 1 / 12.92, 0.04045, 0,
                                  0}))) == "nothing");
  assert(dropped(web(linear)) == "will look darker");
  assert(dropped(web(power(1.8))) == "will look darker");
  assert(dropped(web(function(0, {1.8}))) == "will look darker");
  assert(dropped(web(function(1, {1.8, 1, 0}))) == "will look darker");
  assert(dropped(web(function(2, {2.4, 1, 0, 0.2}))) == "will look darker");
  assert(dropped(web(power(3))) == "will look brighter");
  assert(dropped(web(power(2.2))) == "can look different"); // only in dark areas
  assert(dropped(web(srgb_curve, "A2B0")) == "can look different");
  assert(dropped(web({})) == "can look different");
  assert(dropped(gray_profile(srgb_curve)) == "nothing");
  assert(dropped(gray_profile(linear)) == "will look darker");

  // PNG files can also describe their colors without a profile.
  auto color_data = [&](const Bytes &chunks, const char *format = "png") {
    PlanOptions options;
    options.purpose = "archive";
    return verify(save_png("chunks.png", 2, 1, 3, pixels, chunks), format, options);
  };
  const auto gamma = [](int value) { return chunk("gAMA", number(value, 4)); };
  const auto corners = [](const std::vector<int> &values) {
    Bytes data;
    for (const int value : values)
      data = data + number(value, 4);
    return chunk("cHRM", data);
  };
  const Bytes cicp = chunk("cICP", {9, 16, 0, 1}), intent = chunk("sRGB", {0});
  const std::string warning = "Warning: the PNG color data is dropped, but the colors "
                              "aren't converted, so they ";
  expect(color_data(gamma(100000)),
         {"PNG color data: gAMA 1 will be dropped", warning + "will look darker",
          "For archiving: keep the original, the copy doesn't have the PNG color data"});
  expect(color_data(gamma(35000)), {warning + "will look brighter"});
  for (const Bytes &chunks :
       {gamma(45455), intent + gamma(100000), gamma(100000) + intent,
        corners({31270, 32900, 64000, 33000, 30000, 60000, 15000, 6000}),
        chunk("cICP", {1, 13, 0, 1}) + gamma(100000)}) {
    report = color_data(chunks);
    expect(report, {"For archiving: keep the original too, the copy doesn't have the "
                    "PNG color data"});
    refuse(report, "Warning");
  }
  for (const Bytes &chunks :
       {corners({31270, 32900, 68000, 32000, 26500, 69000, 15000, 6000}), cicp,
        cicp + intent, intent + cicp})
    expect(color_data(chunks), {warning + "can look different"});
  refuse(verify(save_png("chunks.png", 2, 1, 1, {90, 200},
                         corners({31270, 32900, 68000, 32000, 26500, 69000, 15000, 6000})),
                "png"),
         "Warning"); // grayscale has no primaries
  // A profile is more important than gAMA.
  report = color_data(iccp(srgb_profile) + gamma(100000));
  expect(report, {"For archiving: keep the original too, the copy doesn't have the color "
                  "profile or the PNG color data"});
  refuse(report, "Warning");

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
  // Four color channels, without the pixels. Their profile isn't a second problem,
  // because the colors are converted.
  const auto cmyk = save("cmyk.jpg", Bytes{0xff, 0xd8} +
                                         segment(0xe2, bytes("ICC_PROFILE") +
                                                           Bytes{0, 1, 1} + wide_profile) +
                                         segment(0xc0, {8, 0, 1, 0, 1, 4}));
  Image image;
  assert(image.load(path("wide-gamut.png")));
  std::ostringstream out;
  assert(plan(out, image, cmyk, path("copy.png"), {}) == 0);
  expect(out.str(), {"Color: CMYK, converted to RGB",
                     "Color profile: Display P3, will be dropped"});
  refuse(out.str(), "Warning: the color profile");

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
         {"For the web: .png fits, but photos are usually much smaller as .webp or "
          ".jpg"});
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
  for (const char *input : {"deep.png", "bright.hdr", "layers.psd", "wide-gamut.png"})
    refuse(advice(input, "png", "edit"), "For editing: .png fits");
  expect(advice("deep.png", "png", "edit"),
         {"For editing: work with the original, because no output keeps the 16-bit "
          "precision"});
  // No output keeps the animation, so no other format helps.
  for (const char *format : {"png", "jpg", "webp"}) {
    expect(advice("frames.gif", format, "edit"),
           {"For editing: work with the original, because no output keeps the "
            "animation"});
    expect(advice("frames.gif", format, "archive"),
           {"For archiving: keep the original, the copy doesn't have the animation"});
    expect(advice("frames.gif", format, "web"),
           {"For the web: use the original, because the copy isn't animated"});
  }
  expect(advice("layers.psd", "png", "archive"),
         {"For archiving: keep the original, the copy doesn't have the 2 layers and 1 "
          "extra channel or the metadata"});
  expect(advice("bright.hdr", "hdr", "archive"),
         {"For archiving: .hdr keeps every pixel, but the metadata wasn't checked"});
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

void test_trial_losses() {
  auto lines = [](const char *input, const char *format, PlanOptions options = {}) {
    options.trial = true;
    const auto report = verify(path(input), format, options);
    return report.substr(report.find("Trial encodes"));
  };
  auto ends = [](const std::string &report, const std::string &format,
                 const std::string &text) {
    const auto start = report.find("\n  ." + format);
    const auto line = report.substr(start + 1, report.find('\n', start + 1) - start);
    check(start != std::string::npos && line.size() > text.size() &&
              line.compare(line.size() - text.size() - 1, text.size(), text) == 0,
          '.' + format + " with \"" + text + '"', report);
  };
  // The colors stay the same, but something else is gone.
  auto report = lines("gray-alpha.png", "bmp");
  ends(report, "bmp", ", all pixels 0.0 / 0, transparency lost");
  ends(report, "png", ", exact");
  report = lines("dim.hdr", "png");
  ends(report, "png", ", all pixels 0.0 / 0, HDR range lost");
  ends(lines("dim.hdr", "hdr"), "hdr", ", exact");
  PlanOptions options;
  options.width = 7;
  options.filter = ResizeFilter::Bilinear;
  report = lines("bright.hdr", "hdr", options);
  ends(report, "hdr", ", values rounded");
  check(report.find(", after resizing):") != std::string::npos, "resizing", report);
  ends(lines("photo.png", "hdr"), "hdr", ", values rounded");
  report = lines("frames.gif", "png");
  ends(report, "png", ", all pixels 0.0 / 0");
  check(report.find(" bytes, no output keeps the animation\n") != std::string::npos,
        "the animation", report);
  ends(lines("deep.png", "png"), "png", " bytes, all pixels 0.0 / 0");
}

// With trial encodes, the advice for the web has to match their sizes.
void test_measured_web_advice(const Scene &scene) {
  const auto size = [](const char *input, const std::string &format) {
    Image image;
    const auto file = path("web." + format);
    assert(image.load(path(input)) && image.convert(file));
    return static_cast<double>(fs::file_size(file));
  };
  const auto advice = [](const char *input, const char *format) {
    PlanOptions options;
    options.purpose = "web";
    options.trial = true;
    return verify(path(input), format, options);
  };
  const auto close = [](double percent, double small, double large) {
    return std::abs(percent - 100 * (large - small) / large) <= 0.5;
  };
  // Photos: the smallest one, whichever it is.
  const double webp = size("photo.png", "webp"), jpg = size("photo.png", "jpg");
  const std::string best = webp < jpg ? "webp" : "jpg", other = webp < jpg ? "jpg" : "webp";
  auto report = advice("photo.png", "png");
  check(close(number_after(report, "For the web: .png fits, but ." + best + " is "),
              std::min(webp, jpg), size("photo.png", "png")),
        "how much smaller ." + best + " is", report);
  report = advice("photo.png", other.c_str());
  check(close(number_after(report, "For the web: ." + other + " fits, but ." + best +
                                       " is "),
              std::min(webp, jpg), std::max(webp, jpg)),
        "how much smaller ." + best + " is", report);
  expect(advice("photo.png", best.c_str()),
         {"For the web: ." + best + " fits and is the smallest format of the trial"});
  report = advice("photo.png", "bmp");
  check(number_after(report, "For the web: use ." + best + " (") == std::min(webp, jpg),
        "the size of ." + best, report);
  // Text: only .png keeps the edges, even if something else is smaller.
  report = advice("text.png", "jpg");
  check(number_after(report, "For the web: use .png (") == size("text.png", "png"),
        "the size of .png", report);
  // The left half is text and the right half a photo, so .png gets large.
  Bytes mixed = scene.photo;
  for (std::size_t i = 0; i < mixed.size(); ++i)
    if (i / 3 % scene.width < 90)
      mixed[i] = scene.text[i];
  save_png("mixed.png", scene.width, scene.height, 3, mixed);
  const double exact = size("mixed.png", "png");
  const double lossy_webp = size("mixed.png", "webp"), lossy_jpg = size("mixed.png", "jpg");
  assert(std::max(lossy_webp, lossy_jpg) < exact);
  report = advice("mixed.png", "jpg");
  check(number_after(report, "For the web: use .png (") == exact &&
            close(number_after(report, lossy_webp < lossy_jpg ? "For the web: .webp is "
                                                              : "For the web: .jpg is "),
                  std::min(lossy_webp, lossy_jpg), exact),
        "the size of .png, and of what is smaller", report);
  // .tga files can be the smallest, but not for the web.
  report = advice("two.png", "tga");
  check(size("two.png", "tga") < size("two.png", "png") &&
            !has(report, "For the web: use .tga"),
        "a format for the web", report);
  // The original can be better than every copy.
  const auto photo = path("photo.png");
  Image image;
  assert(image.load(photo) && image.convert(path("small.jpg"), 40));
  report = advice("small.jpg", "webp");
  check(number_after(report, "For the web: the original is smaller than .webp, with ") ==
            static_cast<double>(fs::file_size(path("small.jpg"))),
        "the size of the original", report);
  refuse(advice("photo.png", best.c_str()), "For the web: the original");
  // An output that can't be written doesn't fit. WebP has no quality 0.
  PlanOptions impossible;
  impossible.quality = 0;
  impossible.purpose = "web";
  impossible.trial = true;
  std::ostringstream out;
  plan(out, image, photo, path("copy.webp"), impossible);
  check(has(out.str(), "  .webp, quality 0: failed\n") &&
            has(out.str(), "For the web: use .jpg (") &&
            out.str().find("because .webp failed in the trial\n") != std::string::npos,
        "another format", out.str());
  // HDR files are for other programs, so the formats for the web are tried too.
  report = advice("bright.hdr", "hdr");
  check(has(report, "For the web: use .") && has(report, "  .png: "), ".png", report);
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
  test_trial_losses();
  test_measured_web_advice(scene);
  test_damaged_files();
  fs::remove_all(directory);
}
