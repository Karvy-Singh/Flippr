#ifndef FLIPPR_PLAN_H
#define FLIPPR_PLAN_H

#include "img/img.h"
#include <ostream>
#include <string>

struct PlanOptions {
  int quality = 90;
  int width = 0; // With a width or a height, this is a plan for flippr resize.
  int height = 0;
  ResizeFilter filter = ResizeFilter::Nearest;
  HdrOptions hdr;
  std::string exposure = "0"; // as it was typed
  std::string purpose;        // web, edit, archive or empty
  bool trial = false;
};

// Reports what converting or resizing the image would change, without writing
// the output. Returns the exit code: 1 if the command itself would fail.
int plan(std::ostream &out, Image &image, const std::string &input,
         const std::string &output, const PlanOptions &options);

#endif
