#ifndef FLIPPR_HISTORY_H
#define FLIPPR_HISTORY_H

#include "img/img.h"
#include <nlohmann/json.hpp>
#include <string>

namespace History {
struct Step {
  std::string operation, input, output;
  std::string input_hash;

  bool load(Image &image);
  bool save(const Image &image, const nlohmann::ordered_json &parameters,
            bool force, int quality, HdrOptions hdr = {}) const;
};

// Adds an operation to the history of output. A failure only prints a warning,
// because the image itself has already been saved.
bool record(const std::string &operation, const std::string &input,
            const std::string &output,
            const nlohmann::ordered_json &parameters,
            const nlohmann::ordered_json &step = {});
bool print(const std::string &file);
bool undo(const std::string &file, bool force = false);
}

#endif
