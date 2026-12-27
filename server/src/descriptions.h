// The descriptions that come with v3, in the core's data/ingredient_descriptions.db.
// Nothing is asked over the internet.
#pragma once

#include <filesystem>
#include <memory>
#include <mutex>
#include <string>

#include "medrec/labels.h"

struct sqlite3;
struct sqlite3_stmt;

class Descriptions {
 public:
  // Throws if the file is missing or has another format.
  explicit Descriptions(const std::filesystem::path& path);
  ~Descriptions();

  // By the name as the core gives it: found or no_label. Safe from several threads.
  medrec::LabelResult of(const std::string& name);

 private:
  struct Close {
    void operator()(sqlite3* db) const;
    void operator()(sqlite3_stmt* query) const;
  };
  std::unique_ptr<sqlite3, Close> db_;
  std::unique_ptr<sqlite3_stmt, Close> query_;  // before db_ is closed
  std::mutex mutex_;
};
