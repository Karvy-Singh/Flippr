#include "file_info.h"
#include "stb_image.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <memory>
#include <vector>

namespace {
// Part of a file. Reading past its end gives zeros, so damaged files are safe.
struct Bytes {
  const std::uint8_t *data = nullptr;
  std::size_t size = 0;

  std::uint32_t number(std::size_t at, int length, bool little = false) const {
    std::uint32_t value = 0;
    for (int i = 0; i < length; ++i) {
      const std::size_t index = at + (little ? length - 1 - i : i);
      value = value << 8 | (index < size ? data[index] : 0u);
    }
    return value;
  }

  Bytes part(std::size_t at, std::size_t length) const {
    at = std::min(at, size);
    return {data + at, std::min(length, size - at)};
  }
  Bytes from(std::size_t at) const { return part(at, size); }

  // The text may contain zero bytes.
  template <std::size_t length>
  bool starts(const char (&text)[length]) const {
    return size >= length - 1 && std::memcmp(data, text, length - 1) == 0;
  }

  std::string text() const { // up to the first zero byte
    const auto *end = std::find(data, data + size, std::uint8_t{0});
    return {data, end};
  }
};

struct Point {
  double x, y;
};

double area(const Point &a, const Point &b, const Point &c) {
  return std::abs((b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y)) / 2;
}

void read_profile(Bytes icc, FileInfo &info) {
  info.profile = true;
  Point primaries[3] = {};
  for (std::uint32_t i = 0; i < std::min(icc.number(128, 4), 100u); ++i) {
    const std::size_t entry = 132 + 12 * i;
    const Bytes tag = icc.part(entry, 4);
    const Bytes value = icc.part(icc.number(entry + 4, 4), icc.number(entry + 8, 4));
    if (tag.starts("desc") && value.starts("desc")) {
      info.profile_name = value.part(12, value.number(8, 4)).text();
    } else if (tag.starts("desc") && value.starts("mluc")) {
      // UTF-16 text. Profile names are plain ASCII in practice.
      const Bytes name = value.part(value.number(24, 4), value.number(20, 4));
      info.profile_name.clear();
      for (std::size_t at = 1; at < name.size; at += 2)
        info.profile_name += static_cast<char>(name.data[at]);
    }
    const char *colors = "rgb";
    for (int color = 0; color < 3; ++color) {
      if (tag.size < 4 || tag.data[0] != colors[color] ||
          !tag.from(1).starts("XYZ"))
        continue;
      auto coordinate = [&](int axis) {
        return static_cast<std::int32_t>(value.number(8 + 4 * axis, 4)) / 65536.0;
      };
      const double x = coordinate(0), y = coordinate(1), sum = x + y + coordinate(2);
      if (sum > 0)
        primaries[color] = {x / sum, y / sum};
    }
  }
  info.profile_name.erase(
      std::remove_if(info.profile_name.begin(), info.profile_name.end(),
                     [](unsigned char c) { return c < ' ' || c > '~'; }),
      info.profile_name.end());

  // The primaries of sRGB, adapted to the white point that profiles use.
  const Point srgb[] = {{0.6484, 0.3309}, {0.3211, 0.5979}, {0.1559, 0.0660}};
  const double size = area(primaries[0], primaries[1], primaries[2]);
  bool same = size > 0;
  for (int i = 0; i < 3; ++i)
    same = same && std::abs(primaries[i].x - srgb[i].x) < 0.005 &&
           std::abs(primaries[i].y - srgb[i].y) < 0.005;
  const auto named = [&](const char *text) {
    return info.profile_name.find(text) != std::string::npos;
  };
  info.srgb = (same || (size == 0 && named("sRGB"))) && !named("inear");
  info.wide_gamut = size > 1.02 * area(srgb[0], srgb[1], srgb[2]);
}

// EXIF data is a small TIFF file, so this reads the tags of both.
void read_tags(Bytes tiff, FileInfo &info) {
  const bool little = tiff.starts("II");
  if ((!little && !tiff.starts("MM")) || tiff.number(2, 2, little) != 42)
    return;
  double resolution = 0;
  std::uint32_t unit = 2;
  const std::size_t tags = tiff.number(4, 4, little);
  for (std::uint32_t i = 0; i < tiff.number(tags, 2, little); ++i) {
    const std::size_t entry = tags + 2 + 12 * i;
    if (entry + 12 > tiff.size)
      break;
    const auto length = tiff.number(entry + 4, 4, little);
    const auto value = tiff.number(entry + 8, 4, little);
    const auto small = tiff.number(entry + 8, 2, little);
    switch (tiff.number(entry, 2, little)) {
    case 0x0112:
      if (small >= 1 && small <= 8)
        info.orientation = static_cast<int>(small);
      break;
    case 0x011a:
      if (const auto divisor = tiff.number(value + std::size_t{4}, 4, little))
        resolution = static_cast<double>(tiff.number(value, 4, little)) / divisor;
      break;
    case 0x0128:
      unit = small;
      break;
    case 0x8825: // The position needs a latitude, tag 2.
      for (std::uint32_t j = 0; j < std::min(tiff.number(value, 2, little), 64u); ++j)
        info.gps |= tiff.number(value + std::size_t{2} + 12 * j, 2, little) == 2;
      break;
    case 0x02bc:
      info.xmp = true;
      break;
    case 0x83bb:
      info.iptc = true;
      break;
    case 0x8769:
      info.exif = true;
      break;
    case 0x8773:
      read_profile(tiff.part(value, length), info);
      break;
    }
  }
  if (resolution > 0 && (unit == 2 || unit == 3))
    info.dpi = unit == 3 ? resolution * 2.54 : resolution;
}

void read_exif(Bytes exif, FileInfo &info) {
  info.exif = true;
  read_tags(exif.starts("Exif\0\0") ? exif.from(6) : exif, info);
}

// Photoshop's list of image resources, in PSD files and in JPEGs.
void read_resources(Bytes list, FileInfo &info) {
  while (list.starts("8BIM")) {
    const std::size_t name = (list.number(6, 1) + 2) / 2 * 2;
    const std::size_t length = list.number(6 + name, 4);
    const Bytes value = list.part(10 + name, length);
    switch (list.number(4, 2)) {
    case 1005:
      info.dpi = value.number(0, 4) / 65536.0;
      break;
    case 1028:
      info.iptc = value.size > 0;
      break;
    case 1039:
      read_profile(value, info);
      break;
    case 1058:
      read_exif(value, info);
      break;
    case 1060:
      info.xmp = true;
      break;
    }
    list = list.from(10 + name + length + length % 2);
  }
}

void read_png(Bytes file, FileInfo &info) {
  for (Bytes rest = file.from(8); rest.size >= 12;) {
    const std::size_t length = rest.number(0, 4);
    const Bytes type = rest.part(4, 4), data = rest.part(8, length);
    if (type.starts("PLTE") && file.number(25, 1) == 3) {
      info.palette = static_cast<int>(data.size / 3);
    } else if (type.starts("iCCP")) {
      const std::string name = data.text();
      const Bytes packed = data.from(name.size() + 2);
      int size = 0;
      const std::unique_ptr<char, decltype(&stbi_image_free)> icc(
          stbi_zlib_decode_malloc(reinterpret_cast<const char *>(packed.data),
                                  static_cast<int>(packed.size), &size),
          stbi_image_free);
      read_profile({reinterpret_cast<const std::uint8_t *>(icc.get()),
                    icc ? static_cast<std::size_t>(size) : 0},
                   info);
      if (info.profile_name.empty())
        info.profile_name = name;
    } else if (type.starts("eXIf")) {
      read_exif(data, info);
    } else if (type.starts("pHYs") && data.number(8, 1) == 1) {
      info.dpi = data.number(0, 4) * 0.0254;
    } else if (type.starts("tEXt") || type.starts("zTXt") || type.starts("iTXt")) {
      (data.starts("XML:com.adobe.xmp") ? info.xmp : info.text) = true;
    } else if (type.starts("acTL")) {
      info.frames = static_cast<int>(std::min(data.number(0, 4), 1u << 30));
    } else if (type.starts("fcTL")) {
      const auto divisor = data.number(22, 2);
      info.seconds += data.number(20, 2) / (divisor ? divisor : 100.0);
    }
    rest = rest.from(12 + length);
  }
}

void read_jpeg(Bytes file, FileInfo &info) {
  std::vector<std::uint8_t> icc;
  for (Bytes rest = file.from(2); rest.size >= 4 && rest.data[0] == 0xff;) {
    const int marker = rest.data[1];
    if (marker == 0xff) { // padding
      rest = rest.from(1);
      continue;
    }
    if (marker == 0xda || marker == 0xd9) // the pixels, or the end
      break;
    const std::size_t length = rest.number(2, 2);
    const Bytes data = rest.part(4, length < 2 ? 0 : length - 2);
    if (marker == 0xe0 && data.starts("JFIF") && data.number(7, 1)) {
      info.dpi = data.number(8, 2) * (data.number(7, 1) == 2 ? 2.54 : 1);
    } else if (marker == 0xe1 && data.starts("Exif")) {
      read_exif(data, info);
    } else if (marker == 0xe1 && data.starts("http://ns.adobe.com/xap/")) {
      info.xmp = true;
    } else if (marker == 0xe2 && data.starts("ICC_PROFILE")) {
      const Bytes piece = data.from(14); // a large profile has several
      icc.insert(icc.end(), piece.data, piece.data + piece.size);
    } else if (marker == 0xed && data.starts("Photoshop 3.0")) {
      read_resources(data.from(14), info);
    } else if (marker == 0xfe) {
      info.text = true;
    } else if (marker >= 0xc0 && marker <= 0xc2) {
      info.cmyk = data.number(5, 1) == 4;
    }
    rest = rest.from(2 + length);
  }
  if (!icc.empty())
    read_profile({icc.data(), icc.size()}, info);
}

void read_gif(Bytes file, FileInfo &info) {
  auto palette = [&](std::uint32_t flags) -> std::size_t {
    if (!(flags & 0x80))
      return 0;
    const int colors = 2 << (flags & 7);
    info.palette = std::max(info.palette, colors);
    return 3 * colors;
  };
  Bytes rest = file.from(13 + palette(file.number(10, 1)));
  int frames = 0;
  while (rest.size) {
    if (rest.starts("\x2c")) {
      ++frames;
      rest = rest.from(11 + palette(rest.number(9, 1)));
    } else if (rest.starts("\x21")) {
      if (rest.starts("\x21\xf9"))
        info.seconds += rest.number(4, 2, true) / 100.0;
      info.text |= rest.starts("\x21\xfe");
      info.xmp |= rest.starts("\x21\xff\x0bXMP DataXMP");
      info.profile |= rest.starts("\x21\xff\x0bICCRGBG1012");
      rest = rest.from(2);
    } else {
      break;
    }
    while (rest.number(0, 1)) // the data comes in blocks of up to 255 bytes
      rest = rest.from(1 + rest.data[0]);
    rest = rest.from(1);
  }
  info.frames = std::max(frames, 1);
}

void read_webp(Bytes file, FileInfo &info) {
  for (Bytes rest = file.from(12); rest.size >= 8;) {
    const std::size_t length = rest.number(4, 4, true);
    const Bytes data = rest.part(8, length);
    if (rest.starts("ICCP"))
      read_profile(data, info);
    else if (rest.starts("EXIF"))
      read_exif(data, info);
    info.xmp |= rest.starts("XMP ");
    rest = rest.from(8 + length + length % 2);
  }
}

void read_psd(Bytes file, FileInfo &info) {
  info.extra_channels = std::max(static_cast<int>(file.number(12, 2)) - 4, 0);
  Bytes rest = file.from(26);
  rest = rest.from(4 + std::size_t{rest.number(0, 4)}); // color mode data
  const std::size_t resources = rest.number(0, 4);
  read_resources(rest.part(4, resources), info);
  rest = rest.from(4 + resources);
  if (rest.number(4, 4)) // negative if the first channel holds transparency
    info.layers = std::abs(static_cast<std::int16_t>(rest.number(8, 2)));
}

void read_bmp(Bytes file, FileInfo &info) {
  const auto header = file.number(14, 4, true);
  if (header < 40)
    return;
  const auto bits = file.number(28, 2, true);
  const auto colors = file.number(46, 4, true);
  if (bits <= 8)
    info.palette = colors && colors <= 256 ? static_cast<int>(colors) : 1 << bits;
  info.dpi = file.number(38, 4, true) * 0.0254;
  if (header >= 124 && file.from(70).starts("DEBM"))
    read_profile(file.part(14 + std::size_t{file.number(126, 4, true)},
                           file.number(130, 4, true)),
                 info);
}

bool needs_sixteen_bits(const std::string &path) {
  if (!stbi_is_16_bit(path.c_str()))
    return false;
  int width, height, channels;
  const std::unique_ptr<stbi_us, decltype(&stbi_image_free)> pixels(
      stbi_load_16(path.c_str(), &width, &height, &channels, 0), stbi_image_free);
  if (!pixels)
    return false;
  // 8-bit values are stored as two equal bytes.
  return std::any_of(pixels.get(),
                     pixels.get() + std::size_t{1} * width * height * channels,
                     [](stbi_us value) { return value >> 8 != (value & 255); });
}
}

FileInfo read_file_info(const std::string &path) {
  std::ifstream stream(path, std::ios::binary);
  const std::vector<std::uint8_t> bytes{std::istreambuf_iterator<char>(stream), {}};
  const Bytes file{bytes.data(), bytes.size()};
  FileInfo info;
  if (file.starts("\x89PNG\r\n\x1a\n")) {
    info.type = "PNG";
    read_png(file, info);
  } else if (file.starts("\xff\xd8")) {
    info.type = "JPEG";
    read_jpeg(file, info);
  } else if (file.starts("GIF8")) {
    info.type = "GIF";
    read_gif(file, info);
  } else if (file.starts("RIFF") && file.from(8).starts("WEBP")) {
    info.type = "WebP";
    read_webp(file, info);
  } else if (file.starts("8BPS")) {
    info.type = "PSD";
    read_psd(file, info);
  } else if (file.starts("BM")) {
    info.type = "BMP";
    read_bmp(file, info);
  } else if (file.starts("II*\0") || file.starts("MM\0*")) {
    info.type = "TIFF";
    read_tags(file, info);
  }
  info.sixteen_bit = needs_sixteen_bits(path);
  return info;
}
