#include "img/img.h"
#include <iostream>
using namespace std;

int main(int argc, char *argv[]) {
  if (argc < 3) {
    std::cout << "Format: flippr {input.xxx} {output.xxx}" << std::endl;
    return 1;
  }

  std::string inputFile = argv[1];
  std::string outputFile = argv[2];

  size_t pos = inputFile.find('.');
  size_t pos2 = outputFile.find('.');

  if (pos != std::string::npos && pos2 != std::string::npos) {
    return convert(inputFile, outputFile, pos, pos2);
  } else {
    std::cout << "Invalid Request" << std::endl;
  }

  return 0;
}
