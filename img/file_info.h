#ifndef FILE_INFO_H
#define FILE_INFO_H

#include <string>

// What an image file holds besides the 8-bit or HDR pixels Flippr reads.
struct FileInfo {
  std::string type; // "PNG", or empty if Flippr can't look into this file type

  int palette = 0;             // number of colors, 0 without a palette
  bool cmyk = false;           // only checked for JPEG
  bool sixteen_bit = false;    // has values that don't fit in 8 bits
  int frames = 1;
  double seconds = 0;          // how long all frames take
  int layers = 0;
  int extra_channels = 0;      // besides RGB and alpha

  bool profile = false;        // an ICC color profile
  std::string profile_name;
  bool srgb = false;           // the profile is sRGB, like files without one
  bool wide_gamut = false;     // the profile has colors outside sRGB

  int orientation = 1;         // the EXIF rotation tag, 1 is upright
  double dpi = 0;
  bool exif = false;
  bool gps = false;
  bool iptc = false;
  bool xmp = false;
  bool text = false;           // comments and PNG text
};

FileInfo read_file_info(const std::string &path);

#endif
