#ifndef FLIPPR_ATOMIC_WRITE_H
#define FLIPPR_ATOMIC_WRITE_H

#include <filesystem>
#include <functional>

// Resolve the final link even if its destination hasn't been created yet.
std::filesystem::path output_target(std::filesystem::path path);

// Has write() fill a temporary file next to output and moves it into place once
// it is complete. If anything fails, an existing output is left unchanged.
bool write_atomically(
    const std::filesystem::path &output,
    const std::function<bool(const std::filesystem::path &)> &write);

#endif
