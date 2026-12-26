#include "medrec/labels.h"

#include <algorithm>
#include <nlohmann/json.hpp>
#include <stdexcept>
#include <tuple>

#include "label_text.h"
#include "text.h"

namespace medrec {

using nlohmann::json;
using text::Regex;

namespace {

constexpr const char* kFda = "https://api.fda.gov/drug/label.json?search=openfda.generic_name:";
constexpr const char* kRxNav = "https://rxnav.nlm.nih.gov/REST";
constexpr int kFdaTimeout = 10000, kRxNavTimeout = 5000, kRetryDelay = 500;

// Names on packets (INN) -> names that openFDA indexes (USAN). Small on purpose:
// RxNorm knows the rest.
const std::unordered_map<std::string, std::string>& inn_to_usan() {
  static const std::unordered_map<std::string, std::string> names = {
      {"paracetamol", "acetaminophen"},
      {"adrenaline", "epinephrine"},
      {"noradrenaline", "norepinephrine"},
      {"salbutamol", "albuterol"},
      {"lignocaine", "lidocaine"},
      {"frusemide", "furosemide"},
      {"rifampicin", "rifampin"},
      {"amoxycillin", "amoxicillin"},
      {"cephalexin", "cefalexin"},
      {"glibenclamide", "glyburide"},
      {"gliclazide", "gliclazide"},
      {"metamizole", "dipyrone"},
      {"pethidine", "meperidine"},
      {"thiopentone", "thiopental"},
      {"oestradiol", "estradiol"},
      {"beclometasone", "beclomethasone"},
      {"chlorphenamine", "chlorpheniramine"},
      {"dicyclomine", "dicycloverine"},
      {"trimethoprim", "trimethoprim"},
      {"phenobarbitone", "phenobarbital"},
  };
  return names;
}

// --- JSON as v2 reads it ----------------------------------------------------

json parsed(std::string_view body) { return json::parse(text::valid_utf8(body)); }

// `value or {}` in Python: null, false, 0, "", [] and {} all count as nothing.
bool is_nothing(const json& value) {
  if (value.is_null()) return true;
  if (value.is_boolean()) return !value.get<bool>();
  if (value.is_number()) return value.get<double>() == 0;
  if (value.is_string()) return value.get_ref<const std::string&>().empty();
  return value.empty();
}

// value.get(key), which only an object has.
const json& get(const json& value, const char* key) {
  static const json none;
  if (!value.is_object()) throw std::runtime_error("not an object");
  auto found = value.find(key);
  return found == value.end() ? none : *found;
}

// label.get(key, [""])[0]
std::string first_text(const json& label, const char* key) {
  if (!label.is_object()) throw std::runtime_error("not an object");
  auto found = label.find(key);
  if (found == label.end()) return "";
  return found->at(0).get<std::string>();
}

// --- Reading a label --------------------------------------------------------

struct Patterns {
  // "4 CONTRAINDICATIONS" and "Indications and Usage:" at the top of a section.
  Regex section_title{
      R"(^\s*(?:\d+(?:\.\d+)*\s+)?(?:indications?\s*(?:and|&)\s*usage|contraindications?)\b[\s:.]*)", true};
  // "( 4 , 5.1 )" and "[ see Warnings (5.1) ]" point to other parts of the leaflet.
  Regex cross_reference{
      R"(\s*(?:\[\s*see\b[^\]]*\]|\(\s*\d+(?:\.\d+)*(?:\s*,\s*\d+(?:\.\d+)*)*\s*\)))", true};
  Regex sentence_end{R"((?<=[a-z)\]]\.)\s+(?=[A-Z0-9]))"};
  Regex word{R"(\w+)"};
  Regex not_words{R"(\W*)"};
  Regex closing{R"([^\w\s]*)"};
  Regex combination{R"(,|\band\b|/)"};
};

const Patterns& patterns() {
  static const Patterns all;
  return all;
}

std::string untitled(const std::string& s) {
  return label_text::mark_references(patterns().section_title.replace(s, ""));
}

// The start of `s` up to its count-th word, with the signs that close it:
// \W*(?:\w+\W*?){count}(?!\w)[^\w\s]* in v2. That is written out because the
// count can be larger than a pattern may repeat.
std::string first_words(const std::string& s, size_t count) {
  const Patterns& p = patterns();
  Regex::Match match;
  size_t end = 0;
  if (count == 0) {
    p.not_words.match(s, match);
    end = match.end[0];
    if (end < s.size()) {
      if (end == 0) throw std::runtime_error("no such start");
      // A word follows, so the pattern gives back the last sign before it.
      do --end; while ((static_cast<unsigned char>(s[end]) & 0xC0) == 0x80);
    }
  } else {
    auto words = p.word.find_all(s);
    size_t letters = 0;
    for (const auto& word : words) letters += text::length(word.group(s, 0));
    // With too few words the pattern splits some, and still ends at the last.
    if (letters < count) throw std::runtime_error("no such start");
    end = words[std::min(count, words.size()) - 1].end[0];
  }
  p.closing.match(s, match, end);
  return s.substr(0, match.end[0]);
}

// Usage sections run to pages; the first sentence says what it is for.
std::string first_sentence(const std::string& s) {
  const Patterns& p = patterns();
  std::string plain = text::strip(p.cross_reference.replace(p.section_title.replace(s, ""), ""));
  // The same words, with the breaks between points.
  return first_words(untitled(s), p.word.find_all(p.sentence_end.before_first(plain)).size());
}

// A label for this ingredient alone, if there is one. openFDA also returns
// combination products, whose warnings belong to the other ingredient as much.
const json& best_label(const json& results, const std::string& generic_name) {
  if (!results.is_array() || results.empty()) throw std::runtime_error("no results");
  std::string wanted = text::lower(generic_name);
  auto rank = [&](const json& label) {
    if (!label.is_object()) throw std::runtime_error("not an object");
    std::string words;
    auto openfda = label.find("openfda");
    if (openfda != label.end()) {
      if (!openfda->is_object()) throw std::runtime_error("not an object");
      auto names = openfda->find("generic_name");
      if (names != openfda->end() && names->size() == 1) {
        words = text::lower(names->at(0).get<std::string>());
      }
    }
    bool alone = words.compare(0, wanted.size(), wanted) == 0 && !patterns().combination.contains(words);
    bool has_text = !is_nothing(get(label, "purpose")) || !is_nothing(get(label, "indications_and_usage"));
    return std::make_tuple(!alone, !has_text);
  };
  const json* best = &results[0];
  auto lowest = rank(*best);
  for (size_t i = 1; i < results.size(); ++i) {
    auto next = rank(results[i]);
    if (next < lowest) {
      lowest = next;
      best = &results[i];
    }
  }
  return *best;
}

std::optional<LabelInfo> label_from(const json& data, const std::string& generic_name) {
  try {
    const json& label = best_label(data.at("results"), generic_name);
    // Only over-the-counter labels have "purpose" and "do not use". Prescription
    // labels say the same under these other titles.
    std::string purpose = first_text(label, "purpose");
    if (purpose.empty()) purpose = first_sentence(first_text(label, "indications_and_usage"));
    std::string do_not_use = first_text(label, "do_not_use");
    if (do_not_use.empty()) do_not_use = untitled(first_text(label, "contraindications"));
    // Split before lowercasing: the capitals show where a point begins.
    return LabelInfo{generic_name, text::lower(label_text::points(purpose, generic_name)),
                     text::lower(label_text::points(do_not_use, generic_name))};
  } catch (const std::exception&) {
    return std::nullopt;
  }
}

// Report the medicine under the name on the packet.
void rename(LabelInfo& info, const std::string& from, const std::string& to) {
  for (std::string* value : {&info.generic_name, &info.purpose, &info.do_not_use}) {
    *value = text::replace_all(*value, text::lower(from), text::lower(to));
    *value = text::replace_all(*value, text::capitalize(from), text::capitalize(to));
    *value = text::replace_all(*value, text::upper(from), text::upper(to));
  }
}

}  // namespace

const char* to_string(LabelStatus status) {
  switch (status) {
    case LabelStatus::found: return "found";
    case LabelStatus::no_label: return "no_label";
    default: return "unreachable";
  }
}

std::optional<LabelInfo> read_label(std::string_view body, const std::string& generic_name) {
  try {
    return label_from(parsed(body), generic_name);
  } catch (const std::exception&) {
    return std::nullopt;
  }
}

// ---------------------------------------------------------------------------
// MemoryStore
// ---------------------------------------------------------------------------

std::optional<LabelInfo> MemoryStore::medicine(const std::string& name, bool any_version) {
  std::lock_guard<std::mutex> lock(mutex_);
  auto found = medicines_.find(name);
  if (found == medicines_.end() || (!any_version && found->second.version < kTextVersion)) {
    return std::nullopt;
  }
  return found->second.info;
}

void MemoryStore::save_medicine(const LabelInfo& info) {
  std::lock_guard<std::mutex> lock(mutex_);
  auto [at, is_new] = medicines_.try_emplace(info.generic_name, Medicine{info, kTextVersion});
  if (!is_new && at->second.version < kTextVersion) at->second = {info, kTextVersion};
}

std::optional<Synonym> MemoryStore::synonym(const std::string& name) {
  std::lock_guard<std::mutex> lock(mutex_);
  auto found = synonyms_.find(name);
  if (found == synonyms_.end()) return std::nullopt;
  return found->second;
}

void MemoryStore::save_synonym(const Synonym& synonym) {
  std::lock_guard<std::mutex> lock(mutex_);
  synonyms_[synonym.source_name] = synonym;
}

std::string MemoryStore::to_json() const {
  std::lock_guard<std::mutex> lock(mutex_);
  json medicines = json::array(), synonyms = json::array();
  for (const auto& [name, m] : medicines_) {
    medicines.push_back({{"generic_name", name},
                         {"purpose", m.info.purpose},
                         {"do_not_use", m.info.do_not_use},
                         {"text_version", m.version}});
  }
  for (const auto& [name, s] : synonyms_) {
    synonyms.push_back({{"source_name", name},
                        {"resolved_name", s.resolved_name},
                        {"rxcui", s.rxcui},
                        {"source", s.source}});
  }
  return json{{"medicines", medicines}, {"synonyms", synonyms}}.dump();
}

bool MemoryStore::from_json(std::string_view text) {
  std::unordered_map<std::string, Medicine> medicines;
  std::unordered_map<std::string, Synonym> synonyms;
  try {
    json data = parsed(text);
    for (const json& m : data.at("medicines")) {
      LabelInfo info{m.at("generic_name"), m.at("purpose"), m.at("do_not_use")};
      medicines.insert_or_assign(info.generic_name, Medicine{info, m.at("text_version").get<int>()});
    }
    for (const json& s : data.at("synonyms")) {
      Synonym synonym{s.at("source_name"), s.at("resolved_name"), s.at("rxcui"), s.at("source")};
      synonyms.insert_or_assign(synonym.source_name, synonym);
    }
  } catch (const std::exception&) {
    return false;
  }
  std::lock_guard<std::mutex> lock(mutex_);
  for (auto& [name, m] : medicines) medicines_.insert_or_assign(name, std::move(m));
  for (auto& [name, s] : synonyms) synonyms_.insert_or_assign(name, std::move(s));
  return true;
}

// ---------------------------------------------------------------------------
// LabelLookup
// ---------------------------------------------------------------------------

struct LabelLookup::Impl {
  enum class Step { concept_id, ingredient, properties, label, label_again };

