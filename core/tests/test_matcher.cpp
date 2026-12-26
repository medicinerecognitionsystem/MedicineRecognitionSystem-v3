// From v2's tests/test_medicine_matcher.py, on the lists that are shipped.
#include <fstream>
#include <iterator>

#include "check.h"
#include "label_words.h"
#include "matcher.h"

using medrec::MedicineMatcher;
using Strings = std::vector<std::string>;

static std::string file(const std::string& name) {
  std::ifstream in(std::string(MEDREC_ROOT) + "/data/" + name, std::ios::binary);
  return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

static const MedicineMatcher& matcher() {
  static const MedicineMatcher shipped = [] {
    std::string a = file("ingredients.txt"), b = file("ingredients_extra.txt"), c = file("brands_nepal.csv");
    return MedicineMatcher({a, b}, c);
  }();
  return shipped;
}

static Strings names(const Strings& lines) {
  Strings out;
  for (const auto& match : matcher().read(lines).matches) out.push_back(match.name);
  return out;
}

TEST(an_amount_is_not_part_of_the_name) {
  auto matches = matcher().read({"ibuprofen 400mg"}).matches;
  CHECK_EQ(matches.size(), size_t{1});
  CHECK_EQ(matches.at(0).name, std::string("ibuprofen"));
}

TEST(names_v1_missed) {
  CHECK_EQ(names({"Paracetamol Tablets"}), Strings{"paracetamol"});
  CHECK_EQ(names({"Azithromycin Tablets IP"}), Strings{"azithromycin"});
  CHECK_EQ(names({"levocetirizine"}), Strings{"levocetirizine"});
  CHECK_EQ(names({"aceclofenac"}), Strings{"aceclofenac"});
}

TEST(a_name_read_correctly_is_never_its_neighbour) {
  for (const char* name : {"omeprazole", "esomeprazole", "prednisone", "prednisolone", "cetirizine",
                           "levocetirizine", "hydroxyzine", "hydralazine", "chlorpromazine", "chlorpropamide",
                           "ofloxacin", "levofloxacin", "clonidine", "clonazepam"}) {
    CHECK_EQ(names({name}), Strings{name});
  }
}

TEST(a_name_between_two_medicines_is_uncertain) {
  MedicineMatcher two({"cefoxatine\ncefuxatine\n"}, "");
  auto reading = two.read({"cefaxatine"});
  CHECK(reading.matches.empty());
  CHECK_EQ(reading.uncertain.at(0).candidates, Strings{"cefoxatine", "cefuxatine"});
}

TEST(a_clear_line_settles_an_uncertain_one) {
  MedicineMatcher two({"cefoxatine\ncefuxatine\n"}, "");
  auto reading = two.read({"cefaxatine", "cefoxatine"});
  CHECK_EQ(reading.matches.size(), size_t{1});
  CHECK_EQ(reading.matches.at(0).name, std::string("cefoxatine"));
  CHECK(reading.uncertain.empty());
}

TEST(a_glued_word_is_never_cut_down_to_another_medicine) { CHECK_EQ(names({"xyzcetirizine"}), Strings{}); }

TEST(a_misread_letter_lowers_the_confidence) {
  auto match = matcher().read({"paracetamo1 500 mg"}).matches.at(0);
  CHECK_EQ(match.name, std::string("paracetamol"));
  CHECK(match.confidence >= 85 && match.confidence < 100);
}

TEST(lost_spaces) {
  auto match = matcher().read({"ParacetamolTabletsIP500mg"}).matches.at(0);
  CHECK_EQ(match.name, std::string("paracetamol"));
}

TEST(two_medicines_on_a_line) {
  auto matches = matcher().read({"Ibuprofen 400 mg and Paracetamol Tablets"}).matches;
  CHECK_EQ(matches.size(), size_t{2});
  CHECK_EQ(matches.at(0).name, std::string("ibuprofen"));
  CHECK_EQ(matches.at(1).name, std::string("paracetamol"));
}

TEST(repeats_are_reported_once) {
  auto matches = matcher().read({"Paracetamol", "Paracetamol 500 mg", "paracetamol"}).matches;
  CHECK_EQ(matches.size(), size_t{1});
}

TEST(spellings_of_one_medicine_agree) { CHECK_EQ(names({"Amoxycillin", "Amoxicillin"}), Strings{"amoxicillin"}); }

TEST(a_salt_alone_is_not_a_medicine) {
  CHECK_EQ(names({"Diclofenac Potassium"}), Strings{"diclofenac"});
  CHECK_EQ(names({"sodium chloride"}), Strings{"sodium chloride"});
}

TEST(ordinary_label_text_names_nothing) {
  for (const char* line : {"Store below 25\u00b0C, protect from light", "Keep out of reach of children",
                           "Manufactured in Nepal by", "Batch No. 1234 Exp. 05/2027", "Aluminium tube",
                           "Tablets", "", "   "}) {
    auto reading = matcher().read({line});
    CHECK(reading.matches.empty() && reading.uncertain.empty());
  }
}

TEST(tablet_colours_are_not_medicines) {
  CHECK_EQ(names({"Pantoprazole 40 mg", "Colours: Titanium Dioxde IP, Iron Oxide Yellow", "Ferric Oxide USP-NF"}),
           Strings{"pantoprazole"});
}

TEST(the_salt_of_another_medicine_is_not_one) {
  CHECK_EQ(names({"Atorvastatin Calcium Tablets"}), Strings{"atorvastatin"});
  CHECK_EQ(names({"calcium carbonate"}), Strings{"calcium carbonate"});
  CHECK_EQ(names({"Ferrous Sulphate"}), Strings{"ferrous sulfate"});
}

TEST(vitamins_need_their_letter) {
  CHECK(names({"Vitamins and minerals for you"}) != Strings{"vitamine"});
  CHECK_EQ(names({"Vitamin-E Capsules"}), Strings{"vitamin e"});
}

TEST(a_brand_gives_its_ingredients) {
  auto matches = matcher().read({"Cetamol 500"}).matches;
  CHECK_EQ(matches.size(), size_t{1});
  CHECK_EQ(matches.at(0).name, std::string("paracetamol"));
  CHECK_EQ(matches.at(0).matched_by, std::string("brand"));
  CHECK_EQ(names({"Silvaderm"}), Strings{"silver sulfadiazine", "chlorhexidine"});
}

TEST(a_printed_ingredient_wins_over_a_brand) {
  auto matches = matcher().read({"Cetamol", "Ibuprofen Tablets"}).matches;
  CHECK_EQ(matches.size(), size_t{1});
  CHECK_EQ(matches.at(0).name, std::string("ibuprofen"));
  CHECK_EQ(matches.at(0).matched_by, std::string("ingredient"));
}

TEST(a_brand_must_be_spelled_exactly_and_stand_alone) {
  CHECK_EQ(names({"Cetamoll"}), Strings{});
  CHECK_EQ(names({"ask for cetamol today please"}), Strings{});
}

TEST(amounts_are_set_aside) {
  for (const char* amount : {"500mg", "0.5 mg", "12,5 mg", "1% w/w", "125 mg/5 ml", "250 \u00b5g", "60 ml", "400 mg + 325 mg"}) {
    std::string line = std::string("Ibuprofen ") + amount;
    CHECK_EQ(names({line}), Strings{"ibuprofen"});
    CHECK_EQ(medrec::words_in(line).at(0), std::string("ibuprofen"));
  }
  CHECK_EQ(medrec::words_in("Ibuprofen 125 mg/5 ml"), Strings{"ibuprofen"});
  CHECK_EQ(medrec::words_in("10 tablets"), (Strings{"10", "tablets"}));
}

TEST(accents_and_trademarks_go) {
  CHECK_EQ(medrec::words_in("Parac\u00e9tamol\u00ae 500 mg"), Strings{"paracetamol"});
}
