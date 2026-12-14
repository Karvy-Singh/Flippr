#include "history.h"
#include <chrono>
#include <ctime>
#include <fstream>
#include <iostream>

namespace {
std::string history_file(const std::string &file) {
  return file + ".flippr-history";
}
}

namespace History {
bool record(const std::string &file, const std::string &operation,
            const std::string &details) {
  std::ofstream output(history_file(file), std::ios::app);
  if (!output)
    return false;
  const auto now = std::chrono::system_clock::to_time_t(
      std::chrono::system_clock::now());
  std::string timestamp = std::ctime(&now);
  if (!timestamp.empty() && timestamp.back() == '\n')
    timestamp.pop_back();
  output << timestamp << '\t' << operation << '\t' << details << '\n';
  return true;
}

bool print(const std::string &file) {
  std::ifstream input(history_file(file));
  if (!input) {
    std::cerr << "No history found for " << file << '\n';
    return false;
  }
  std::cout << input.rdbuf();
  return true;
}
}
