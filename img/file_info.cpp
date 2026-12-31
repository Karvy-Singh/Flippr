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
#include <sstream>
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

using Primaries = double[3][3]; // red, green and blue as XYZ

// How many colors they can mix: the area of their triangle in the xy diagram.
double gamut(const Primaries &colors) {
  double x[3], y[3];
  for (int i = 0; i < 3; ++i) {
    const double sum = colors[i][0] + colors[i][1] + colors[i][2];
    if (!(sum > 0))
      return 0;
    x[i] = colors[i][0] / sum;
    y[i] = colors[i][1] / sum;
  }
  return std::abs((x[1] - x[0]) * (y[2] - y[0]) - (x[2] - x[0]) * (y[1] - y[0])) / 2;
}

// What a tone curve of a profile makes of a value, both from 0 to 1.
double light(Bytes curve, double value) {
  if (curve.starts("para")) {
    auto parameter = [&curve](int i) {
      return static_cast<std::int32_t>(curve.number(12 + 4 * i, 4)) / 65536.0;
    };
    // (a * value + b) ^ power + e, but c * value + f below d
    double a = 1, b = 0, c = 0, d = 0, e = 0, f = 0;
    const auto type = curve.number(8, 2);
    if (type >= 1) {
      a = parameter(1);
      b = parameter(2);
      d = -b / a;
    }
    if (type == 2)
      e = f = parameter(3);
    if (type >= 3) {
      c = parameter(3);
      d = parameter(4);
    }
    if (type >= 4) {
      e = parameter(5);
      f = parameter(6);
    }
    return value < d ? c * value + f : std::pow(a * value + b, parameter(0)) + e;
  }
  const std::size_t count = curve.number(8, 4); // a table, or only the power
  if (count == 0)
    return value;
  if (count == 1)
    return std::pow(value, curve.number(12, 2) / 256.0);
  const double position = value * (count - 1);
  const auto index = static_cast<std::size_t>(position);
  const double first = curve.number(12 + 2 * index, 2);
  const double second = curve.number(12 + 2 * std::min(index + 1, count - 1), 2);
  return (first + (position - index) * (second - first)) / 65535;
}

// The 8-bit sRGB value that is as bright.
double srgb_value(double light) {
  light = std::min(std::max(light, 0.0), 1.0);
  return 255 * (light <= 0.0031308 ? 12.92 * light
                                   : 1.055 * std::pow(light, 1 / 2.4) - 0.055);
}

// Compares the profile with sRGB, because files without one are shown like that.
ColorShift compare(const Primaries &colors, const Bytes (&curves)[3], bool gray) {
  for (const auto &curve : curves)
    if (!curve.starts("curv") && !curve.starts("para"))
      return ColorShift::Unknown;
  // Adapted to the white point of profiles.
  const Primaries srgb = {
      {0.4361, 0.2225, 0.0139}, {0.3851, 0.7169, 0.0971}, {0.1431, 0.0606, 0.7141}};
  bool same = true;
  double middle = 0; // how much brighter the profile makes the middle tones
  for (int i = 0; i < 3; ++i) {
    for (int axis = 0; axis < 3; ++axis)
      same = same && (gray || std::abs(colors[i][axis] - srgb[i][axis]) < 0.003);
    for (int value = 0; value < 256; ++value)
      same = same && std::abs(srgb_value(light(curves[i], value / 255.0)) - value) < 1;
    middle += (srgb_value(light(curves[i], 0.5)) - 127.5) / 3;
  }
  if (same)
    return ColorShift::None;
  if (middle > 5)
    return ColorShift::Darker;
  if (middle < -5)
    return ColorShift::Brighter;
  return gamut(colors) > 1.02 * gamut(srgb) ? ColorShift::Paler : ColorShift::Unknown;
}

