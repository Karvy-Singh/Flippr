#include "plan.h"
#include "img/file_info.h"
#include "img/formats.h"
#include "trial.h"
#include <algorithm>
#include <cstdio>
#include <exception>
#include <functional>
#include <iostream>
#include <numeric>
#include <unordered_map>
#include <vector>

namespace {
using Texts = std::vector<std::string>;

std::string number(double value, int decimals) {
  char text[64];
  std::snprintf(text, sizeof(text), "%.*f", decimals, value);
  return text;
}

std::string percent(std::size_t part, std::size_t whole) {
  const double value = 100.0 * part / whole;
  if (part != whole && value > 99.9)
    return "more than 99.9%";
  if (part && value < 0.1)
    return "less than 0.1%";
  const bool precise = part != whole && (value < 10 || value > 99);
  return number(value, precise ? 1 : 0) + '%';
}

std::string text(Size size) {
  return std::to_string(size.width) + 'x' + std::to_string(size.height);
}

// For example 4:3, or 1.91:1 if the numbers would be large.
std::string proportions(Size size) {
  const int divisor = std::gcd(size.width, size.height);
  const int width = size.width / divisor, height = size.height / divisor;
  if (std::max(width, height) <= 50 || std::min(width, height) == 1)
    return std::to_string(width) + ':' + std::to_string(height);
  return width > height ? number(1.0 * width / height, 2) + ":1"
                        : "1:" + number(1.0 * height / width, 2);
}

std::string join(const Texts &texts, const std::string &last = " and ") {
  std::string result;
  for (std::size_t i = 0; i < texts.size(); ++i)
    result += (i == 0 ? "" : i + 1 == texts.size() ? last : ", ") + texts[i];
  return result;
}

std::string plural(int count, const std::string &noun) {
  return std::to_string(count) + ' ' + noun + (count == 1 ? "" : "s");
}

// Whether it looks like text, a logo or a screenshot. Their four most common
// colors cover more than 40% of the image, and in photos it's far less.
bool is_graphic(const Image &image) {
  if (image.isHdr())
    return false;
  const auto &pixels = image.pixels();
  const std::size_t channels = image.channels();
  const std::size_t count = pixels.size() / channels;
  const std::size_t step = count / 100000 + 1; // a sample is enough
  std::unordered_map<std::uint32_t, std::size_t> uses;
  for (std::size_t i = 0; i < count; i += step) {
    std::uint32_t color = 0;
    for (std::size_t channel = 0; channel < channels; ++channel)
      color = color << 8 | pixels[i * channels + channel];
    ++uses[color];
  }
  std::vector<std::size_t> common(4);
  for (const auto &use : uses)
    common.push_back(use.second);
  std::partial_sort(common.begin(), common.begin() + 4, common.end(),
                    std::greater<>());
  common.resize(4);
  return std::accumulate(common.begin(), common.end(), std::size_t{0}) >
         (count + step - 1) / step * 0.4;
}

std::string opens_in(const std::string &format) {
  if (format == "webp")
    return "all current browsers and most image programs";
  if (format == "hdr")
    return "HDR and 3D programs, but not browsers";
  if (format == "tga")
    return "image editors and game tools, but not browsers";
  if (format == "tif" || format == "tiff")
    return "image editors and print programs, but few browsers";
  return "browsers and almost every image program";
}

std::string looks(ColorShift shift) {
  switch (shift) {
  case ColorShift::Paler:
    return "will look paler";
  case ColorShift::Darker:
    return "will look darker";
  case ColorShift::Brighter:
    return "will look brighter";
  default:
    return "can look different";
  }
}

std::string without_rotation(int orientation) {
  switch (orientation) {
  case 2:
    return "mirrored";
  case 3:
    return "upside down";
  case 4:
    return "mirrored and upside down";
  case 5:
  case 7:
    return "mirrored and on its side";
  default:
    return "on its side";
  }
}

class Report {
public:
  Report(const Image &image, const FileInfo &file, std::string format,
         const PlanOptions &options, const std::vector<Trial> &trials)
      : image(image), file(file), format(std::move(format)), options(options),
        trials(trials), resizing(options.width > 0 || options.height > 0),
        rounded(this->format == "hdr" && image.roundsAsHdr()) {}

