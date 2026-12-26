// From v2's tests/test_fda_client.py, test_synonym_resolver.py and
// test_drug_information.py. No network: the tests answer the requests.
#include <map>
#include <nlohmann/json.hpp>
#include <stdexcept>

#include "check.h"
#include "medrec/labels.h"

using namespace medrec;
using nlohmann::json;
using Strings = std::vector<std::string>;

namespace {

const LabelInfo kIbuprofen{"ibuprofen", "pain reliever", "if allergic to nsaids"};
const json kPayload = {{"results", {{{"purpose", {"Pain reliever/fever reducer"}},
                                     {"do_not_use", {"Do not use with other drugs containing NSAIDs"}}}}}};
const json kConcept = {{"idGroup", {{"rxnormId", {"161"}}}}};
const json kIngredient = json::parse(
    R"({"relatedGroup":{"conceptGroup":[{"tty":"IN","conceptProperties":[{"rxcui":"161","name":"acetaminophen"}]}]}})");

HttpAnswer ok(const json& body) { return HttpAnswer::response(200, body.dump()); }

// Answers by a part of the address; 404 for anything else.
struct Web {
  std::map<std::string, HttpAnswer> pages;
  std::vector<HttpRequest> asked;

  std::vector<LabelResult> look_up(const Strings& names, LabelStore& store) {
    LabelLookup lookup(names, store);
    while (const HttpRequest* request = lookup.next()) {
      if (asked.size() > 50) throw std::runtime_error("does not end");
      asked.push_back(*request);
      HttpAnswer answer = HttpAnswer::response(404, "{}");
      for (const auto& [part, page] : pages) {
        if (request->url.find(part) != std::string::npos) answer = page;
      }
      lookup.answer(answer);
    }
    return lookup.results();
  }
  LabelResult look_up(const std::string& name) {
    MemoryStore store;
    return look_up(Strings{name}, store).at(0);
  }
  size_t asked_for(const std::string& part) const {
    size_t n = 0;
    for (const auto& request : asked) n += request.url.find(part) != std::string::npos;
    return n;
  }
};

std::string status(const LabelResult& result) { return to_string(result.status); }
Strings statuses(const std::vector<LabelResult>& results) {
  Strings out;
  for (const auto& result : results) out.push_back(status(result));
  return out;
}

struct BrokenStore : LabelStore {
  std::optional<LabelInfo> medicine(const std::string&, bool) override { throw std::runtime_error("disk full"); }
  void save_medicine(const LabelInfo&) override { throw std::runtime_error("disk full"); }
  std::optional<Synonym> synonym(const std::string&) override { throw std::runtime_error("disk full"); }
  void save_synonym(const Synonym&) override { throw std::runtime_error("disk full"); }
};

// A store holding text of version 0, as an update of the app would find it.
void put_old_text(MemoryStore& store) {
  store.from_json(R"({"medicines":[{"generic_name":"ibuprofen","purpose":"old text",
      "do_not_use":"old warning","text_version":0}],"synonyms":[]})");
}

}  // namespace

// --- openFDA ----------------------------------------------------------------

TEST(returns_the_label_in_lowercase) {
  Web web{{{"api.fda.gov", ok(kPayload)}}, {}};
  auto result = web.look_up("ibuprofen");
  CHECK_EQ(status(result), std::string("found"));
  CHECK_EQ(result.info->generic_name, std::string("ibuprofen"));
  CHECK_EQ(result.info->purpose, std::string("pain reliever/fever reducer"));
  CHECK_EQ(result.info->do_not_use, std::string("do not use with other drugs containing nsaids"));
}

TEST(the_requests_and_their_order) {
  Web web{{{"api.fda.gov", ok(kPayload)}}, {}};
  web.look_up("folic acid");
  CHECK_EQ(web.asked.size(), size_t{2});
  CHECK_EQ(web.asked.at(0).url, std::string("https://rxnav.nlm.nih.gov/REST/rxcui.json?name=folic+acid&search=2"));
  CHECK_EQ(web.asked.at(0).timeout_ms, 5000);
  CHECK_EQ(web.asked.at(1).url, std::string("https://api.fda.gov/drug/label.json?search=openfda.generic_name:"
                                            "%22folic%20acid%22&limit=3"));
  CHECK_EQ(web.asked.at(1).timeout_ms, 10000);
}

