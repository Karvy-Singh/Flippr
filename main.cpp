#include "history.h"
#include "img/img.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <sstream>
#include <string>

namespace {
struct Format {
  const char *name;
  bool input;
  bool output;
};

constexpr Format formats[] = {
    {"bmp", true, true},   {"dib", true, false},
    {"gif", true, false},  {"hdr", true, true},
    {"jpeg", true, true},  {"jpg", true, true},
    {"jpe", true, false},  {"pgm", true, false},
    {"pic", true, false},  {"png", true, true},
    {"ppm", true, false},  {"psd", true, false},
    {"tga", true, true},   {"webp", true, true},
#ifdef FLIPPR_HAS_TIFF
    {"tif", true, true},   {"tiff", true, true},
#endif
};

bool supports(const std::string &name, bool output) {
  for (const auto &format : formats)
    if (name == format.name)
      return output ? format.output : format.input;
  return false;
}

void print_formats(bool output) {
  bool first = true;
  for (const auto &format : formats) {
    if ((output && !format.output) || (!output && !format.input))
      continue;
    if (!first)
      std::cout << ' ';
    std::cout << format.name;
    first = false;
  }
  std::cout << '\n';
}

std::string extension(const std::string &path) {
  std::string result = std::filesystem::path(path).extension().string();
  if (!result.empty())
    result.erase(result.begin());
  std::transform(result.begin(), result.end(), result.begin(),
                 [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return result;
}

void usage() {
  std::cout << "Usage: flippr convert <input> <output> [--quality 1-100] "
               "[--force] [HDR options]\n"
               "       flippr <input> <output> [HDR options]\n"
               "       flippr resize <input> <output> [--width <px>] "
               "[--height <px>]\n"
               "                     [--filter nearest|bilinear] "
               "[--quality 1-100] [--force]\n"
               "       flippr inspect <input>\n"
               "       flippr plan <input> <output> [HDR options]\n"
               "       flippr history <output>\n"
               "       flippr undo <output> [--force]\n"
               "       flippr --list-formats\n"
               "HDR to 8-bit: --exposure <EV> --tone-map clamp|reinhard "
               "(defaults: 0, clamp)\n";
}

bool parse_exposure(const std::string &text, double &value) {
  if (text.find_first_not_of("0123456789+-.eE") != std::string::npos)
    return false;
  std::istringstream input(text);
  return (input >> value) && input.eof() && std::isfinite(value) &&
         std::abs(value) <= 128;
}

bool lossy(const std::string &format) {
  return format == "jpg" || format == "jpeg" || format == "webp";
}

// BMP and TIFF only keep the alpha channel of colour images.
bool keeps_alpha(const std::string &format, int channels) {
  if (format == "bmp" || format == "tif" || format == "tiff")
    return channels == 4;
  return format == "png" || format == "tga" || format == "webp";
}

// The settings that had an effect on the output, for its history.
nlohmann::ordered_json settings(const Image &image, const std::string &format,
                                int quality, HdrOptions hdr = {}) {
  auto result = nlohmann::ordered_json::object();
  if (lossy(format))
    result["quality"] = quality;
  if (image.isHdr() && format != "hdr") {
    result["exposure"] = hdr.exposure;
    result["tone_map"] =
        hdr.tone_map == ToneMap::Clamp ? "clamp" : "reinhard";
  }
  return result;
}

int inspect(const std::string &path) {
  Image image;
  if (!image.load(path))
    return 1;
  std::cout << "File: " << path << "\n"
            << "Format: " << extension(path) << "\n"
            << "Dimensions: " << image.width() << "x" << image.height() << "\n"
            << "Channels: " << image.channels() << "\n"
            << "Pixel type: " << (image.isHdr() ? "HDR (32-bit float)" : "LDR (8-bit)")
            << "\n"
            << "Alpha: " << (image.channels() == 2 || image.channels() == 4
                                 ? "yes"
                                 : "no")
            << "\n";
  return 0;
}

int plan(const Image &image, const std::string &input,
         const std::string &output, const std::string &exposure, ToneMap mode) {
  const std::string output_format = extension(output);
  const bool tiff = output_format == "tif" || output_format == "tiff";
  if (tiff && image.channels() < 3) {
    std::cerr << "TIFF output requires RGB or RGBA pixels\n";
    return 1;
  }
  const bool loses_alpha =
      !keeps_alpha(output_format, image.channels()) && image.isTransparent();
  const bool loses_hdr = image.isHdr() && output_format != "hdr";

  std::cout << "Conversion analysis\n"
            << input << " -> " << output << "\n"
            << "Resolution: preserved\n"
            << "Encoding: "
            << (lossy(output_format) ? "lossy" : "lossless")
            << "\n"
            << "Transparency: "
            << (loses_alpha ? "will be lost" : "preserved or not present")
            << "\n";
  if (tiff)
    std::cout << "TIFF: single page, 8 bits per channel, uncompressed\n";
  if (loses_hdr) {
    const bool clamp = mode == ToneMap::Clamp;
    std::cout << "HDR: "
              << (clamp ? "may be clipped when converted to 8-bit"
                        : "tone mapped to 8-bit")
              << "\nExposure: " << exposure << " EV\n"
              << "Tone mapping: " << (clamp ? "clamp" : "reinhard") << '\n';
  } else {
    std::cout << "HDR: unchanged\n";
  }
  std::cout << "Metadata/color profiles: not preserved by the current backend"
            << '\n';

  if (loses_alpha) {
    std::cout << "Warning: ." << output_format
              << " output drops the transparency\n"
              << "Alternative: .png keeps it (lossless)\n";
    // Never swap a lossless output for a lossy one. WebP also has a size limit.
    constexpr int webp_max_side = 16383;
    if (lossy(output_format) &&
        std::max(image.width(), image.height()) <= webp_max_side)
      std::cout << "Alternative: .webp keeps it (lossy)\n";
    if (supports("tif", true) && keeps_alpha("tif", image.channels()))
      std::cout << "Alternative: .tif keeps it (lossless, uncompressed)\n";
  }
  if (loses_hdr) {
    std::cout << "Warning: ." << output_format
              << " output reduces the HDR range to 8 bits per channel\n"
              << "Alternative: .hdr keeps the full range, but fewer programs "
                 "can open it\n";
    if (mode == ToneMap::Clamp)
      std::cout << "Alternative: --tone-map reinhard compresses highlights "
                   "instead of clipping them\n";
  }
  return 0;
}

int resize_image(int argc, char *argv[]) {
  if (argc < 5) {
    usage();
    return 2;
  }
  const std::string input = argv[2];
  const std::string output = argv[3];
  int width = 0;
  int height = 0;
  int quality = 90;
  bool force = false;
  std::string filter = "nearest";
  for (int i = 4; i < argc; ++i) {
    const std::string option = argv[i];
    if ((option == "--width" || option == "--height") && i + 1 < argc) {
      int &value = option == "--width" ? width : height;
      value = std::stoi(argv[++i]);
    } else if (option == "--quality" && i + 1 < argc) {
      quality = std::stoi(argv[++i]);
    } else if (option == "--filter" && i + 1 < argc) {
      filter = argv[++i];
      if (filter != "nearest" && filter != "bilinear") {
        std::cerr << "Filter must be nearest or bilinear\n";
        return 2;
      }
    } else if (option == "--force") {
      force = true;
    } else {
      std::cerr << "Unknown or incomplete option: " << option << '\n';
      return 2;
    }
  }
  if (width <= 0 && height <= 0) {
    std::cerr << "Specify --width or --height\n";
    return 2;
  }
  Image image;
  History::Step step{"resize", input, output};
  if (!step.load(image))
    return 1;
  if (width <= 0)
    width = image.width() * height / image.height();
  if (height <= 0)
    height = image.height() * width / image.width();
  if (!image.resize(width, height,
                    filter == "bilinear" ? ResizeFilter::Bilinear
                                         : ResizeFilter::Nearest)) {
    std::cerr << "Failed to resize image: " << input << '\n';
    return 1;
  }
  nlohmann::ordered_json parameters = {{"width", width}, {"height", height}};
  parameters.update(settings(image, extension(output), quality));
  parameters["filter"] = filter;
  if (!step.save(image, parameters, force, quality))
    return 1;
  std::cout << "Resized " << input << " -> " << output << '\n';
  return 0;
}
}

int main(int argc, char *argv[]) {
  if (argc == 2 && std::string(argv[1]) == "--help") {
    usage();
    return 0;
  }
  if (argc == 2 && std::string(argv[1]) == "--version") {
    std::cout << "Flippr " << FLIPPR_VERSION << '\n';
    return 0;
  }
  if (argc == 2 && std::string(argv[1]) == "--list-formats") {
    std::cout << "Input: ";
    print_formats(false);
    std::cout << "Output: ";
    print_formats(true);
    return 0;
  }
  if (argc == 3 && std::string(argv[1]) == "inspect")
    return inspect(argv[2]);
  if (argc == 3 && std::string(argv[1]) == "history")
    return History::print(argv[2]) ? 0 : 1;
  if (argc > 1 && std::string(argv[1]) == "undo") {
    if ((argc != 3 && argc != 4) || std::string(argv[2]).rfind("--", 0) == 0 ||
        (argc == 4 && std::string(argv[3]) != "--force")) {
      usage();
      return 2;
    }
    return History::undo(argv[2], argc == 4) ? 0 : 1;
  }
  if (argc > 1 && std::string(argv[1]) == "resize")
    return resize_image(argc, argv);

  const std::string command = argc > 1 ? argv[1] : "";
  const bool planning = command == "plan";
  const int first = planning || command == "convert" ? 2 : 1;
  if (argc < first + 2) {
    usage();
    return 2;
  }

  const std::string input = argv[first];
  const std::string output = argv[first + 1];
  int quality = 90;
  bool force = false;
  HdrOptions hdr;
  std::string exposure = "0";
  bool hdr_requested = false;
  for (int i = first + 2; i < argc; ++i) {
    const std::string option = argv[i];
    if (option == "--exposure" && i + 1 < argc) {
      exposure = argv[++i];
      if (!parse_exposure(exposure, hdr.exposure)) {
        std::cerr << "Exposure must be between -128 and 128 EV\n";
        return 2;
      }
      hdr_requested = true;
    } else if (option == "--tone-map" && i + 1 < argc) {
      const std::string mode = argv[++i];
      if (mode == "clamp")
        hdr.tone_map = ToneMap::Clamp;
      else if (mode == "reinhard")
        hdr.tone_map = ToneMap::Reinhard;
      else {
        std::cerr << "Tone mapping must be clamp or reinhard\n";
        return 2;
      }
      hdr_requested = true;
    } else if (!planning && option == "--force") {
      force = true;
    } else if (!planning && option == "--quality" && i + 1 < argc) {
      std::istringstream value(argv[++i]);
      if (!(value >> quality) || !(value >> std::ws).eof() ||
          quality < 1 || quality > 100) {
        std::cerr << "Quality must be between 1 and 100\n";
        return 2;
      }
    } else {
      std::cerr << "Unknown or incomplete option: " << option << '\n';
      return 2;
    }
  }

  const std::string in_ext = extension(input);
  const std::string out_ext = extension(output);
  if (!supports(in_ext, false)) {
    std::cerr << "Unsupported input format: ." << in_ext << '\n';
    return 2;
  }
  if (!supports(out_ext, true)) {
    std::cerr << "Unsupported output format: ." << out_ext << '\n';
    return 2;
  }
  if (!planning &&
      std::filesystem::absolute(input) == std::filesystem::absolute(output)) {
    std::cerr << "Input and output must be different files\n";
    return 2;
  }
  std::error_code error;
  if (!planning && !force && std::filesystem::exists(output, error)) {
    std::cerr << "Output already exists; use --force to overwrite\n";
    return 2;
  }
  Image image;
  History::Step step{"convert", input, output};
  const bool loaded = planning ? image.load(input) : step.load(image);
  if (!loaded)
    return 1;
  if (hdr_requested && (!image.isHdr() || out_ext == "hdr")) {
    std::cerr << "HDR options require HDR input and 8-bit output\n";
    return 2;
  }
  if (planning)
    return plan(image, input, output, exposure, hdr.tone_map);
  const auto parameters = settings(image, out_ext, quality, hdr);
  if (!step.save(image, parameters, force, quality, hdr))
    return 1;

  std::cout << "Converted " << input << " -> " << output << '\n';
  return 0;
}