  void write(std::ostream &out, Size original) {
    geometry(original);
    const auto after_geometry = facts.size();
    structure();
    transparency();
    precision();
    dynamic_range();
    color();
    metadata();
    purpose();
    // The encoder can be lossless although the steps before it aren't.
    const std::string encoding =
        lossy(format) ? "lossy, quality " + std::to_string(options.quality)
        : changes_pixels ? "lossless, after the changes listed below"
                         : "lossless";
    facts.insert(facts.begin() + after_geometry, "Encoding: " + encoding);
    facts.push_back("Opens in: " + opens_in(format));
    for (const auto *lines : {&facts, &advice})
      for (const auto &line : *lines)
        out << line << '\n';
    if (!trials.empty())
      write_trials(out);
  }

private:
  const Image &image;
  const FileInfo &file;
  const std::string format;
  const PlanOptions &options;
  const std::vector<Trial> &trials;
  const bool resizing;
  const bool rounded;          // .hdr can't store the exact values
  bool changes_pixels = false; // before they are encoded
  Texts facts;
  Texts advice;
  Texts lost;            // what the copy doesn't have
  Texts lost_everywhere; // and what no other output would have either

  void fact(const std::string &name, const std::string &value) {
    facts.push_back(name + ": " + value);
  }
  void warn(const std::string &problem, const Texts &alternatives) {
    advice.push_back("Warning: " + problem);
    for (const auto &alternative : alternatives)
      advice.push_back("Alternative: " + alternative);
  }

  void lose(const std::string &what, bool everywhere = false) {
    lost.push_back(what);
    if (everywhere)
      lost_everywhere.push_back(what);
  }

  bool usable(const std::string &name) const {
    return supports(name, true) && image.outputProblem(name).empty();
  }
  bool loses_alpha(const std::string &name) const {
    return image.isTransparent() && !keeps_alpha(name, image.channels());
  }

  // The outputs that keep everything Flippr reads from the image.
  Texts lossless() const {
    if (image.isHdr())
      return {".hdr"};
    Texts result;
    for (const char *name : {"png", "tif"})
      if (usable(name))
        result.push_back(std::string(".") + name);
    return result;
  }

  void geometry(Size from) {
    const Size to = {image.width(), image.height()};
    if (!resizing) {
      fact("Resolution", "preserved (" + text(to) + ", " + proportions(to) + ")");
      return;
    }
    // A rounded side can be off by less than a pixel.
    const auto difference = std::int64_t{to.width} * from.height -
                            std::int64_t{to.height} * from.width;
    const bool stretched =
        std::max(difference, -difference) >= std::max(from.width, from.height);
    const double across = 100.0 * to.width / from.width;
    const double down = 100.0 * to.height / from.height;
    fact("Resolution", text(from) + " (" + proportions(from) + ") -> " + text(to) +
                           (stretched ? " (" + proportions(to) + ")" : ""));
    auto scale_text = [](double value) {
      return value < 0.1 ? "less than 0.1%" : number(value, value < 10 ? 1 : 0) + '%';
    };
    fact("Scale", (stretched ? scale_text(across) + " of the width and " +
                                   scale_text(down) + " of the height"
                             : scale_text(std::max(across, down))) +
                      ", nothing is cropped");
    if (to.width != from.width || to.height != from.height) {
      changes_pixels = true;
      lose("the original resolution");
    }
    if (stretched) {
      Texts alternatives;
      auto alone = [&](const char *option, int side, Size size) {
        // The other side can round to 0, or get too large.
        if (image.canResize(size.width, size.height) &&
            std::max(size.width, size.height) <= max_side(format))
          alternatives.push_back(std::string(option) + ' ' + std::to_string(side) +
                                 " alone keeps the proportions (" + text(size) + ')');
      };
      alone("--width", to.width, scale(from, to.width, 0));
      alone("--height", to.height, scale(from, 0, to.height));
      warn(text(to) + " stretches the image from " + proportions(from) + " to " +
               proportions(to),
           alternatives);
    }
    if (to.width > from.width || to.height > from.height) {
      Texts alternatives;
      if (options.filter == ResizeFilter::Nearest)
        alternatives = {"--filter bilinear gives photos smoother edges"};
      warn("the image is enlarged, which adds pixels but no detail", alternatives);
    }
  }

