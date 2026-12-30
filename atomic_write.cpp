#include "atomic_write.h"
#include <fstream>
#include <random>
#include <sstream>

namespace {
// Deletes an unfinished output. After a rename there is nothing left to delete.
struct TempFile {
  std::filesystem::path path;
  ~TempFile() {
    std::error_code error;
    std::filesystem::remove(path, error);
  }
};
}

std::filesystem::path output_target(std::filesystem::path path) {
  std::error_code error;
  for (int links = 0; std::filesystem::is_symlink(path, error); ++links) {
    if (links == 40)
      return {};
    path = path.parent_path() / std::filesystem::read_symlink(path, error);
    if (error)
      return {};
  }
  if (error && error != std::errc::no_such_file_or_directory)
    return {};
  return path;
}

bool write_atomically(
    const std::filesystem::path &output,
    const std::function<bool(const std::filesystem::path &)> &write) {
  const auto target = output_target(output);
  if (target.empty())
    return false;
  std::error_code error;

  // A rename can replace a read-only file, so check that it may be changed.
  const auto status = std::filesystem::status(target, error);
  const bool replacing = std::filesystem::exists(status);
  if (replacing && !std::ofstream(target, std::ios::app))
    return false;

  std::ostringstream name;
  name << ".flippr-" << std::hex << std::random_device{}() << ".tmp";
  const TempFile temp{target.parent_path() / name.str()};
  if (!write(temp.path))
    return false;
  if (replacing)
    std::filesystem::permissions(temp.path, status.permissions(), error);
  std::filesystem::rename(temp.path, target, error);
  return !error;
}
