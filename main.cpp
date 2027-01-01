#include "history.h"
#include "img/formats.h"
#include "img/img.h"
#include "plan.h"
#include <cmath>
#include <filesystem>
#include <iostream>
#include <sstream>
#include <string>

namespace {
void print_formats(bool output) {
  bool first = true;
  for (const auto &format : formats()) {
    if ((output && !format.output) || (!output && !format.input))
      continue;
    if (!first)
      std::cout << ' ';
    std::cout << format.name;
    first = false;
  }
  std::cout << '\n';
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
               "       flippr plan <input> <output> [--quality 1-100] "
               "[HDR options]\n"
               "                   [--width <px>] [--height <px>] "
               "[--filter nearest|bilinear]\n"
               "                   [--for web|edit|archive] [--trial]\n"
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

bool parse_int(const std::string &text, int lowest, int highest, int &value) {
  std::istringstream input(text);
  return (input >> value) && (input >> std::ws).eof() && value >= lowest &&
         value <= highest;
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
  const Size size = scale({image.width(), image.height()}, width, height);
  width = size.width;
  height = size.height;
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
  PlanOptions options;
  int &quality = options.quality;
  HdrOptions &hdr = options.hdr;
  bool force = false;
  bool hdr_requested = false;
  bool filter_requested = false;
  for (int i = first + 2; i < argc; ++i) {
    const std::string option = argv[i];
    if (option == "--exposure" && i + 1 < argc) {
      options.exposure = argv[++i];
      if (!parse_exposure(options.exposure, hdr.exposure)) {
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
    } else if (option == "--quality" && i + 1 < argc) {
      if (!parse_int(argv[++i], 1, 100, quality)) {
        std::cerr << "Quality must be between 1 and 100\n";
        return 2;
      }
    } else if (planning && (option == "--width" || option == "--height") &&
               i + 1 < argc) {
      int &side = option == "--width" ? options.width : options.height;
      if (!parse_int(argv[++i], 1, 1 << 24, side)) {
        std::cerr << "Width and height must be positive numbers\n";
        return 2;
      }
    } else if (planning && option == "--filter" && i + 1 < argc) {
      const std::string filter = argv[++i];
      if (filter != "nearest" && filter != "bilinear") {
        std::cerr << "Filter must be nearest or bilinear\n";
        return 2;
      }
      options.filter =
          filter == "bilinear" ? ResizeFilter::Bilinear : ResizeFilter::Nearest;
      filter_requested = true;
    } else if (planning && option == "--for" && i + 1 < argc) {
      options.purpose = argv[++i];
      if (options.purpose != "web" && options.purpose != "edit" &&
          options.purpose != "archive") {
        std::cerr << "--for must be web, edit or archive\n";
        return 2;
      }
    } else if (planning && option == "--trial") {
      options.trial = true;
    } else {
      std::cerr << "Unknown or incomplete option: " << option << '\n';
      return 2;
    }
  }
  if (filter_requested && !options.width && !options.height) {
    std::cerr << "Specify --width or --height\n";
    return 2;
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
  if (hdr_requested && (options.width || options.height)) {
    std::cerr << "HDR options work with convert, not with resize\n";
    return 2;
  }
  if (planning)
    return plan(std::cout, image, input, output, options);
  const auto parameters = settings(image, out_ext, quality, hdr);
  if (!step.save(image, parameters, force, quality, hdr))
    return 1;

  std::cout << "Converted " << input << " -> " << output << '\n';
  return 0;
}
