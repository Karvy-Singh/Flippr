#include "history.h"
#include "atomic_write.h"
#include "folder_lock.h"
#include <algorithm>
#include <cstdint>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <picosha2.h>
#include <random>
#include <sstream>
#include <stdexcept>
#include <vector>

namespace {
namespace fs = std::filesystem;
using nlohmann::ordered_json;
constexpr int schema_version = 1;

std::string history_file(const std::string &file) {
  return file + ".flippr-history";
}

std::string backup_file(const std::string &file, std::uint64_t id) {
  return file + ".flippr-backup-" + std::to_string(id);
}

std::string file_hash(const fs::path &path) {
  std::ifstream input(path, std::ios::binary);
  picosha2::hash256_one_by_one hash;
  char buffer[32768];
  while (input) {
    input.read(buffer, sizeof(buffer));
    hash.process(buffer, buffer + input.gcount());
  }
  if (!input.eof() || input.bad())
    throw std::runtime_error("cannot read " + path.string());
  hash.finish();
  return picosha2::get_hash_hex_string(hash);
}

// Keep the backup, image and journal changes together across Flippr processes.
struct OutputLock {
  fs::path path;
  bool release = true;
  explicit OutputLock(const std::string &file) : path(file + ".flippr-lock") {
    std::error_code error;
    if (fs::create_directory(path, error))
      return;
    // On Windows the owner can release the lock between mkdir and the
    // library's check that the existing path is a directory.
    const bool released = error == std::errc::no_such_file_or_directory &&
                          (!path.has_parent_path() ||
                           fs::is_directory(path.parent_path()));
    if (error && !released)
      throw fs::filesystem_error("cannot lock output", path, error);
    throw std::runtime_error("output busy or interrupted operation: " +
                             path.string());
  }
  ~OutputLock() {
    std::error_code error;
    if (release)
      fs::remove(path, error);
  }
};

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
  const auto status = fs::symlink_status(path);
  if (!fs::exists(status))
    return journal;
  if (!fs::is_regular_file(status))
    throw std::runtime_error("history is not a regular file");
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
  if (journal.contains("pending_undo"))
    throw std::runtime_error("interrupted undo, check " + path);
  return journal;
}

void write_journal(const fs::path &path, const ordered_json &journal) {
  // Linux allows paths that are not valid UTF-8. Replace the invalid bytes.
  const std::string text = journal.dump(
      2, ' ', false, ordered_json::error_handler_t::replace);
  if (!write_atomically(path, [&](const fs::path &temp) {
        std::ofstream file(temp, std::ios::binary);
        file << text << '\n';
        file.close();
        return file.good();
      }))
    throw std::runtime_error("cannot write " + path.string());
}

bool valid_hash(const ordered_json &value) {
  if (!value.is_string())
    return false;
  const auto &hash = value.get_ref<const std::string &>();
  return hash.size() == 64 &&
         hash.find_first_not_of("0123456789abcdef") == std::string::npos;
}

