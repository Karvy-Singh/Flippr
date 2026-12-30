#include "folder_lock.h"
#include <stdexcept>
#ifdef _WIN32
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <string>
#else
#include <cerrno>
#include <fcntl.h>
#include <sys/file.h>
#include <thread>
#include <unistd.h>
#endif

namespace {
std::filesystem::path folder_of(const std::filesystem::path &file) {
  return file.has_parent_path() ? file.parent_path() : ".";
}

[[noreturn]] void time_out() {
  throw std::runtime_error("another Flippr command is still using it");
}
}

#ifdef _WIN32
// Windows can't lock a folder, so use a mutex named after the folder's ID. The
// ID is the same however the path is written.
FolderLock::FolderLock(const std::filesystem::path &file,
                       std::chrono::milliseconds timeout) {
  const HANDLE folder = CreateFileW(
      folder_of(file).c_str(), 0,
      FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
      OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
  if (folder == INVALID_HANDLE_VALUE)
    return;
  BY_HANDLE_FILE_INFORMATION info;
  const bool found = GetFileInformationByHandle(folder, &info);
  CloseHandle(folder);
  if (!found)
    return;

  const std::wstring name =
      L"Global\\flippr-" + std::to_wstring(info.dwVolumeSerialNumber) + L'-' +
      std::to_wstring(info.nFileIndexHigh) + L'-' +
      std::to_wstring(info.nFileIndexLow);
  mutex = CreateMutexW(nullptr, FALSE, name.c_str());
  if (mutex && WaitForSingleObject(mutex, static_cast<DWORD>(timeout.count())) ==
                   WAIT_TIMEOUT) {
    CloseHandle(mutex);
    time_out();
  }
}

FolderLock::~FolderLock() {
  if (mutex) {
    ReleaseMutex(mutex);
    CloseHandle(mutex);
  }
}
#else
FolderLock::FolderLock(const std::filesystem::path &file,
                       std::chrono::milliseconds timeout)
    : folder(open(folder_of(file).c_str(), O_RDONLY | O_CLOEXEC)) {
  const auto deadline = std::chrono::steady_clock::now() + timeout;
  while (folder != -1 && flock(folder, LOCK_EX | LOCK_NB) != 0 &&
         (errno == EWOULDBLOCK || errno == EINTR)) {
    if (std::chrono::steady_clock::now() >= deadline) {
      close(folder);
      time_out();
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
}

FolderLock::~FolderLock() {
  if (folder != -1)
    close(folder);
}
#endif
