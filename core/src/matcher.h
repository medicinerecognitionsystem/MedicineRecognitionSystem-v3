// Finds the medicines a label names. Port of v2's utils/helper/medicine_matcher.py.
#pragma once

#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace medrec {

struct Match {
  std::string name;        // the ingredient, in the spelling this project uses
  double confidence = 0;   // similarity of the printed name, 0 to 100
  std::string printed_as;
  std::string matched_by;  // "ingredient" or "brand"
};

// A name that could be more than one medicine.
struct Uncertain {
  std::string printed_as;
  std::vector<std::string> candidates;
};

struct Reading {
  std::vector<Match> matches;
  std::vector<Uncertain> uncertain;
};

std::string canonical(const std::string& name);

class MedicineMatcher {
 public:
  // The contents of the name lists (one name a line) and of the brand list (CSV).
  MedicineMatcher(const std::vector<std::string_view>& ingredient_lists, std::string_view brands,
                  double threshold = 85.0, double margin = 8.0);

  // The medicines named in the lines that OCR read. Safe to call from several threads.
  Reading read(const std::vector<std::string>& lines) const;

 private:
  struct Scored {
    std::string name;
    double score;
  };
  using Closest = std::unordered_map<std::string, std::vector<Scored>>;

  void read_line(const std::string& line, Closest& known, std::vector<Match>& found,
                 std::vector<Uncertain>& unsure) const;
  std::vector<Scored> scan(const std::string& printed) const;
  std::vector<std::string> unglued(const std::string& word) const;
  std::vector<Match> read_brands(const std::vector<std::string>& lines) const;

  double threshold_, margin_;
  std::unordered_set<std::string> ingredients_;
  std::vector<std::vector<std::pair<std::string, std::u32string>>> by_length_;
  std::unordered_map<std::string, std::vector<std::string>> brands_;
};

}  // namespace medrec
