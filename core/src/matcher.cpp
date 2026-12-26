#include "matcher.h"

#include <algorithm>
#include <new>
#include <set>
#include <stdexcept>

#include "label_words.h"
#include "levenshtein.h"
#include "text.h"

namespace medrec {

namespace {

constexpr size_t kShortestFuzzy = 6;
constexpr size_t kLongestNameInWords = 4;

// Spellings of one medicine. Without this, the two spellings would count as two
// close candidates and every such name would be "uncertain".
const std::unordered_map<std::string, std::string>& same_medicine() {
  static const std::unordered_map<std::string, std::string> names = {
      {"amoxycillin", "amoxicillin"},
      {"acetaminophen", "paracetamol"},
      {"albuterol", "salbutamol"},
      {"lignocaine", "lidocaine"},
      {"frusemide", "furosemide"},
      {"cephalexin", "cefalexin"},
      {"beclomethasone", "beclometasone"},
      {"sulphadiazine", "sulfadiazine"},
      {"silver sulphadiazine", "silver sulfadiazine"},
      {"sulphamethoxazole", "sulfamethoxazole"},
      {"tazobactum", "tazobactam"},
      {"chlorphenamine", "chlorpheniramine"},
      {"acetylsalicylic acid", "aspirin"},
      {"tocoferol", "tocopherol"},
      {"mecobalamin", "methylcobalamin"},
      {"clavulanate", "clavulanic acid"},
      {"potassium clavulanate", "clavulanic acid"},
      {"dabigatran etexilate", "dabigatran"},
      {"candesartan cilexetil", "candesartan"},
      {"dapagliflozin propanediol", "dapagliflozin"},
      {"alendronate", "alendronic acid"},
      {"etophylline", "etofylline"},
      {"zinc sulphate", "zinc sulfate"},
      {"ferrous sulphate", "ferrous sulfate"},
      {"oral rehydration salt", "oral rehydration salts"},
  };
  return names;
}

// Read as names so that they are not taken for something close to them, and then
// left out: tablet colours, and words that say nothing alone.
const std::unordered_set<std::string>& not_the_medicine() {
  static const std::unordered_set<std::string> names = {
      "titanium dioxide", "ferric oxide",   "iron oxide",        "iron oxides", "ferric",
      "iron",             "elemental iron", "elemental zinc",    "elemental calcium",
      "calcium",          "vitamin",        "vitamins",          "vitamine",
  };
  return names;
}

std::string joined(const std::vector<std::string>& words, size_t begin, size_t size) {
  std::string out = words[begin];
  for (size_t i = 1; i < size; ++i) out += " " + words[begin + i];
  return out;
}

}  // namespace

std::string canonical(const std::string& name) {
  auto found = same_medicine().find(name);
  return found == same_medicine().end() ? name : found->second;
}

MedicineMatcher::MedicineMatcher(const std::vector<std::string_view>& ingredient_lists,
                                 std::string_view brands, double threshold, double margin)
    : threshold_(threshold), margin_(margin) {
  for (std::string_view list : ingredient_lists) {
    for (const std::string& line : text::splitlines(list)) {
      std::string name = text::strip(line);
      if (!name.empty()) ingredients_.insert(name);
    }
  }
  for (const auto& [spelling, name] : same_medicine()) {
    ingredients_.insert(spelling);
    ingredients_.insert(name);
  }
  ingredients_.insert(not_the_medicine().begin(), not_the_medicine().end());

  for (const std::string& name : std::set<std::string>(ingredients_.begin(), ingredients_.end())) {
    std::u32string letters = text::to_u32(name);
    if (by_length_.size() <= letters.size()) by_length_.resize(letters.size() + 1);
    by_length_[letters.size()].emplace_back(name, std::move(letters));
  }

  // "brand,ingredient+ingredient" below a heading. The list has no quotes.
  auto rows = text::splitlines(brands);
  for (size_t i = 1; i < rows.size(); ++i) {
    size_t comma = rows[i].find(',');
    if (comma == std::string::npos) continue;
    brands_[rows[i].substr(0, comma)] = text::split(rows[i].substr(comma + 1), '+');
  }
}

Reading MedicineMatcher::read(const std::vector<std::string>& lines) const {
  std::vector<Match> matches;
  std::vector<Uncertain> uncertain;
  Closest known;  // labels repeat themselves
  auto named = [&](const std::string& name) {
    return std::find_if(matches.begin(), matches.end(), [&](const Match& m) { return m.name == name; });
  };

  for (const std::string& line : lines) {
    std::vector<Match> found;
    std::vector<Uncertain> unsure;
    read_line(line, known, found, unsure);
    for (Match& match : found) {
      auto before = named(match.name);
      if (before == matches.end()) {
        matches.push_back(std::move(match));
      } else if (match.confidence > before->confidence) {
        *before = std::move(match);
      }
    }
    for (Uncertain& item : unsure) {
      bool repeated = std::any_of(uncertain.begin(), uncertain.end(), [&](const Uncertain& u) {
        return u.printed_as == item.printed_as;
      });
      if (!repeated) uncertain.push_back(std::move(item));
    }
  }

  // Labels repeat the name, so another line often settles a doubtful one.
  Reading reading;
  for (Uncertain& item : uncertain) {
    bool settled = std::any_of(item.candidates.begin(), item.candidates.end(),
                               [&](const std::string& name) { return named(name) != matches.end(); });
    if (!settled) reading.uncertain.push_back(std::move(item));
  }
  if (matches.empty() && reading.uncertain.empty()) {
    // One entry a name; a repeat replaces the earlier one in its place.
    for (Match& match : read_brands(lines)) {
      auto before = named(match.name);
      if (before == matches.end()) matches.push_back(std::move(match));
      else *before = std::move(match);
    }
  }
  reading.matches = std::move(matches);
  return reading;
}

void MedicineMatcher::read_line(const std::string& line, Closest& known, std::vector<Match>& found,
                                std::vector<Uncertain>& unsure) const {
  std::vector<std::string> words;
  for (const std::string& word : words_in(line)) {
    for (std::string& part : unglued(word)) words.push_back(std::move(part));
  }

  size_t start = 0;
  while (start < words.size()) {
    size_t step = 1;
    // Longest first, so "folic acid" is not left as "folic".
    for (size_t size = std::min(kLongestNameInWords, words.size() - start); size > 0; --size) {
      std::string printed = joined(words, start, size);
      if ((is_filler(words[start + size - 1]) || is_filler(words[start])) &&
          !ingredients_.count(printed)) {
        continue;
      }
      auto cached = known.find(printed);
      if (cached == known.end()) cached = known.emplace(printed, scan(printed)).first;
      const std::vector<Scored>& candidates = cached->second;
      if (candidates.empty()) continue;
      if (candidates.size() == 1) {
        if (!not_the_medicine().count(candidates[0].name)) {
          found.push_back({candidates[0].name, text::round_to(candidates[0].score, 1), printed,
                           "ingredient"});
        }
      } else {
        Uncertain item{printed, {}};
        for (const Scored& candidate : candidates) item.candidates.push_back(candidate.name);
        unsure.push_back(std::move(item));
      }
      step = size;
      break;
    }
    start += step;
  }
}

// The medicine a printed name is closest to; several if they are about as close;
// none if nothing is close enough.
std::vector<MedicineMatcher::Scored> MedicineMatcher::scan(const std::string& printed) const {
  if (ingredients_.count(printed)) return {{canonical(printed), 100.0}};
  std::u32string letters = text::to_u32(printed);
  if (letters.size() < kShortestFuzzy || is_filler(printed)) return {};

  double floor = threshold_ - margin_;
  std::vector<Scored> scores;
  // A score cannot exceed shorter / longer, which bounds the lengths.
  auto n = static_cast<double>(letters.size());
  auto shortest = static_cast<size_t>(n * floor / 100);
  auto longest = static_cast<size_t>(n * 100 / floor) + 1;
  auto* a = reinterpret_cast<const uint32_t*>(letters.data());
  auto la = static_cast<int32_t>(letters.size());
  for (size_t length = std::max(kShortestFuzzy, shortest);
       length <= longest && length < by_length_.size(); ++length) {
    auto span = static_cast<double>(std::max(letters.size(), length));
    // One more than can still reach the floor, so rounding never hides a name.
    auto limit = static_cast<int32_t>(span * (100.0 - floor) / 100.0) + 1;
    for (const auto& [name, other] : by_length_[length]) {
      int32_t distance = medrec_levenshtein(a, la, reinterpret_cast<const uint32_t*>(other.data()),
                                            static_cast<int32_t>(other.size()), limit);
      if (distance < 0) throw std::bad_alloc();
      if (distance > limit) continue;
      double score = (1.0 - static_cast<double>(distance) / span) * 100.0;
      if (score < floor) continue;
      std::string medicine = canonical(name);
      auto before = std::find_if(scores.begin(), scores.end(),
                                 [&](const Scored& s) { return s.name == medicine; });
      if (before == scores.end()) scores.push_back({medicine, score});
      else before->score = std::max(before->score, score);
    }
  }
  if (scores.empty()) return {};
  double best = 0;
  for (const Scored& s : scores) best = std::max(best, s.score);
  if (best < threshold_) return {};
  std::vector<Scored> close;
  for (Scored& s : scores) {
    if (s.score > best - margin_) close.push_back(std::move(s));
  }
  std::sort(close.begin(), close.end(), [](const Scored& x, const Scored& y) {
    return x.score != y.score ? x.score > y.score : x.name < y.name;
  });
  return close;
}

// "paracetamoltablets" as its two words: OCR often drops the space. Split only
// when every piece is known, so "levocetirizine" can never lose its first letters
// and become cetirizine.
std::vector<std::string> MedicineMatcher::unglued(const std::string& word) const {
  // The words are plain ASCII, so bytes are characters here.
  if (ingredients_.count(word) || is_filler(word) || word.size() < kShortestFuzzy) return {word};
  if (ingredients_.count(text::replace_all(word, "-", " "))) return text::split(word, '-');  // "vitamin-e"

  // best[i]: the split of the first i letters with the fewest pieces, as the
  // number of pieces and where the last one starts.
  struct Split { size_t pieces = 0, start = 0; bool possible = false; };
  std::vector<Split> best(word.size() + 1);
  best[0].possible = true;
  for (size_t end = 1; end <= word.size(); ++end) {
    for (size_t start = 0; start < end; ++start) {
      if (!best[start].possible) continue;
      std::string piece = word.substr(start, end - start);
      bool is_known = ingredients_.count(piece) || (piece.size() > 1 && is_filler(piece));
      if (is_known && (!best[end].possible || best[start].pieces + 1 < best[end].pieces)) {
        best[end] = {best[start].pieces + 1, start, true};
      }
    }
  }
  if (!best.back().possible) return {word};
  std::vector<std::string> pieces;
  for (size_t end = word.size(); end > 0; end = best[end].start) {
    pieces.push_back(word.substr(best[end].start, end - best[end].start));
  }
  std::reverse(pieces.begin(), pieces.end());
  bool names_one = std::any_of(pieces.begin(), pieces.end(),
                               [&](const std::string& piece) { return ingredients_.count(piece) > 0; });
  return names_one ? pieces : std::vector<std::string>{word};
}

// The first line that is a brand and nothing else but form and strength.
std::vector<Match> MedicineMatcher::read_brands(const std::vector<std::string>& lines) const {
  for (const std::string& line : lines) {
    std::vector<std::string> words;
    for (std::string& word : words_in(line)) {
      if (!is_filler(word)) words.push_back(std::move(word));
    }
    auto brand = brands_.find(text::join(words, " "));
    if (brand == brands_.end()) continue;
    std::vector<Match> matches;
    for (const std::string& name : brand->second) {
      matches.push_back({canonical(name), 100.0, text::strip(normalised(line)), "brand"});
    }
    return matches;
  }
  return {};
}

}  // namespace medrec
