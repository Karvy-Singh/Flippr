#ifndef FORMATS_H
#define FORMATS_H

#include <string>
#include <vector>

// What Flippr can do with a file extension.
struct Format {
  std::string name;
  bool input;
  bool output;
  bool lossy;
  int max_side; // the most pixels per side that the output can store
};

const std::vector<Format> &formats();
bool supports(const std::string &name, bool output);
bool lossy(const std::string &name);
int max_side(const std::string &name);

// Whether an image with this many channels keeps its alpha channel.
bool keeps_alpha(const std::string &name, int channels);

std::string extension(const std::string &path); // lower case, without the dot

#endif
