#include "label_file.h"

#include <fstream>
#include <iterator>
#include <stdexcept>

LabelFile::LabelFile(medrec::MemoryStore& store, std::filesystem::path path)
    : store_(store), path_(std::move(path)) {
  std::ifstream file(path_, std::ios::binary);
  store_.from_json(std::string(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()));
}

void LabelFile::save() {
  std::lock_guard<std::mutex> lock(mutex_);
  if (path_.has_parent_path()) std::filesystem::create_directories(path_.parent_path());
  std::filesystem::path unfinished = path_;
  unfinished += ".new";
  std::ofstream file(unfinished, std::ios::binary);
  file << store_.to_json();
  file.close();
  if (!file) throw std::runtime_error("cannot write the labels");
  std::filesystem::rename(unfinished, path_);
}
