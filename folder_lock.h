#ifndef FLIPPR_FOLDER_LOCK_H
#define FLIPPR_FOLDER_LOCK_H

#include <chrono>
#include <filesystem>

// Makes Flippr commands take turns with the files in a folder. The lock belongs
// to the process, not to a file, so it can't be left behind after a crash.
class FolderLock {
public:
  // Locks the folder that contains file. Throws if another command still holds
  // the lock after the timeout. A folder that can't be locked is not an error.
  explicit FolderLock(
      const std::filesystem::path &file,
      std::chrono::milliseconds timeout = std::chrono::seconds(10));
  ~FolderLock();
  FolderLock(const FolderLock &) = delete;
  FolderLock &operator=(const FolderLock &) = delete;

private:
#ifdef _WIN32
  void *mutex = nullptr;
#else
  int folder = -1;
#endif
};

#endif
