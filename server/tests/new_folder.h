// An empty temporary folder, removed at the end of the test.
#pragma once

#include <filesystem>
#include <random>
#include <string>

struct NewFolder {
  std::filesystem::path path =
      std::filesystem::temp_directory_path() / ("medrec-server-tests-" + std::to_string(std::random_device()()));
  NewFolder() { std::filesystem::create_directories(path); }
  ~NewFolder() {
    std::error_code ignored;
    std::filesystem::remove_all(path, ignored);
  }
};