  void structure() {
    if (file.frames > 1) {
      fact("Structure", plural(file.frames, "frame") +
                            (file.seconds > 0
                                 ? ", " + number(file.seconds, 2) + " seconds"
                                 : ""));
      warn('.' + format + " output keeps only " +
               (file.type == "GIF" ? "the first GIF frame"
                                   : "the still image of this animated PNG"),
           {"keep the original, Flippr can't write animations"});
      lose("the animation", true);
    }
    Texts parts;
    if (file.layers > 1)
      parts.push_back(plural(file.layers, "layer"));
    if (file.extra_channels)
      parts.push_back(plural(file.extra_channels, "extra channel"));
    if (!parts.empty()) {
      fact("Structure", join(parts));
      warn('.' + format + " output keeps only the merged image, without its " +
               join(parts),
           {"keep the PSD for editing, Flippr can't write layers"});
      lose("the " + join(parts), true);
    }
  }

  void transparency() {
    const bool loses = loses_alpha(format);
    fact("Transparency", loses ? "will be lost" : "preserved or not present");
    if (format == "tif" || format == "tiff")
      fact("TIFF", "single page, uncompressed");
    if (!loses)
      return;
    changes_pixels = true;
    lose("the transparency");
    Texts alternatives;
    for (const char *name : {"png", "webp", "tif"}) {
      // Never swap a lossless output for a lossy one.
      if (!usable(name) || (lossy(name) && !lossy(format)))
        continue;
      alternatives.push_back(std::string(".") + name + " keeps it (" +
                             (lossy(name) ? "lossy" : "lossless") +
                             (name == std::string("tif") ? ", uncompressed)" : ")"));
    }
    warn('.' + format + " output drops the transparency", alternatives);
  }

  void precision() {
    if (rounded) {
      changes_pixels = true;
      lose("the exact pixel values");
    }
    if (image.isHdr()) {
      fact("Precision", rounded           ? "32-bit HDR, rounded for .hdr"
                        : format == "hdr" ? "32-bit HDR, preserved"
                                          : "32-bit HDR is reduced to 8 bits per channel");
      return;
    }
    if (file.sixteen_bit) {
      changes_pixels = true;
      lose("the 16-bit precision", true);
      warn("Flippr reads 16-bit values as 8-bit, so fine gradations are lost in "
           "every output",
           {"keep the original, Flippr can't write 16-bit images"});
    }
    if (rounded)
      warn(".hdr output rounds 8-bit values, by up to 2 of 255",
           {".png keeps them exactly"});
    const std::string bits =
        file.sixteen_bit ? "16 bits per channel are reduced to 8" : "8 bits per channel";
    fact("Precision", rounded ? bits + ", rounded for .hdr" : bits);
  }

  void dynamic_range() {
    if (!image.isHdr() || format == "hdr") {
      fact("HDR", !image.isHdr() ? "not present"
                  : rounded      ? "range preserved"
                                 : "preserved");
      return;
    }
    changes_pixels = true;
    lose("the HDR range");
    const bool clamp = options.hdr.tone_map == ToneMap::Clamp;
    const std::size_t pixels =
        static_cast<std::size_t>(image.width()) * image.height();
    const std::size_t clipped = image.clippedPixels(options.hdr.exposure);
    const std::string exposure = options.exposure + " EV";
    const std::string clipping =
        "at " + exposure + ", " +
        (clipped ? percent(clipped, pixels) + " of pixels would clip"
                 : "no pixels would clip");
    fact("HDR", clamp ? clipping : "tone mapped to 8-bit");
    fact("Exposure", exposure);
    fact("Tone mapping", clamp ? "clamp" : "reinhard");
    warn('.' + format + " output reduces the HDR range to 8 bits per channel",
         {".hdr keeps the full range, but fewer programs can open it"});
    if (clamp && clipped)
      warn(clipping,
           {resizing ? "flippr convert with --tone-map reinhard first compresses "
                       "highlights instead of clipping them"
                     : "--tone-map reinhard compresses highlights instead of "
                       "clipping them"});
    else if (!clamp && !clipped)
      warn("reinhard darkens the image, although " + clipping,
           {"--tone-map clamp keeps its brightness"});
  }