  std::vector<std::string> names;
  LabelStore* store;
  std::vector<LabelResult> results;
  bool unreachable = false;
  std::optional<HttpRequest> pending;
  Step step = Step::label;
  std::string source_name, query_name, rxcui;  // of the medicine being looked up

  std::optional<LabelInfo> stored(const std::string& name, bool any_version) {
    try {
      return store->medicine(name, any_version);
    } catch (const std::exception&) {
      return std::nullopt;
    }
  }

  // Text saved by an older version is better than none.
  LabelResult outdated(const std::string& name) {
    auto info = stored(name, true);
    return info ? LabelResult{LabelStatus::found, info} : LabelResult{LabelStatus::unreachable, {}};
  }

  // Goes on to the next name that needs a request.
  void advance() {
    pending.reset();
    while (!pending && results.size() < names.size()) {
      const std::string& name = names[results.size()];
      if (auto info = stored(name, false)) {
        results.push_back({LabelStatus::found, info});
      } else if (unreachable) {
        results.push_back(outdated(name));  // each attempt can take ten seconds
      } else {
        start(name);
      }
    }
  }

  void start(const std::string& name) {
    source_name = query_name = text::lower(text::strip(name));
    if (source_name.empty()) return ask_for_label();
    auto known = inn_to_usan().find(source_name);
    if (known != inn_to_usan().end()) {
      query_name = known->second;
      return ask_for_label();
    }
    std::optional<Synonym> synonym;
    try {
      synonym = store->synonym(source_name);
    } catch (const std::exception&) {
    }
    if (synonym) {
      source_name = synonym->source_name;
      query_name = synonym->resolved_name;
      return ask_for_label();
    }
    step = Step::concept_id;
    pending = HttpRequest{std::string(kRxNav) + "/rxcui.json?name=" + text::quote_plus(source_name) +
                              "&search=2", kRxNavTimeout, 0};
  }

