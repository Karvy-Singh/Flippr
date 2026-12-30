#include "history.h"
#include "atomic_write.h"
#include "folder_lock.h"
#include <algorithm>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>

namespace {
std::string history_file(const std::string &file) {
  return file + ".flippr-history";
}
std::string backup_file(const std::string &file) {
  return file + ".flippr-backup";
}

using nlohmann::ordered_json;
constexpr int schema_version = 1;

// JSON text is UTF-8, but Windows passes paths in the system code page.
std::string to_utf8(const std::string &text) {
  return std::filesystem::path(text).u8string();
}

std::string utc_time() {
  const std::time_t now = std::time(nullptr);
  char text[] = "0000-00-00T00:00:00Z";
  std::strftime(text, sizeof(text), "%Y-%m-%dT%H:%M:%SZ", std::gmtime(&now));
  return text;
}

// Flippr used to add a "time<tab>operation<tab>input -> output" line for each
// operation. The time had no time zone and the paths can't always be told
// apart, so both are kept as they were written.
void read_lines(std::istream &input, ordered_json &entries) {
  for (std::string line; std::getline(input, line);) {
    const auto first = line.find('\t');
    const auto second = line.find('\t', first + 1);
    if (second != std::string::npos) {
      entries.push_back(
          {{"operation", line.substr(first + 1, second - first - 1)},
           {"local_time", line.substr(0, first)},
           {"details", to_utf8(line.substr(second + 1))}});
    } else if (!entries.empty()) {
      // The rest of a path with a line break in it.
      entries.back()["details"].get_ref<std::string &>() +=
          '\n' + to_utf8(line);
    } else {
      throw std::runtime_error("unknown file format");
    }
  }
}

ordered_json read_journal(const std::string &path) {
  ordered_json journal = {{"schema_version", schema_version},
                          {"entries", ordered_json::array()}};
  if (!std::filesystem::exists(path))
    return journal;
  std::ifstream input(path);
  if (!input)
    throw std::runtime_error("cannot open " + path);
  if ((input >> std::ws).peek() != '{') {
    read_lines(input, journal["entries"]);
    if (input.bad())
      throw std::runtime_error("cannot read " + path);
    return journal;
  }
  journal = ordered_json::parse(input);
  if (journal.at("schema_version") != schema_version)
    throw std::runtime_error("unsupported schema version");
  if (!journal.at("entries").is_array())
    throw std::runtime_error("entries is not a list");
  return journal;
}

// Control characters in a path could otherwise change how the output looks.
std::string printable(const ordered_json &value) {
  std::string text =
      value.is_string() ? value.get<std::string>() : value.dump();
  std::replace_if(
      text.begin(), text.end(),
      [](unsigned char c) { return c < 0x20 || c == 0x7f; }, '?');
  return text;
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

bool record(const std::string &operation, const std::string &input,
            const std::string &output, const ordered_json &parameters) {
  try {
    const std::string path = history_file(output);
    // Two commands could otherwise read the same history, and the last one to
    // write it would drop the entry of the other.
    const FolderLock lock(path);
    auto journal = read_journal(path);
    journal["entries"].push_back({{"operation", operation},
                                  {"time", utc_time()},
                                  {"input", to_utf8(input)},
                                  {"output", to_utf8(output)},
                                  {"parameters", parameters},
                                  {"flippr_version", FLIPPR_VERSION}});
    // Linux allows paths that are not valid UTF-8. Replace the invalid bytes.
    const std::string text = journal.dump(
        2, ' ', false, ordered_json::error_handler_t::replace);
    if (!write_atomically(path, [&](const std::filesystem::path &temp) {
          std::ofstream file(temp, std::ios::binary);
          file << text << '\n';
          file.close();
          return file.good();
        }))
      throw std::runtime_error("cannot write " + path);
    return true;
  } catch (const std::exception &error) {
    std::cerr << "Warning: could not update the history of " << output << ": "
              << error.what() << '\n';
    return false;
  }
}

bool print(const std::string &file) {
  std::ostringstream text;
  try {
    const std::string path = history_file(file);
    // Windows can't replace a history that is being read.
    const FolderLock lock(path);
    const auto journal = read_journal(path);
    const auto &entries = journal.at("entries");
    if (entries.empty()) {
      std::cerr << "No history found for " << file << '\n';
      return false;
    }
    for (auto i = entries.size(); i-- > 0;) {
      const auto &entry = entries[i];
      auto line = [&](const char *label, const char *key,
                      const char *suffix = "") {
        if (entry.contains(key))
          text << label << printable(entry[key]) << suffix << '\n';
      };
      line(i + 1 == entries.size() ? "Latest: " : "\nPrevious: ", "operation");
      if (entry.contains("time")) {
        std::string time = printable(entry["time"]);
        if (time.size() == 20) // 2026-12-29T18:05:40Z
          time = time.substr(0, 10) + ' ' + time.substr(11, 8) + " UTC";
        text << "  Time:     " << time << '\n';
      }
      line("  Time:     ", "local_time", " (local time)");
      line("  Input:    ", "input");
      line("  Output:   ", "output");
      line("  Files:    ", "details");
      const auto parameters = entry.value("parameters", ordered_json::object());
      if (!parameters.empty()) {
        const char *separator = "  Settings: ";
        for (const auto &parameter : parameters.items()) {
          text << separator << printable(parameter.key()) << ' '
               << printable(parameter.value());
          separator = ", ";
        }
        text << '\n';
      }
      line("  Version:  ", "flippr_version");
    }
  } catch (const std::exception &error) {
    std::cerr << "Could not read the history of " << file << ": "
              << error.what() << '\n';
    return false;
  }
  std::cout << text.str();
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
