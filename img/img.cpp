#include <iostream>
using namespace std;

#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"

int main() {
  int width, height, channels;
  unsigned char *img = stbi_load("input.png", &width, &height, &channels, 0);
  if (!img) {
    std::cerr << "Failed to load image\n";
    return -1;
  }

  // Save to PNG
  if (!stbi_write_png("output.jpg", width, height, channels, img,
                      width * channels)) {
    cerr << "Failed to write image\n";
    stbi_image_free(img);
    return -1;
  }

  stbi_image_free(img);
  cout << "Image format converted successfully!\n";
  return 0;
}