// Entries are append-only. Undo refers to the one-based position of a step.
size_t latest_step(const ordered_json &entries, const std::string &target) {
  std::vector<size_t> active;
  for (size_t i = 0; i < entries.size(); ++i) {
    const auto &entry = entries[i];
    if (!entry.contains("target") || entry.at("target") != target) {
      active.clear(); // legacy entry or a different destination
      continue;
    }
    const auto &operation = entry.at("operation");
    if (operation == "undo") {
      if (active.empty() || !entry.at("undo_of").is_number_unsigned() ||
          entry.at("undo_of") != active.back() + 1 ||
          !valid_hash(entry.at("input_hash")))
        throw std::runtime_error("inconsistent undo history");
      const auto &undone = entries[active.back()];
      if (undone.at("created_output").get<bool>()) {
        if (!entry.at("output_hash").is_null() ||
            entry.at("input_hash") != undone.at("output_hash"))
          throw std::runtime_error("inconsistent deletion history");
      } else if (entry.at("output_hash") != undone.at("previous_output_hash")) {
        throw std::runtime_error("inconsistent undo hashes");
      }
      active.pop_back();
      continue;
    }
    if ((operation != "convert" && operation != "resize") ||
        !valid_hash(entry.at("input_hash")) ||
        !valid_hash(entry.at("output_hash")))
      throw std::runtime_error("invalid history entry");
    const bool created = entry.at("created_output").get<bool>();
    if (created) {
      if (entry.contains("backup_id") || entry.contains("previous_output_hash"))
        throw std::runtime_error("unexpected backup for new output");
      active.clear();
    } else {
      const auto &previous = entry.at("previous_output_hash");
      if (!entry.at("backup_id").is_number_unsigned() || !valid_hash(previous))
        throw std::runtime_error("invalid backup information");
      if (entry.value("history_gap", false) ||
          (!active.empty() && previous != entries[active.back()].at("output_hash")))
        active.clear();
    }
    active.push_back(i);
  }
  if (active.empty())
    throw std::runtime_error("no verified steps left to undo");
  return active.back();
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
bool record(const std::string &operation, const std::string &input,
            const std::string &output, const ordered_json &parameters,
            const ordered_json &step) {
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
    if (!step.empty())
      journal["entries"].back().update(step);
    write_journal(path, journal);
    return true;
  } catch (const std::exception &error) {
    std::cerr << "Warning: could not update the history of " << output << ": "
              << error.what() << '\n';
    return false;
  }
}

bool Step::load(Image &image) {
  try {
    if (!fs::is_regular_file(input))
      throw std::runtime_error("not a regular file");
    input_hash = file_hash(input);
    return image.load(input);
  } catch (const std::exception &error) {
    std::cerr << "Cannot load " << input << ": " << error.what() << '\n';
    return false;
  }
}

bool Step::save(const Image &image, const ordered_json &parameters, bool force,
                int quality, HdrOptions hdr) const {
  try {
    const auto file = output_target(output).string();
    if (file.empty())
      throw std::runtime_error("cannot resolve destination");
    OutputLock lock(file);
    const bool replacing = fs::exists(file);
    if (replacing && (!force || !fs::is_regular_file(file)))
      throw std::runtime_error("cannot overwrite " + file);

    const std::string gap = file + ".flippr-gap";
    const auto target = fs::weakly_canonical(fs::absolute(file));
    ordered_json step = {{"target", target.u8string()},
                         {"input_hash", input_hash},
                         {"created_output", !replacing}};
    if (fs::exists(gap))
      step["history_gap"] = true;
    std::string backup;
    if (replacing) {
      std::random_device random;
      const auto id = std::uniform_int_distribution<std::uint64_t>{}(random);
      backup = backup_file(file, id);
      step["backup_id"] = id;
      // Never replace a backup, even if the history was lost.
      fs::copy_file(file, backup);
    }
    try {
      if (replacing)
        step["previous_output_hash"] = file_hash(backup);
      // Hash the encoded bytes before publishing them. A later external edit
      // must never be mistaken for the output Flippr created.
      auto check = [&](const fs::path &temp) {
        step["output_hash"] = file_hash(temp);
        if (output_target(output) != file || fs::is_symlink(file) ||
            fs::weakly_canonical(fs::absolute(file)) != target)
          return false;
        // An overlapping in-place resize may have read an older version.
        if (file_hash(input) != input_hash)
          throw std::runtime_error("input changed while processing");
        return replacing ? file_hash(file) == step["previous_output_hash"]
                         : !fs::exists(file);
      };
      if (!image.convert(output, quality, hdr, check))
        throw std::runtime_error("could not write " + output);
    } catch (...) {
      std::error_code error;
      if (replacing)
        fs::remove(backup, error);
      throw;
    }

    // An image can succeed even if its journal cannot be saved. Do not let a
    // later undo (including --force) cross an unrecorded write.
    const bool recorded = record(operation, input, file, parameters, step);
    std::error_code error;
    if (!recorded && !step.contains("history_gap")) {
      lock.release = false;
      fs::rename(lock.path, gap, error);
    } else if (recorded && step.contains("history_gap") &&
               fs::is_directory(fs::symlink_status(gap, error))) {
      fs::remove(gap, error);
    }
    if (error)
      std::cerr << "Warning: cannot update " << gap << ": "
                << error.message() << '\n';
    return true;
  } catch (const std::exception &error) {
    std::cerr << "Could not save " << output << ": " << error.what() << '\n';
    return false;
  }
}