  void ask_for_label() {
    step = Step::label;
    // The quotes are written as %22, which not every HTTP library does itself.
    pending = HttpRequest{kFda + ("%22" + text::quote(query_name)) + "%22&limit=3", kFdaTimeout, 0};
  }

  void finish(LabelStatus status, std::optional<LabelInfo> info = std::nullopt) {
    const std::string& name = names[results.size()];
    LabelResult result{status, std::move(info)};
    if (result.info) {
      try {
        store->save_medicine(*result.info);
      } catch (const std::exception&) {
      }
    } else if (status == LabelStatus::unreachable) {
      result = outdated(name);
    }
    unreachable = result.status == LabelStatus::unreachable;
    results.push_back(std::move(result));
    advance();
  }

  void resolved(const std::string& ingredient) {
    query_name = text::lower(ingredient);
    try {
      store->save_synonym({source_name, query_name, rxcui, "rxnorm"});
    } catch (const std::exception&) {
    }
    ask_for_label();
  }

  // The answer of RxNav, or null for any failure.
  static json rxnav(const HttpAnswer& answer) {
    if (answer.outcome != HttpAnswer::Outcome::response || answer.status != 200) return nullptr;
    try {
      return parsed(answer.body);
    } catch (const json::exception&) {
      return nullptr;
    }
  }

