#include "img/img.h"
#include <algorithm>
#include <iostream>
#include <string>
#include <unordered_set>

using namespace std;

static bool isImageFormat(const string &ext) {
  static const unordered_set<string> formats = {
      "bmp",  "dib",  "jpeg", "jpg", "jpe", "jp2", "png",
      "webp", "tiff", "tif",  "gif", "hdr", "pic"};
  string e = ext;
  transform(e.begin(), e.end(), e.begin(), ::tolower);
  return formats.count(e) > 0;
}

int main(int argc, char *argv[]) {
  if (argc < 3) {
    cerr << "Format: flippr {input.xxx} {output.xxx}\n";
    return 1;
  }

  string inputFile = argv[1];
  string outputFile = argv[2];

  auto posIn = inputFile.find_last_of('.');
  auto posOut = outputFile.find_last_of('.');

  if (posIn == string::npos || posOut == string::npos) {
    cerr << "Invalid filenames (no extension found)\n";
    return 1;
  }

  string inExt = inputFile.substr(posIn + 1);
  string outExt = outputFile.substr(posOut + 1);

  if (!isImageFormat(inExt)) {
    cerr << "Unsupported input format: ." << inExt << "\n";
    return 1;
  }

  Image image;
  if (!image.load(inputFile)) {
    cerr << "Failed to load image: " << inputFile << "\n";
    return 1;
  }

  if (!isImageFormat(outExt)) {
    cerr << "Unsupported output format: ." << outExt << "\n";
    return 1;
  }

  if (!image.convert(outputFile)) {
    cerr << "Failed to convert/save image to: " << outputFile << "\n";
    return 1;
  }

  cout << "Converted " << inputFile << " → " << outputFile
       << " successfully.\n";
  return 0;
}
