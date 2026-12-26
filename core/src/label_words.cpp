#include "label_words.h"

#include <algorithm>
#include <unordered_set>

#include "text.h"

namespace medrec {

namespace {

const std::unordered_set<std::string>& set_aside() {
  static const std::unordered_set<std::string> words = [] {
    std::unordered_set<std::string> all;
    for (const char* list : {
             // Dosage forms
             "tablet tablets tab tabs caplet caplets capsule capsules cap caps syrup suspension "
             "injection infusion cream ointment gel lotion drop drops solution powder sachet "
             "sachets spray inhaler suppository suppositories granules elixir expectorant "
             "comprime comprimes gelule gelules sirop creme pommade gouttes injectable sterile "
             "eye ear nasal oral topical ophthalmic vial ampoule ampoules strip strips",
             // Fillers
             "ip bp usp ep ph eur np inn nf hydrochloride hcl dihydrochloride hydrobromide hbr "
             "maleate sodium potassium calcium trihydrate dihydrate monohydrate hemihydrate "
             "anhydrous hydrate besylate besilate mesylate tartrate bitartrate succinate "
             "fumarate phosphate sulphate sulfate citrate acetate nitrate bromide chloride "
             "propionate valerate stearate oxalate tromethamine magnesium proxetil axetil "
             "medoxomil potassique sodique chlorhydrate dispersible effervescent chewable film "
             "coated uncoated enteric gastro resistant sustained extended prolonged modified "
             "delayed release sr er xr cr mr dt md od ds forte plus paediatric pediatric "
             "infant children adult for use only each contains containing composition equivalent "
             "to and with of the as in eq per base strength pellets excipients qs q s "
             "de et la le pour contient"}) {
      for (std::string& word : text::split_whitespace(list)) all.insert(std::move(word));
    }
    return all;
  }();
  return words;
}

const text::Regex& strength_pattern() {
  static const text::Regex pattern(
      R"((?<![0-9.])(\d+(?:[.,]\d+)?)\s*(mg|mcg|ug|g|gm|iu|ml|%))"
      R"((?:\s*/\s*(\d*(?:[.,]\d+)?)\s*(ml|g|gm))?(?![a-z]))");
  return pattern;
}

}  // namespace

std::string normalised(std::string_view raw) {
  std::string s(raw);
  s = text::replace_all(std::move(s), "\u00B5", "u");
  s = text::replace_all(std::move(s), "\u03BC", "u");
  for (const char* sign : {"\u00AE", "\u2122", "\u00A9"}) s = text::replace_all(std::move(s), sign, " ");
  return text::lower(text::decomposed_without_marks(s));
}

bool is_filler(const std::string& word) {
  if (word.size() < 2 || set_aside().count(word)) return true;
  return std::all_of(word.begin(), word.end(), [](char c) { return c >= '0' && c <= '9'; });
}

std::vector<std::string> words_in(std::string_view raw) {
  static const text::Regex word("[a-z0-9]+(?:-[a-z0-9]+)*");
  std::string s = strength_pattern().replace(normalised(raw), " ");
  std::vector<std::string> words;
  for (const auto& match : word.find_all(s)) words.push_back(match.group(s, 0));
  return words;
}

}  // namespace medrec