  void color() {
    const bool gray = image.channels() < 3;
    if (file.cmyk) {
      fact("Color", "CMYK, converted to RGB");
      changes_pixels = true;
      lose("the CMYK colors", true);
      warn("the CMYK colors are converted without a profile, so they can look "
           "different",
           {"convert the image to sRGB in an image editor first"});
    } else if (file.palette) {
      fact("Color", "palette of " + plural(file.palette, "color") +
                         ", stored as " + (gray ? "grayscale" : "RGB"));
    } else if (gray) {
      fact("Color", format == "png" || format == "tga" ? "grayscale, preserved"
                                                        : "grayscale, stored as RGB");
    } else {
      fact("Color", "RGB, preserved");
    }

    const bool visible = file.shift != ColorShift::None;
    if (file.type.empty()) {
      fact("Color profile", "not checked for this file type");
    } else if (!file.profile) {
      fact("Color profile", "none found");
    } else {
      const std::string name =
          file.profile_name.empty() ? "unnamed" : file.profile_name;
      fact("Color profile", name + (visible ? ", will be dropped"
                                            : ", dropped without a visible change"));
      lose("the color profile", visible);
    }
    if (!file.color_chunks.empty()) {
      fact("PNG color data", join(file.color_chunks) + " will be dropped");
      lose("the PNG color data", visible);
    }
    if (visible && !file.cmyk)
      warn(std::string("the ") + (file.profile ? "color profile" : "PNG color data") +
               " is dropped, but the colors aren't converted, so they " +
               looks(file.shift),
           {"convert the image to sRGB in an image editor first"});
  }

  void metadata() {
    if (file.type.empty()) {
      fact("Metadata", "not checked for this file type");
      return;
    }
    Texts found;
    if (file.orientation != 1)
      found.push_back("rotation tag");
    if (file.exif)
      found.push_back("EXIF");
    if (file.gps)
      found.push_back("GPS position");
    if (file.iptc)
      found.push_back("IPTC");
    if (file.xmp)
      found.push_back("XMP");
    if (file.text)
      found.push_back("text");
    if (file.dpi > 0)
      found.push_back(number(file.dpi, 0) + " DPI");
    if (file.other)
      found.push_back("other " + file.type + " data");
    fact("Metadata", found.empty() ? "none found" : join(found) + " will be dropped");
    if (!found.empty())
      lose("the metadata");
    if (file.orientation != 1)
      warn("the rotation tag will be dropped, so the image will be " +
               without_rotation(file.orientation),
           {"apply the rotation to the pixels first"});
  }

  void purpose() {
    if (options.purpose == "web")
      web();
    else if (options.purpose == "edit")
      edit();
    else if (options.purpose == "archive")
      archive();
  }

  void web() {
    const std::string start = "For the web: ";
    if (file.gps)
      advice.push_back(start + "the copy doesn't contain the GPS position");
    if (file.frames > 1) {
      advice.push_back(start + "use the original, because the copy isn't animated");
      return;
    }
    const bool graphic = is_graphic(image);
    std::string problem;
    if (!trials.empty() && !trials.front().bytes)
      problem = '.' + format + " failed in the trial";
    else if (format == "bmp")
      problem = ".bmp files aren't compressed";
    else if (format != "png" && !lossy(format))
      problem = "most browsers don't show ." + format;
    else if (loses_alpha(format))
      problem = '.' + format + " drops the transparency";
    else if (graphic && lossy(format))
      problem = '.' + format + " blurs the edges of text and logos";

    // The smallest trial encode, and the smallest one that suits the image.
    const Trial *smallest = nullptr, *best = nullptr;
    for (const auto &one : trials) {
      if (!one.bytes || one.quality != options.quality || loses_alpha(one.format) ||
          (one.format != "png" && !lossy(one.format)))
        continue;
      if (!smallest || one.bytes < smallest->bytes)
        smallest = &one;
      if (!(graphic && lossy(one.format)) && (!best || one.bytes < best->bytes))
        best = &one;
    }
    if (best) {
      auto saving = [](const Trial &one, const Trial &than) {
        return '.' + one.format + " is " +
               percent(static_cast<std::size_t>(than.bytes - one.bytes),
                       static_cast<std::size_t>(than.bytes)) +
               " smaller";
      };
      const Trial &requested = trials.front();
      std::string text = '.' + format + " fits";
      if (!problem.empty())
        text = "use ." + best->format + " (" + std::to_string(best->bytes) +
               " bytes), because " + problem;
      else if (best->bytes < requested.bytes)
        text += ", but " + saving(*best, requested);
      else if (smallest == best)
        text += " and is the smallest format of the trial";
      advice.push_back(start + text);
      if (smallest->bytes < best->bytes)
        advice.push_back(start + saving(*smallest, *best) + " than ." + best->format +
                         ", but not exact");
      const bool in_browsers = file.type == "PNG" || file.type == "JPEG" ||
                               file.type == "WebP" || file.type == "GIF";
      if (in_browsers && !resizing && file.bytes < best->bytes)
        advice.push_back(start + "the original is smaller than ." + best->format +
                         ", with " + std::to_string(file.bytes) + " bytes");
      return;
    }

    Texts usual;
    for (const char *name : {"webp", "jpg"})
      if (!graphic && usable(name) && !loses_alpha(name))
        usual.push_back(std::string(".") + name);
    if (usual.empty())
      usual.push_back(".png");
    if (!problem.empty())
      advice.push_back(start + "use " + join(usual, " or ") + ", because " + problem);
    else if (format == "png" && usual.front() != ".png")
      advice.push_back(start + ".png fits, but photos are usually much smaller as " +
                       join(usual, " or "));
    else
      advice.push_back(start + '.' + format + " fits");
  }

