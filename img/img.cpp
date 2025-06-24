#include "img.h"
#include <iostream>
#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"

Image::Image() : data_(nullptr), width_(0), height_(0), channels_(0) {}

Image::~Image() {
  if (data_) {
    stbi_image_free(data_);
  }
}

bool Image::load(const std::string &input) {
  auto in = input.substr(input.find_last_of('.'));
  if (in == "hdr") {
    data_ = stbi_loadf(input.c_str(), &width_, &height_, &channels_, 0);

  } else {
    data_ = stbi_load(input.c_str(), &width_, &height_, &channels_, 0);
  }
  if (!data_) {
    std::cerr << "Failed to load image: " << input << "\n";
    return false;
  }
  return true;
}

bool Image::convert(const std::string &output) const {
  auto ext = output.substr(output.find_last_of('.'));
  if (ext == ".png") {
    return stbi_write_png(output.c_str(), width_, height_, channels_, data_,
                          width_ * channels_) != 0;
  } else if (ext == ".jpg" || ext == ".jpeg") {
    return stbi_write_jpg(output.c_str(), width_, height_, channels_, data_,
                          100) != 0;
  } else if (ext == ".bmp") {
    return stbi_write_bmp(output.c_str(), width_, height_, channels_, data_) !=
           0;
  } else if (ext == ".hdr") {
    return stbi_write_hdr(output.c_str(), width_, height_, channels_,
                          static_cast<float *>(data_)) != 0;
  } else if (ext == ".tga") {
    return stbi_write_tga(output.c_str(), width_, height_, channels_, data_) !=
           0;
  } else {
    std::cerr << "Unsupported format: " << ext << "\n";
    return false;
  }
}

Image::Image(Image &&other) noexcept
    : data_(other.data_), width_(other.width_), height_(other.height_),
      channels_(other.channels_) {
  other.data_ = nullptr;
  other.width_ = other.height_ = other.channels_ = 0;
}

Image &Image::operator=(Image &&other) noexcept {
  if (this != &other) {
    if (data_)
      stbi_image_free(data_);

    data_ = other.data_;
    width_ = other.width_;
    height_ = other.height_;
    channels_ = other.channels_;

    other.data_ = nullptr;
    other.width_ = other.height_ = other.channels_ = 0;
  }
  return *this;
}
