#ifndef IMAGE_H
#define IMAGE_H

#include "stb_image.h"
#include "stb_image_write.h"
#include <iostream>
#include <string>

class Image {
public:
  Image();
  ~Image();

  bool load(const std::string &path);

  bool convert(const std::string &output) const;

  Image(const Image &) = delete;
  Image &operator=(const Image &) = delete;

  Image(Image &&other) noexcept;
  Image &operator=(Image &&other) noexcept;

private:
  unsigned char *data_;
  int width_;
  int height_;
  int channels_;
};

#endif
