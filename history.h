#ifndef FLIPPR_HISTORY_H
#define FLIPPR_HISTORY_H

#include <string>

namespace History {
bool record(const std::string &file, const std::string &operation,
            const std::string &details);
bool print(const std::string &file);
}

#endif
