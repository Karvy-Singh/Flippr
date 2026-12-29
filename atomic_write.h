#ifndef FLIPPR_ATOMIC_WRITE_H
#define FLIPPR_ATOMIC_WRITE_H

#include <filesystem>
#include <functional>

// Has write() fill a temporary file next to output and moves it into place once
// it is complete. If anything fails, an existing output is left unchanged.
bool write_atomically(
    const std::filesystem::path &output,
    const std::function<bool(const std::filesystem::path &)> &write);

#endif
