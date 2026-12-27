#include "descriptions.h"

#ifdef _WIN32
#include <winsqlite/winsqlite3.h>  // part of Windows
#else
#include <sqlite3.h>
#endif

#include <stdexcept>

namespace {

constexpr int kFormat = 1;  // PRAGMA user_version

std::string column(sqlite3_stmt* row, int index) {
  auto text = reinterpret_cast<const char*>(sqlite3_column_text(row, index));
  return text ? text : "";
}

}  // namespace

void Descriptions::Close::operator()(sqlite3* db) const { sqlite3_close(db); }
void Descriptions::Close::operator()(sqlite3_stmt* query) const { sqlite3_finalize(query); }

Descriptions::Descriptions(const std::filesystem::path& path) {
  auto prepare = [&](const char* text) {
    sqlite3_stmt* query = nullptr;
    if (sqlite3_prepare_v2(db_.get(), text, -1, &query, nullptr) != SQLITE_OK) {
      throw std::runtime_error("cannot read " + path.string() + ": " + sqlite3_errmsg(db_.get()));
    }
    return std::unique_ptr<sqlite3_stmt, Close>(query);
  };

  sqlite3* db = nullptr;
  int result = sqlite3_open_v2(path.u8string().c_str(), &db, SQLITE_OPEN_READONLY, nullptr);
  db_.reset(db);  // also after a failure
  if (result != SQLITE_OK) throw std::runtime_error("cannot open " + path.string());

  auto format = prepare("PRAGMA user_version");
  if (sqlite3_step(format.get()) != SQLITE_ROW || sqlite3_column_int(format.get(), 0) != kFormat) {
    throw std::runtime_error(path.string() + " has another format");
  }
  query_ = prepare("SELECT purpose, do_not_use FROM ingredient WHERE name = ?");
}

Descriptions::~Descriptions() = default;

medrec::LabelResult Descriptions::of(const std::string& name) {
  std::lock_guard<std::mutex> lock(mutex_);
  sqlite3_reset(query_.get());
  sqlite3_bind_text(query_.get(), 1, name.data(), static_cast<int>(name.size()), SQLITE_TRANSIENT);
  switch (sqlite3_step(query_.get())) {
    case SQLITE_ROW:
      return {medrec::LabelStatus::found, medrec::LabelInfo{name, column(query_.get(), 0), column(query_.get(), 1)}};
    case SQLITE_DONE:
      return {medrec::LabelStatus::no_label, std::nullopt};
    default:
      throw std::runtime_error(std::string("the descriptions cannot be read: ") + sqlite3_errmsg(db_.get()));
  }
}