  void on_concept(const json& data) {
    std::string id;
    if (!is_nothing(data)) {
      const json& group = get(data, "idGroup");
      if (!is_nothing(group)) {
        const json& ids = get(group, "rxnormId");
        if (!is_nothing(ids) && !ids.at(0).is_null()) id = ids.at(0).get<std::string>();
      }
    }
    if (id.empty()) return ask_for_label();
    rxcui = id;
    step = Step::ingredient;
    pending = HttpRequest{std::string(kRxNav) + "/rxcui/" + rxcui + "/related.json?tty=IN", kRxNavTimeout, 0};
  }

  void on_ingredient(const json& data) {
    if (!is_nothing(data)) {
      const json& related = get(data, "relatedGroup");
      if (!is_nothing(related)) {
        const json& groups = get(related, "conceptGroup");
        if (!is_nothing(groups)) {
          for (const json& group : groups) {
            const json& concepts = get(group, "conceptProperties");
            if (is_nothing(concepts)) continue;
            for (const json& one : concepts) {
              const json& name = get(one, "name");
              if (!is_nothing(name)) return resolved(name.get<std::string>());
            }
          }
        }
      }
    }
    step = Step::properties;
    pending = HttpRequest{std::string(kRxNav) + "/rxcui/" + rxcui + "/properties.json", kRxNavTimeout, 0};
  }

  void on_properties(const json& data) {
    if (!is_nothing(data)) {
      const json& properties = get(data, "properties");
      if (!is_nothing(properties)) {
        const json& name = get(properties, "name");
        if (!is_nothing(name)) return resolved(name.get<std::string>());
      }
    }
    ask_for_label();
  }

  void on_label(const HttpAnswer& answer) {
    using Outcome = HttpAnswer::Outcome;
    bool failed = answer.outcome == Outcome::failed ||
                  (answer.outcome == Outcome::response && answer.status >= 500);
    if (failed && step == Step::label) {
      // Tried twice when the first failure was quick. A timeout is not repeated:
      // someone is waiting, and it has already cost them ten seconds.
      step = Step::label_again;
      pending->delay_ms = kRetryDelay;
      return;
    }
    if (answer.outcome != Outcome::response) return finish(LabelStatus::unreachable);
    if (answer.status != 200) {
      // 404 is openFDA's answer for "no such label". Anything else is the service
      // failing, or refusing us for asking too often.
      return finish(answer.status == 404 ? LabelStatus::no_label : LabelStatus::unreachable);
    }
    auto info = label_from(parsed(answer.body), query_name);
    if (!info) return finish(LabelStatus::no_label);
    if (source_name != query_name) rename(*info, query_name, source_name);
    finish(LabelStatus::found, std::move(info));
  }
};

LabelLookup::LabelLookup(std::vector<std::string> names, LabelStore& store) : impl_(new Impl) {
  impl_->names = std::move(names);
  impl_->store = &store;
  impl_->advance();
}

LabelLookup::~LabelLookup() = default;
LabelLookup::LabelLookup(LabelLookup&&) noexcept = default;
LabelLookup& LabelLookup::operator=(LabelLookup&&) noexcept = default;

const HttpRequest* LabelLookup::next() const { return impl_->pending ? &*impl_->pending : nullptr; }
const std::vector<std::string>& LabelLookup::names() const { return impl_->names; }
const std::vector<LabelResult>& LabelLookup::results() const { return impl_->results; }

void LabelLookup::answer(const HttpAnswer& answer) {
  if (!impl_->pending) return;
  try {
    switch (impl_->step) {
      case Impl::Step::concept_id: return impl_->on_concept(Impl::rxnav(answer));
      case Impl::Step::ingredient: return impl_->on_ingredient(Impl::rxnav(answer));
      case Impl::Step::properties: return impl_->on_properties(Impl::rxnav(answer));
      default: return impl_->on_label(answer);
    }
  } catch (const std::exception&) {
    // An answer of an unexpected shape says nothing about the medicine.
    impl_->finish(LabelStatus::unreachable);
  }
}

}  // namespace medrec