TEST(paracetamol_is_asked_for_as_acetaminophen_and_renamed_back) {
  for (const char* name : {"paracetamol", "Paracetamol", "  PARACETAMOL "}) {
    Web web{{{"api.fda.gov", ok({{"results", {{{"purpose", {"Acetaminophen is a pain reliever"}},
                                               {"do_not_use", {"with other ACETAMINOPHEN products"}}}}}})}}, {}};
    auto result = web.look_up(name);
    CHECK_EQ(web.asked.size(), size_t{1});  // an override costs no request
    CHECK(web.asked.at(0).url.find("%22acetaminophen%22") != std::string::npos);
    CHECK_EQ(result.info->generic_name, std::string("paracetamol"));
    CHECK_EQ(result.info->purpose, std::string("paracetamol is a pain reliever"));
    CHECK_EQ(result.info->do_not_use, std::string("with other paracetamol products"));
  }
}

TEST(acetaminophen_is_not_renamed) {
  Web web{{{"api.fda.gov", ok(kPayload)}}, {}};
  CHECK_EQ(web.look_up("acetaminophen").info->generic_name, std::string("acetaminophen"));
}

TEST(http_statuses) {
  for (auto [code, expected] : std::map<int, std::string>{
           {200, "found"}, {404, "no_label"}, {429, "unreachable"}, {500, "unreachable"}, {301, "unreachable"}}) {
    Web web{{{"api.fda.gov", HttpAnswer::response(code, kPayload.dump())}}, {}};
    auto result = web.look_up("ibuprofen");
    CHECK_EQ(status(result), expected);
    CHECK_EQ(result.info.has_value(), code == 200);
    CHECK_EQ(web.asked_for("api.fda.gov"), size_t(code >= 500 ? 2 : 1));
  }
}

TEST(a_failed_connection_is_tried_twice) {
  Web web{{{"api.fda.gov", HttpAnswer::failed()}}, {}};
  CHECK_EQ(status(web.look_up("ibuprofen")), std::string("unreachable"));
  CHECK_EQ(web.asked_for("api.fda.gov"), size_t{2});
  CHECK_EQ(web.asked.at(1).delay_ms, 0);
  CHECK_EQ(web.asked.at(2).delay_ms, 500);
}

TEST(the_second_try_can_succeed) {
  MemoryStore store;
  LabelLookup lookup({"paracetamol"}, store);
  lookup.answer(HttpAnswer::response(503, ""));
  CHECK(lookup.results().empty());
  lookup.answer(ok(kPayload));
  CHECK(lookup.next() == nullptr);
  CHECK_EQ(status(lookup.results().at(0)), std::string("found"));
}

TEST(a_timeout_is_not_repeated) {
  Web web{{{"api.fda.gov", HttpAnswer::timeout()}}, {}};
  CHECK_EQ(status(web.look_up("ibuprofen")), std::string("unreachable"));
  CHECK_EQ(web.asked_for("api.fda.gov"), size_t{1});
}

TEST(answers_without_a_label) {
  for (const char* body : {R"({"results": []})", R"({"error": "NOT_FOUND"})", R"({"results": [{"purpose": []}]})"}) {
    Web web{{{"api.fda.gov", HttpAnswer::response(200, body)}}, {}};
    CHECK_EQ(status(web.look_up("ibuprofen")), std::string("no_label"));
  }
  Web web{{{"api.fda.gov", HttpAnswer::response(200, "<html>")}}, {}};
  CHECK_EQ(status(web.look_up("ibuprofen")), std::string("unreachable"));
}

TEST(missing_fields_are_empty) {
  Web web{{{"api.fda.gov", HttpAnswer::response(200, R"({"results": [{}]})")}}, {}};
  auto result = web.look_up("ibuprofen");
  CHECK_EQ(status(result), std::string("found"));
  CHECK_EQ(result.info->purpose + result.info->do_not_use, std::string());
}

