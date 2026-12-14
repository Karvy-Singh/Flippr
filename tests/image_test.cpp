#include "img/img.h"
#include <cassert>
#include <filesystem>
#include <fstream>

int main() {
  const auto directory = std::filesystem::temp_directory_path() / "flippr-test";
  std::filesystem::create_directories(directory);
  const auto input = directory / "input.ppm";
  const auto png = directory / "output.png";
  const auto hdr = directory / "output.hdr";

  {
    std::ofstream file(input, std::ios::binary);
    const unsigned char pixels[] = {255, 0, 0, 0, 255, 0};
    file << "P6\n2 1\n255\n";
    file.write(reinterpret_cast<const char *>(pixels), sizeof(pixels));
  }

  Image image;
  assert(image.load(input.string()));
  assert(image.width() == 2);
  assert(image.height() == 1);
  assert(!image.isHdr());
  assert(image.resize(4, 2));
  assert(image.width() == 4);
  assert(image.height() == 2);
  assert(image.convert(png.string()));
  assert(image.convert(hdr.string()));

  Image hdr_image;
  assert(hdr_image.load(hdr.string()));
  assert(hdr_image.isHdr());
  assert(hdr_image.width() == 4);
  assert(hdr_image.height() == 2);
  assert(hdr_image.convert((directory / "roundtrip.png").string()));

  std::filesystem::remove_all(directory);
}
