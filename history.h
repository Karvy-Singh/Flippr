#ifndef FLIPPR_HISTORY_H
#define FLIPPR_HISTORY_H

#include <nlohmann/json.hpp>
#include <string>

namespace History {
bool backup(const std::string &file);
// Adds an operation to the history of output. A failure only prints a warning,
// because the image itself has already been saved.
bool record(const std::string &operation, const std::string &input,
            const std::string &output,
            const nlohmann::ordered_json &parameters);
bool print(const std::string &file);
bool undo(const std::string &file);
}

#endif