TEST(prefers_the_label_of_this_ingredient_alone) {
  json both = {{"purpose", {"pain reliever, nasal decongestant"}},
               {"openfda", {{"generic_name", {"IBUPROFEN AND PSEUDOEPHEDRINE"}}}}};
  json alone = {{"purpose", {"pain reliever"}}, {"openfda", {{"generic_name", {"IBUPROFEN"}}}}};
  auto info = read_label(json{{"results", {both, alone}}}.dump(), "ibuprofen");
  CHECK_EQ(info->purpose, std::string("pain reliever"));
}

TEST(prescription_labels_use_their_own_sections) {
  json label = {{"indications_and_usage",
                 {"1 INDICATIONS AND USAGE Ibuprofen is indicated for arthritis. It is also used."}},
                {"contraindications",
                 {"4 CONTRAINDICATIONS Known hypersensitivity [ see Warnings (5.1) ]. Asthma ( 4 , 5.1 )."}}};
  auto info = read_label(json{{"results", {label}}}.dump(), "ibuprofen");
  CHECK_EQ(info->purpose, std::string("ibuprofen is indicated for arthritis."));
  // A warning is never shortened.
  CHECK_EQ(info->do_not_use, std::string("known hypersensitivity.\nasthma."));
}

// --- US names ---------------------------------------------------------------

TEST(names_are_resolved_through_rxnorm) {
  MemoryStore store;
  Web web{{{"/rxcui.json", ok(kConcept)}, {"/related.json", ok(kIngredient)}, {"api.fda.gov", ok(kPayload)}}, {}};
  auto result = web.look_up({"acetaminofen"}, store).at(0);
  CHECK_EQ(result.info->generic_name, std::string("acetaminofen"));
  CHECK_EQ(web.asked.size(), size_t{3});
  CHECK(web.asked.at(0).url.find("&search=2") != std::string::npos);
  CHECK_EQ(web.asked.at(1).url, std::string("https://rxnav.nlm.nih.gov/REST/rxcui/161/related.json?tty=IN"));
  CHECK(web.asked.at(2).url.find("%22acetaminophen%22") != std::string::npos);
  auto saved = store.synonym("acetaminofen");
  CHECK_EQ(saved->resolved_name, std::string("acetaminophen"));
  CHECK_EQ(saved->rxcui, std::string("161"));
  CHECK_EQ(saved->source, std::string("rxnorm"));
}

TEST(the_concepts_own_name_is_used_without_an_ingredient) {
  Web web{{{"/rxcui.json", ok(kConcept)},
           {"/related.json", HttpAnswer::response(200, R"({"relatedGroup":{"conceptGroup":[]}})")},
           {"/properties.json", HttpAnswer::response(200, R"({"properties":{"name":"Acetaminophen"}})")},
           {"api.fda.gov", ok(kPayload)}}, {}};
  web.look_up("xyz");
  CHECK_EQ(web.asked.size(), size_t{4});
  CHECK(web.asked.at(3).url.find("%22acetaminophen%22") != std::string::npos);
}

TEST(an_unknown_or_failing_rxnorm_leaves_the_name) {
  for (const HttpAnswer& page : {HttpAnswer::response(200, R"({"idGroup":{}})"), HttpAnswer::response(503, "{}"),
                                 HttpAnswer::response(200, "<html>not json</html>"), HttpAnswer::failed(),
                                 HttpAnswer::timeout()}) {
    MemoryStore store;
    Web web{{{"rxnav", page}, {"api.fda.gov", ok(kPayload)}}, {}};
    auto result = web.look_up({"notadrug"}, store).at(0);
    CHECK_EQ(web.asked.size(), size_t{2});
    CHECK(web.asked.at(1).url.find("%22notadrug%22") != std::string::npos);
    CHECK_EQ(result.info->generic_name, std::string("notadrug"));
    CHECK(!store.synonym("notadrug"));  // not remembered
  }
}

TEST(a_resolved_name_is_not_asked_for_again) {
  MemoryStore store;
  store.save_synonym({"acetaminofen", "acetaminophen", "161", "rxnorm"});
  Web web{{{"api.fda.gov", ok(kPayload)}}, {}};
  web.look_up({"acetaminofen"}, store);
  CHECK_EQ(web.asked.size(), size_t{1});
}

