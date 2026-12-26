// Label details from openFDA, without doing any HTTP itself.
//
// LabelLookup says which address to fetch next; the caller fetches it with
// whatever it has and gives back the answer. The requests, their order and what
// is made of the answers are v2's (fda_client.py, drug_information.py and
// synonym_resolver.py).
#pragma once

#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace medrec {

struct LabelInfo {
  std::string generic_name;
  std::string purpose;     // lowercase, one point per line
  std::string do_not_use;  // the same
};

enum class LabelStatus {
  found,
  no_label,     // openFDA has none
  unreachable,  // openFDA could not say; it may work in a minute
};
const char* to_string(LabelStatus status);  // "found", "no_label", "unreachable"

struct LabelResult {
  LabelStatus status = LabelStatus::unreachable;
  std::optional<LabelInfo> info;
};

struct Synonym {
  std::string source_name, resolved_name, rxcui, source;
};

// Remembers labels and US names between scans, as v2's database does. A failure
// may be thrown: the lookup then goes on as if nothing were stored.
class LabelStore {
 public:
  // How the label text was prepared. Text of an older version is fetched again,
  // and shown only when openFDA cannot be reached.
  static constexpr int kTextVersion = 1;

  virtual ~LabelStore() = default;
  virtual std::optional<LabelInfo> medicine(const std::string& name, bool any_version) = 0;
  // Keeps what is there unless it is of an older version.
  virtual void save_medicine(const LabelInfo& info) = 0;
  virtual std::optional<Synonym> synonym(const std::string& name) = 0;
  virtual void save_synonym(const Synonym& synonym) = 0;
};

// A store in memory that can be written to a file by the caller. Thread-safe.
class MemoryStore : public LabelStore {
 public:
  std::optional<LabelInfo> medicine(const std::string& name, bool any_version) override;
  void save_medicine(const LabelInfo& info) override;
  std::optional<Synonym> synonym(const std::string& name) override;
  void save_synonym(const Synonym& synonym) override;

  std::string to_json() const;
  // Adds what the text holds. False, with nothing changed, if it cannot be read.
  bool from_json(std::string_view json);

 private:
  struct Medicine {
    LabelInfo info;
    int version;
  };
  mutable std::mutex mutex_;
  std::unordered_map<std::string, Medicine> medicines_;
  std::unordered_map<std::string, Synonym> synonyms_;
};

struct HttpRequest {
  std::string url;      // fetch with GET and "Accept: application/json"
  int timeout_ms = 0;   // for the whole request, not for each wait
  int delay_ms = 0;     // wait this long first
};

struct HttpAnswer {
  enum class Outcome {
    response,  // any HTTP status, 404 and 500 included
    timeout,   // took longer than timeout_ms, connecting included
    failed,    // no connection, or it broke off
  };
  Outcome outcome = Outcome::failed;
  int status = 0;
  std::string body;  // unzipped

  static HttpAnswer response(int status, std::string body) {
    return {Outcome::response, status, std::move(body)};
  }
  static HttpAnswer timeout() { return {Outcome::timeout, 0, {}}; }
  static HttpAnswer failed() { return {Outcome::failed, 0, {}}; }
};

// The labels of the medicines in one photo.
//
//   LabelLookup lookup(names, store);
//   while (const HttpRequest* request = lookup.next()) lookup.answer(fetch(*request));
//   lookup.results();
//
// For one thread at a time. `store` must outlive it.
class LabelLookup {
 public:
  LabelLookup(std::vector<std::string> names, LabelStore& store);
  ~LabelLookup();
  LabelLookup(LabelLookup&&) noexcept;
  LabelLookup& operator=(LabelLookup&&) noexcept;

  const HttpRequest* next() const;  // nullptr when finished
  void answer(const HttpAnswer& answer);

  const std::vector<std::string>& names() const;
  // One for each name, in order. While running, only the first ones are there.
  const std::vector<LabelResult>& results() const;

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

// What v2 makes of one openFDA answer. Nothing if it is not a usable one.
std::optional<LabelInfo> read_label(std::string_view json, const std::string& generic_name);

}  // namespace medrec