bool print(const std::string &file) {
  std::ostringstream text;
  try {
    const auto target = output_target(file);
    if (target.empty())
      throw std::runtime_error("cannot resolve destination");
    const std::string path = history_file(target.string());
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
      line("  Undo of:  ", "undo_of");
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

bool undo(const std::string &file, bool force) {
  try {
    OutputLock lock(file);
    if (!fs::is_regular_file(fs::symlink_status(file)) ||
        fs::exists(file + ".flippr-gap"))
      throw std::runtime_error("missing file, symbolic link or incomplete history");
    const auto path = history_file(file);
    // Keep readers from seeing a pending undo while the restore is in progress.
    const FolderLock folder_lock(path);
    auto journal = read_journal(path);
    const auto &entries = journal.at("entries");
    const auto target = fs::canonical(file).u8string();
    const size_t index = latest_step(entries, target);
    const auto &step = entries[index];
    const bool created = step.at("created_output").get<bool>();
    const auto current = file_hash(file);
    if (current != step.at("output_hash") && (created || !force))
      throw std::runtime_error(created ? "will not delete a changed file"
                                       : "file changed, use --force to restore");

    std::string backup;
    ordered_json restored = nullptr;
    if (!created) {
      backup = backup_file(file, step.at("backup_id").get<std::uint64_t>());
      restored = step.at("previous_output_hash");
      if (!fs::is_regular_file(fs::symlink_status(backup)) ||
          file_hash(backup) != restored)
        throw std::runtime_error("missing or changed backup");
    }
    // Commit the intent first so a locked or unwritable journal stops undo
    // before the image changes. The two hashes identify both recovery states.
    const ordered_json undo_entry = {
        {"operation", "undo"}, {"time", utc_time()}, {"undo_of", index + 1},
        {"target", target}, {"input", to_utf8(file)}, {"output", to_utf8(file)},
        {"input_hash", current}, {"output_hash", restored},
        {"flippr_version", FLIPPR_VERSION}};
    journal["pending_undo"] = undo_entry;
    write_journal(path, journal);
    lock.release = false;
    journal.erase("pending_undo");
    try {
      if (created) {
        if (fs::is_symlink(file) || file_hash(file) != current || !fs::remove(file))
          throw std::runtime_error("could not remove output");
      } else {
        const bool saved = write_atomically(file, [&](const fs::path &temp) {
          return fs::copy_file(backup, temp) && file_hash(temp) == restored &&
                 !fs::is_symlink(file) && file_hash(file) == current;
        });
        if (!saved)
          throw std::runtime_error("could not restore backup");
      }
    } catch (...) {
      write_journal(path, journal);
      lock.release = true;
      throw;
    }
    try {
      journal.at("entries").push_back(undo_entry);
      write_journal(path, journal);
      lock.release = true;
    } catch (const std::exception &error) {
      std::cerr << "Warning: undo completed but history is pending: "
                << error.what() << '\n';
      return true;
    }
    std::error_code error;
    if (!created && !fs::remove(backup, error))
      std::cerr << "Warning: could not remove " << backup << '\n';
    return true;
  } catch (const std::exception &error) {
    std::cerr << "Cannot undo " << file << ": " << error.what() << '\n';
    return false;
  }
}
}
