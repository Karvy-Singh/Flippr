#include "img.h"
#include <iostream>
#include <string>
using namespace std;

#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"

int convert(const string input, const string output, int pos, int pos2) {
  string inputFormat = input.substr(pos);
  string outputFormat = output.substr(pos2);

  int width, height, channels;
  unsigned char *img = stbi_load(input.c_str(), &width, &height, &channels, 0);
  if (!img) {
    std::cerr << "Failed to load image\n";
    return -1;
  }

  if (outputFormat == ".png") {
    if (!stbi_write_png(output.c_str(), width, height, channels, img,
                        width * channels)) {
      cerr << "Failed to write image\n";
      stbi_image_free(img);
      return -1;
    }
  } else if (outputFormat == ".jpg") {
    if (!stbi_write_jpg(output.c_str(), width, height, channels, img,
                        width * channels)) {
      cerr << "Failed to write image\n";
      stbi_image_free(img);
      return -1;
    }
  }
  stbi_image_free(img);
  cout << "Image format converted successfully!\n";
  return 0;
  ;
}