// --- Several medicines, and what is remembered -------------------------------

TEST(a_label_is_fetched_once) {
  MemoryStore store;
  Web web{{{"api.fda.gov", ok(kPayload)}}, {}};
  web.look_up({"paracetamol"}, store);
  CHECK_EQ(status(web.look_up({"paracetamol"}, store).at(0)), std::string("found"));
  CHECK_EQ(web.asked.size(), size_t{1});
}

TEST(a_missing_label_is_not_remembered) {
  MemoryStore store;
  Web web;
  web.look_up({"paracetamol"}, store);
  web.look_up({"paracetamol"}, store);
  CHECK_EQ(web.asked.size(), size_t{2});
}

TEST(saving_again_does_not_overwrite) {
  MemoryStore store;
  store.save_medicine(kIbuprofen);
  store.save_medicine({"ibuprofen", "changed", "changed"});
  CHECK_EQ(store.medicine("ibuprofen", false)->purpose, std::string("pain reliever"));
  CHECK(!store.medicine("Ibuprofen", false));
}

TEST(one_result_per_name_in_order) {
  MemoryStore store;
  store.save_medicine(kIbuprofen);
  Web web;
  auto results = web.look_up({"unobtainium", "ibuprofen"}, store);
  CHECK_EQ(statuses(results), Strings{"no_label", "found"});
  CHECK_EQ(results.at(1).info->generic_name, std::string("ibuprofen"));
  CHECK_EQ(web.look_up(Strings{}, store).size(), size_t{0});
}

TEST(an_unreachable_service_is_asked_once) {
  MemoryStore store;
  store.save_medicine(kIbuprofen);
  Web web{{{"api.fda.gov", HttpAnswer::timeout()}, {"rxnav", HttpAnswer::timeout()}}, {}};
  auto results = web.look_up({"aspirin", "ibuprofen", "cetirizine"}, store);
  CHECK_EQ(statuses(results), Strings{"unreachable", "found", "unreachable"});
  CHECK_EQ(web.asked_for("api.fda.gov"), size_t{1});
}

TEST(old_text_is_looked_up_again_once) {
  MemoryStore store;
  put_old_text(store);
  Web web{{{"api.fda.gov", ok(kPayload)}}, {}};
  for (int i = 0; i < 2; ++i) {
    CHECK_EQ(web.look_up({"ibuprofen"}, store).at(0).info->purpose, std::string("pain reliever/fever reducer"));
  }
  CHECK_EQ(web.asked_for("api.fda.gov"), size_t{1});
}

TEST(old_text_is_shown_when_the_service_is_down) {
  MemoryStore store;
  put_old_text(store);
  Web web{{{"api.fda.gov", HttpAnswer::failed()}}, {}};
  auto results = web.look_up({"ibuprofen", "aspirin", "ibuprofen"}, store);
  CHECK_EQ(statuses(results), Strings{"found", "unreachable", "found"});
  CHECK_EQ(results.at(0).info->do_not_use, std::string("old warning"));
}

TEST(a_broken_store_does_not_break_the_lookup) {
  BrokenStore store;
  Web web{{{"api.fda.gov", ok(kPayload)}}, {}};
  CHECK_EQ(statuses(web.look_up({"paracetamol", "ibuprofen"}, store)), Strings{"found", "found"});
}

TEST(the_store_survives_being_written_out) {
  MemoryStore store, copy;
  store.save_medicine(kIbuprofen);
  store.save_synonym({"a", "b", "1", "rxnorm"});
  CHECK(copy.from_json(store.to_json()));
  CHECK_EQ(copy.medicine("ibuprofen", false)->do_not_use, kIbuprofen.do_not_use);
  CHECK_EQ(copy.synonym("a")->resolved_name, std::string("b"));
  CHECK(!copy.from_json("{\"medicines\": 1}"));
  CHECK(!copy.from_json("nonsense"));
  CHECK(copy.medicine("ibuprofen", false).has_value());
}