  void edit() {
    const std::string start = "For editing: ";
    if (!lost_everywhere.empty())
      advice.push_back(start + "work with the original, because no output keeps " +
                       join(lost_everywhere, " or "));
    else if (lossy(format))
      advice.push_back(start + "use " + join(lossless(), " or ") +
                       ", because every save as ." + format + " loses more detail");
    else if (image.isHdr() && format != "hdr")
      advice.push_back(start + "work with the original, because strong corrections of "
                               "8-bit values leave visible steps");
    else if (changes_pixels)
      advice.push_back(start + "work with the original, because of the losses above");
    else
      advice.push_back(start + '.' + format + " fits, saving it again loses nothing");
  }

  void archive() {
    const std::string start = "For archiving: ";
    if (!lost_everywhere.empty()) {
      advice.push_back(start + "keep the original, the copy doesn't have " +
                       join(lost, " or "));
      return;
    }
    if (lossy(format))
      advice.push_back(start + "use " + join(lossless(), " or ") +
                       ", because ." + format + " is lossy");
    if (!supports("tif", true) && !image.isHdr())
      advice.push_back(start + "this build of Flippr can't write .tif");
    if (!lost.empty())
      advice.push_back(start + "keep the original too, the copy doesn't have " +
                       join(lost, " or "));
    else if (!lossy(format) && !changes_pixels)
      advice.push_back(start + '.' + format +
                       (file.type.empty()
                            ? " keeps every pixel, but the metadata wasn't checked"
                            : " fits, every pixel is kept"));
  }

  void write_trials(std::ostream &out) const {
    out << "Trial encodes (average / largest error, of 255"
        << (resizing ? ", after resizing" : "") << "):\n"
        << "  input: " << file.bytes << " bytes";
    if (!lost_everywhere.empty())
      out << ", no output keeps " << join(lost_everywhere, " or ");
    out << '\n';
    for (const auto &one : trials) {
      out << "  ." << one.format;
      if (lossy(one.format))
        out << ", quality " << one.quality;
      if (!one.bytes)
        out << ": failed\n";
      else
        out << ": " << one.bytes << " bytes"
            << (one.exact && lost_everywhere.empty() ? ", exact"
                                                     : one.errors + one.losses)
            << '\n';
    }
  }
};
}

int plan(std::ostream &out, Image &image, const std::string &input,
         const std::string &output, const PlanOptions &options) {
  const Size original = {image.width(), image.height()};
  if (options.width > 0 || options.height > 0) {
    // Look at the pixels that would be written.
    const Size size = scale(original, options.width, options.height);
    if (!image.resize(size.width, size.height, options.filter)) {
      std::cerr << "Failed to resize image: " << input << '\n';
      return 1;
    }
  }
  const std::string format = extension(output);
  const std::string problem = image.outputProblem(format);
  if (!problem.empty()) {
    std::cerr << problem << '\n';
    return 1;
  }
  std::vector<Trial> trials;
  try {
    if (options.trial)
      trials = trial(image, format, options);
  } catch (const std::exception &error) {
    std::cerr << "Trial encodes failed: " << error.what() << '\n';
    return 1;
  }
  const FileInfo file = read_file_info(input);
  out << "Conversion analysis\n" << input << " -> " << output << '\n';
  Report(image, file, format, options, trials).write(out, original);
  return 0;
}
