// Keeps the core's labels and US names between starts, in one JSON file.
#pragma once

#include <filesystem>
#include <mutex>

#include "medrec/labels.h"

class LabelFile {
 public:
  // Fills the store from the file. One that is missing or damaged is ignored.
  LabelFile(medrec::MemoryStore& store, std::filesystem::path path);
  // Throws if it cannot be written. The old file stays whole until then.
  void save();

 private:
  medrec::MemoryStore& store_;
  std::filesystem::path path_;
  std::mutex mutex_;
};