void read_profile(Bytes icc, FileInfo &info) {
  info.profile = true;
  const bool gray = icc.from(16).starts("GRAYXYZ ");
  Primaries primaries = {};
  Bytes curves[3];
  bool tables = false; // they replace the primaries and curves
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
    tables |= tag.starts("A2B") || tag.starts("D2B");
    for (int color = 0; color < 3; ++color) {
      if (gray && tag.starts("kTRC"))
        curves[color] = value;
      if (tag.size < 4 || tag.data[0] != "rgb"[color])
        continue;
      if (tag.from(1).starts("TRC"))
        curves[color] = value;
      if (tag.from(1).starts("XYZ"))
        for (int axis = 0; axis < 3; ++axis)
          primaries[color][axis] =
              static_cast<std::int32_t>(value.number(8 + 4 * axis, 4)) / 65536.0;
    }
  }
  info.shift = tables ? ColorShift::Unknown : compare(primaries, curves, gray);
  info.profile_name.erase(
      std::remove_if(info.profile_name.begin(), info.profile_name.end(),
                     [](unsigned char c) { return c < ' ' || c > '~'; }),
      info.profile_name.end());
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
    const auto tag = tiff.number(entry, 2, little);
    switch (tag) {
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
    default: // descriptions, authors, dates, color data and private tags
      info.other |= info.type == "TIFF" &&
                    ((tag >= 0x010d && tag <= 0x0110) || tag == 0x011d ||
                     tag == 0x012d || (tag >= 0x0131 && tag <= 0x013f && tag != 0x013d) ||
                     tag >= 0x8000);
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
    default:
      info.other = true;
    }
    list = list.from(10 + name + length + length % 2);
  }
}

void read_png(Bytes file, FileInfo &info) {
  bool srgb = false, cicp = false;
  ColorShift gamma = ColorShift::None, primaries = ColorShift::None;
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
    } else if (type.starts("cICP")) {
      cicp = true;
      srgb = data.number(0, 2) == 0x010d; // BT.709 primaries with the sRGB curve
      info.color_chunks.push_back("cICP");
    } else if (type.starts("sRGB")) {
      srgb |= !cicp;
      info.color_chunks.push_back("sRGB");
    } else if (type.starts("gAMA")) {
      const auto value = data.number(0, 4); // 45455 is meant for sRGB screens
      if (value > 45455 * 1.05)
        gamma = ColorShift::Darker;
      else if (value && value < 45455 * 0.95)
        gamma = ColorShift::Brighter;
      std::ostringstream text;
      text << "gAMA " << value / 100000.0;
      info.color_chunks.push_back(text.str());
    } else if (type.starts("cHRM")) {
      // White, red, green and blue as x and y.
      const int expected[] = {31270, 32900, 64000, 33000, 30000, 60000, 15000, 6000};
      for (int i = 0; i < 8; ++i)
        if (file.number(25, 1) & 2 && // not for grayscale
            std::abs(data.number(4 * i, 4) - 1.0 * expected[i]) > 500)
          primaries = ColorShift::Unknown;
      info.color_chunks.push_back("cHRM");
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
    } else if (type.data[0] & 0x20 && !type.starts("tRNS") && !type.starts("fdAT")) {
      info.other = true; // optional chunks start with a lower case letter
    }
    rest = rest.from(12 + length);
  }
  // Viewers use cICP, or else the profile, sRGB, or gAMA with cHRM.
  if (cicp)
    info.shift = srgb ? ColorShift::None : ColorShift::Unknown;
  else if (!info.profile && !srgb)
    info.shift = gamma == ColorShift::None ? primaries : gamma;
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
    } else if (marker > 0xe0 && marker <= 0xef && marker != 0xee) {
      info.other = true; // 0xee only says how the colors are stored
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
      info.other |= rest.starts("\x21\x01");
      if (rest.starts("\x21\xff")) {
        const Bytes name = rest.from(3);
        if (name.starts("XMP DataXMP")) {
          info.xmp = true;
        } else if (name.starts("ICCRGBG1012")) {
          info.profile = true;
          info.shift = ColorShift::Unknown;
        } else if (!name.starts("NETSCAPE2.0") && !name.starts("ANIMEXTS1.0")) {
          info.other = true; // those two only say how often it repeats
        }
      }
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
    else if (rest.starts("XMP "))
      info.xmp = true;
    else if (!rest.starts("VP8") && !rest.starts("ALPH"))
      info.other = true;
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
  info.bytes = bytes.size();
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
