#ifndef FLIPPR_TRIAL_H
#define FLIPPR_TRIAL_H

#include "img/img.h"
#include <ostream>
#include <string>

// Encodes the image in the given format and in others that suit it, and lists
// how large and how exact each result is. Uses a temporary folder.
void trial(std::ostream &out, const Image &image, const std::string &input,
           const std::string &format, int quality, HdrOptions hdr);

#endif
