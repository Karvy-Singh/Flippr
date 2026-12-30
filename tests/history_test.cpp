// keep history checks active in release builds
#undef NDEBUG
#include "folder_lock.h"
#include "history.h"
#include <cassert>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <random>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace fs = std::filesystem;
using nlohmann::ordered_json;

static std::string contents(const fs::path &path) {
  std::ifstream file(path, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(file), {});
}

static std::string printed(const std::string &file) {
  std::ostringstream text;
  auto *previous = std::cout.rdbuf(text.rdbuf());
  const bool found = History::print(file);
  std::cout.rdbuf(previous);
  assert(found);
  return text.str();
}

int main() {
  const auto directory = fs::temp_directory_path() /
      ("flippr-history-" + std::to_string(std::random_device{}()));
  assert(fs::create_directory(directory));
  auto path = [&](const char *name) { return (directory / name).string(); };
  auto file_count = [&] {
    return std::distance(fs::directory_iterator(directory), {});
  };

  // Every operation is kept, with its details.
  const auto photo = path("photo.jpg");
  const auto journal = path("photo.jpg.flippr-history");
  assert(!History::print(photo));
  assert(History::record("convert", "a.hdr", photo,
                         {{"quality", 40}, {"exposure", -0.5}}));
  assert(History::record("resize", "b.png", photo, {{"width", 6}}));
  assert(file_count() == 1);
  auto saved = ordered_json::parse(contents(journal));
  assert(saved["schema_version"] == 1 && saved["entries"].size() == 2);
  const auto &first = saved["entries"][0];
  assert(first["operation"] == "convert" && first["input"] == "a.hdr");
  assert(first["output"] == fs::path(photo).u8string());
  assert(first["parameters"]["quality"] == 40);
  assert(first["parameters"]["exposure"] == -0.5);
  assert(first["flippr_version"] == FLIPPR_VERSION);
  const auto time = first["time"].get<std::string>();
  assert(time.size() == 20 && time[10] == 'T' && time.back() == 'Z');

  // The latest operation comes first.
  auto text = printed(photo);
  assert(text.find("Time:     " + time.substr(0, 10) + ' ' +
                   time.substr(11, 8) + " UTC\n") != std::string::npos);
  assert(text.find("Latest: resize\n") == 0);
  assert(text.find("Settings: width 6\n") < text.find("Previous: convert\n"));
  assert(text.find("Settings: quality 40, exposure -0.5\n") !=
         std::string::npos);

  // Special characters survive, but can't change how the output looks.
  const std::string special = "a \"b\" -> c\t\\d\n  Output: e\x1b[2J.png";
  assert(History::record("convert", special, path("special.png"),
                         ordered_json::object()));
  saved = ordered_json::parse(contents(path("special.png.flippr-history")));
  assert(saved["entries"][0]["input"] == special);
  text = printed(path("special.png"));
  assert(text.find("a \"b\" -> c?\\d?  Output: e?[2J.png\n") !=
         std::string::npos);
#ifndef _WIN32
  assert(History::record("convert", "\xc3\xa9.png", path("special.png"), {}));
  assert(History::record("convert", "\xff.png", path("special.png"), {}));
  saved = ordered_json::parse(contents(path("special.png.flippr-history")));
  assert(saved["entries"][1]["input"] == "\xc3\xa9.png");
  assert(saved["entries"][2]["input"] == "\xef\xbf\xbd.png");
#endif

  // Lines from earlier versions are kept, even with a line break in a path.
  const auto old = path("old.png");
  std::ofstream(old + ".flippr-history")
      << "Tue Dec 29 16:31:07 2026\tconvert\ta.png -> old.png\n"
      << "Tue Dec 29 16:31:22 2026\tresize\tb\n.png -> old.png\n";
  text = printed(old);
  assert(text.find("Latest: resize\n") == 0);
  assert(text.find("Files:    b?.png -> old.png\n") != std::string::npos);
  assert(History::record("convert", "c.png", old, ordered_json::object()));
  saved = ordered_json::parse(contents(old + ".flippr-history"));
  assert(saved["entries"].size() == 3);
  assert(saved["entries"][0]["operation"] == "convert");
  assert(saved["entries"][0]["local_time"] == "Tue Dec 29 16:31:07 2026");
  assert(saved["entries"][0]["details"] == "a.png -> old.png");
  assert(saved["entries"][1]["details"] == "b\n.png -> old.png");
  assert(saved["entries"][2]["input"] == "c.png");

  // A history that can't be read or replaced is reported and left as it was.
  const auto damaged = path("damaged.png");
  for (const char *text :
       {"{\"schema_version\": 1, \"entries\": [", "{\"entries\": []}",
        "{\"schema_version\": 2, \"entries\": []}",
        "{\"schema_version\": 1, \"entries\": 5}", "not a history"}) {
    std::ofstream(damaged + ".flippr-history", std::ios::binary) << text;
    const auto files = file_count();
    assert(!History::record("convert", "a.png", damaged, {}));
    assert(!History::print(damaged));
    assert(contents(damaged + ".flippr-history") == text);
    assert(file_count() == files);
  }
  fs::create_directory(path("blocked.png.flippr-history"));
  const auto files = file_count();
  assert(!History::record("convert", "a.png", path("blocked.png"), {}));
  assert(file_count() == files);

  // A second writer changed the input after this in-place resize loaded it.
  const auto image_path = path("in-place.png");
  std::ofstream(image_path, std::ios::binary) << "P6\n1 1\n255\nabc";
  Image image;
  History::Step resize{"resize", image_path, image_path};
  assert(resize.load(image));
  assert(image.resize(2, 2));
  std::ofstream(image_path, std::ios::binary) << "P6\n1 1\n255\nxyz";
  const auto changed = contents(image_path);
  const auto count = file_count();
  assert(!resize.save(image, {{"width", 2}, {"height", 2}}, true, 90));
  assert(contents(image_path) == changed && file_count() == count);

  // A pending undo must be resolved even if the lock was removed manually.
  assert(resize.load(image));
  assert(image.resize(2, 2));
  assert(resize.save(image, {{"width", 2}, {"height", 2}}, true, 90));
  const auto resized = contents(image_path);
  const auto log = image_path + ".flippr-history";
  auto pending = ordered_json::parse(contents(log));
  pending["pending_undo"] = {{"undo_of", 1}};
  std::ofstream(log) << pending.dump();
  assert(!History::undo(image_path) && !History::undo(image_path, true));
  assert(contents(image_path) == resized && contents(log) == pending.dump());

  // Operations that finish at the same moment are all kept.
  const auto shared = path("shared.png");
  std::vector<std::thread> threads;
  for (int i = 0; i < 8; ++i)
    threads.emplace_back([&] {
      for (int j = 0; j < 10; ++j)
        assert(History::record("convert", "a.png", shared, {}));
    });
  for (auto &thread : threads)
    thread.join();
  saved = ordered_json::parse(contents(shared + ".flippr-history"));
  assert(saved["entries"].size() == 80);

  // A command gives up if the lock is never released, and can try again later.
  auto locked = [&] {
    bool timed_out = false;
    std::thread([&] {
      try {
        FolderLock lock(shared, std::chrono::milliseconds(50));
      } catch (const std::runtime_error &) {
        timed_out = true;
      }
    }).join();
    return timed_out;
  };
  {
    const FolderLock lock(shared);
    assert(locked());
  }
  assert(!locked());

  fs::remove_all(directory);
}
