#ifndef FLIPPR_TRIAL_H
#define FLIPPR_TRIAL_H

#include "plan.h"
#include <cstdint>
#include <string>
#include <vector>

// How one encode of the image turned out.
struct Trial {
  std::string format;
  int quality;
  std::uintmax_t bytes = 0; // 0 if it failed
  bool exact = false;       // every pixel is the same, with its alpha and HDR values
  std::string errors{};     // average and largest, for each kind of area
  std::string losses{};     // what they don't show, like ", transparency lost"
};

// Encodes the image in the given format and in others that suit it, in a
// temporary folder. The first result has the given format and quality.
std::vector<Trial> trial(const Image &image, const std::string &format,
                         const PlanOptions &options);

#endif
