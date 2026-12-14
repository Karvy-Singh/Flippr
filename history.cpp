#include "history.h"
#include <chrono>
#include <ctime>
#include <fstream>
#include <iostream>
#include <filesystem>

namespace {
std::string history_file(const std::string &file) {
  return file + ".flippr-history";
}
std::string backup_file(const std::string &file) {
  return file + ".flippr-backup";
}
}

namespace History {
bool backup(const std::string &file) {
  if (!std::filesystem::exists(file))
    return true;
  std::error_code error;
  std::filesystem::copy_file(file, backup_file(file),
                             std::filesystem::copy_options::overwrite_existing,
                             error);
  return !error;
}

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

bool undo(const std::string &file) {
  if (!std::filesystem::exists(file)) {
    std::cerr << "No file to undo: " << file << '\n';
    return false;
  }
  const std::string backup_path = backup_file(file);
  if (std::filesystem::exists(backup_path)) {
    std::error_code error;
    std::filesystem::copy_file(
        backup_path, file, std::filesystem::copy_options::overwrite_existing,
        error);
    std::filesystem::remove(backup_path);
    return !error;
  }
  return std::filesystem::remove(file);
}
}
