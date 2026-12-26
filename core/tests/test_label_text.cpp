// From v2's tests/test_label_text.py. The texts are what openFDA answered on
// 2026-12-23, shortened where marked, unless noted.
#include <algorithm>

#include "check.h"
#include "label_text.h"
#include "medrec/core.h"
#include "text.h"

using Strings = std::vector<std::string>;

static Strings lines(const std::string& text, const std::string& name = "amlodipine") {
  using namespace medrec::label_text;
  return medrec::text::split(points(mark_references(text), name), '\n');
}

static auto lines_with(const Strings& all, const std::string& part) {
  return std::count_if(all.begin(), all.end(),
                       [&](const std::string& line) { return line.find(part) != std::string::npos; });
}

TEST(amlodipine_warning_is_said_once) {
  std::string full = "Amlodipine besylate tablets are contraindicated in patients with known sensitivity to amlodipine.";
  CHECK_EQ(lines("Known sensitivity to amlodipine ( 4 ) " + full), Strings{full});
  CHECK_EQ(lines(full + " \u2022 Known sensitivity to amlodipine ()"), Strings{full});
}

TEST(bullets_become_new_lines) {
  for (std::string bullet : {"\u2022", "\u25a0", "\u25cf", "\u043e", "\uf06e", "\u00b7", "o"}) {
    CHECK_EQ(lines("for the treatment of: " + bullet + " Hypertension ( 1.1 ) " + bullet + " Angina"),
             Strings{"for the treatment of:", "Hypertension", "Angina"});
  }
}

TEST(letters_and_signs_that_are_not_bullets_stay) {
  for (std::string text : {"beta 2 -adrenergic agonist", "vitamin o complex", "\u22652 mg/L * a note"}) {
    CHECK_EQ(lines(text), Strings{text});
  }
}

TEST(over_the_counter_warnings_without_any_mark_are_separated) {
  CHECK_EQ(lines("Do not use if you are allergic to acetaminophen or any of the inactive ingredients in "
                 "this product with any other drug containing acetaminophen (prescription or "
                 "nonprescription). If you are not sure whether a drug contains acetaminophen, ask a "
                 "doctor or pharmacist."),
           Strings{"Do not use if you are allergic to acetaminophen or any of the inactive ingredients in "
                   "this product",
                   "with any other drug containing acetaminophen (prescription or nonprescription). If you "
                   "are not sure whether a drug contains acetaminophen, ask a doctor or pharmacist."});
  CHECK_EQ(lines("Do not use \u2022 if you have ever had an allergic reaction to ibuprofen or any other pain "
                 "reliever/fever reducer \u2022 right before or after heart surgery"),
           Strings{"Do not use if you have ever had an allergic reaction to ibuprofen or any other pain "
                   "reliever/fever reducer",
                   "right before or after heart surgery"});
}

TEST(an_unfinished_line_is_not_broken) {
  for (std::string text : {"Do not use this product if you have ever had an allergic reaction to it",
                           "Do not use together with any other drug containing aspirin",
                           "Do not use in patients with ( 5.1 ) Addison's disease"}) {
    CHECK_EQ(lines(text).size(), size_t{1});
  }
}

TEST(a_summary_after_the_full_list_is_left_out) {
  CHECK_EQ(lines("Metformin hydrochloride tablets are contraindicated in patients with: Severe renal "
                 "impairment [see Warnings and Precautions (5.1)]. Hypersensitivity to metformin. "
                 "Severe renal impairment ( 4 , 5.1 ) Hypersensitivity to metformin ( 4 )", "metformin"),
           Strings{"Metformin hydrochloride tablets are contraindicated in patients with:",
                   "Severe renal impairment.", "Hypersensitivity to metformin."});
}

TEST(what_only_looks_like_a_repeat_stays) {
  // Made up: each would lose or change a warning.
  CHECK_EQ(lines("Known sensitivity to amlodipine or eggs ( 4 ) Amlodipine tablets are "
                 "contraindicated in patients with known sensitivity to amlodipine.").size(), size_t{2});
  CHECK_EQ(lines("Asthma ( 4 ) In children, amlodipine is contraindicated in patients with asthma.").size(),
           size_t{2});
  CHECK_EQ(lines_with(lines("Contraindicated in adults with: \u2022 Asthma \u2022 Gout "
                            "Contraindicated in children with: \u2022 Gout \u2022 Asthma ( 4 )"), "Asthma"), 2);
  // From hydrocortisone: the advice belongs to each point.
  CHECK_EQ(lines_with(lines("Do not use \u2022 in the genital area. Consult a doctor. "
                            "\u2022 for diaper rash. Consult a doctor.", "hydrocortisone"), "Consult"), 2);
}

TEST(no_word_is_lost_or_changed) {
  std::string text =
      "Do not use if you have trouble or pain swallowing food, vomiting with blood, or bloody or "
      "black stools. These may be signs of a serious condition. See your doctor. with other acid reducers";
  CHECK_EQ(medrec::text::join(lines(text, "famotidine"), " "), text);
  CHECK_EQ(medrec::text::join(lines(text), " "), text);
}

TEST(the_answer_has_a_capital_on_each_line) {
  CHECK_EQ(medrec::capitalized("do not use if a\nright before b"), std::string("Do not use if a\nRight before b"));
  CHECK_EQ(medrec::capitalized(""), std::string());
}
