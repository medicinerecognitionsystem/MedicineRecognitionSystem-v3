#include "label_text.h"

#include <algorithm>
#include <vector>

#include "text.h"

namespace medrec::label_text {

namespace {

using text::Regex;

// Follows a point of the summary, which refers to the section it summarises:
// 4 for contraindications, 1 for uses.
constexpr const char* kSummaryEnd = "\x01";

// A sentence that only makes sense after the one before it stays with it.
#define FOLLOWS_ON                                                                                  \
  "(?:This|These|Those|Such|It|They|In (?:these|such|addition)|Also|Likewise|Consult|See|Ask"       \
  "|Your|If you (?:are not sure|do not know)|Severe, sometimes|Reactions|Hypersensitivity reactions" \
  "|Serious hypersensitivity reactions|Anaphyla\\w+ (?:reactions )?ha(?:s|ve)|Angioedema has"       \
  "|Deaths|Fatalities)\\b"

struct Patterns {
  // "( 4 , 5.1 )", "[ see Warnings (5.1) ]" and "( )" point to other parts of the leaflet.
  Regex see{R"(\s*\[\s*see\b[^\]]*\])", true};
  Regex reference{R"(\s*\(\s*(\d+(?:\.\d+)*(?:\s*,\s*\d+(?:\.\d+)*)*)?\s*\))"};
  Regex own_section{R"((?<![\d.])[14](?![\d]))"};
  Regex ends_a_point{R"(\s*\.?\s*(?:$|[^\w\s.,;:)]|o\s|[A-Z][a-z]))"};
  Regex stop_after_reference{"\\.?(\x01?)\\n\\s*\\.(?=\\s|$)"};
  Regex space_before_stop{R"(\s+([.,;])(?=\s|$))"};

  // A lone "o" is a second-level bullet. Some labels type it in Cyrillic.
  Regex bullet{
      "\\s*[\\x{2022}\\x{2023}\\x{2043}\\x{25a0}\\x{25aa}\\x{25ab}\\x{25cb}\\x{25cf}\\x{25e6}\\x{25a1}"
      "\\x{27a2}\\x{e000}-\\x{f8ff}]\\s*"
      "|(?:^|(?<=\\s))[\\x{b7}\\x{43e}](?=\\s)"
      "|(?<=\\s)o(?=\\s+[A-Z])"};
  Regex dash_list{R"((?:do not use|uses?)?[\s:]*-(?=[a-z]))", true};
  Regex dash{R"((?:^|(?<=\s))-(?=[a-z]))"};
  Regex subsection{R"((?<=\s)(?=[14]\.\d{1,2}\s+[A-Z][a-z]{2}))"};
  Regex sentence{
      "(?<=[a-z)\\]]\\.)(?<!\\bspp\\.)(?<!\\bvs\\.)(?<!\\binc\\.)(?<!\\betc\\.)(?<!\\be\\.g\\.)"
      "(?<!\\bi\\.e\\.)\\s+(?=(?!" FOLLOWS_ON ")[A-Z])"
      "|(?<=\\.\\))\\s+(?=(?!" FOLLOWS_ON ")[A-Z])"
      // A small letter after a full stop is the next item of a list.
      "|(?:(?<=[a-z]{4}\\.)|(?<=\\)\\.))(?<!approx\\.)\\s+(?=[a-z])"};

  // Words that are capitalised in the middle of a line only where a point begins,
  // or in a title such as "Adult Patients", where the word before has a capital too.
  Regex starts_a_point{
      "((?<![\\w-])[a-z][\\w'\\x{2019}/-]*|\\))\\s+(?=(?:Known|History|Hypersensitivity|Concomitant"
      "|Concurrent|Coadministration|Co-administration|Administration|Patients|Acute|Severe"
      "|Significant|These may be|Do not use)\\s+[a-z(])"};
  // The last part is a letter: \w without the digits.
  Regex list{
      "(?:(?<=\\b(?:in|of))|(?<=\\bfor)|(?<=\\b(?:with|have))|(?<=\\bpatients)|(?<=\\bconditions)"
      "|(?<=indicated)):\\s+(?=(?!\\d)\\w)"};

  // Over-the-counter labels share fixed wording, all in small letters.
  Regex otc_point{
      "(?<=[a-z0-9)])\\s+(?="
      "with any other (?:drug|product) containing\\b"
      "|with other acid reducers\\b"
      "|right before or after heart surgery\\b"
      "|if you (?:have ever had an allergic reaction|are allergic to|have difficulty swallowing"
      "|are now taking a prescription monoamine)\\b"
      "|for strains, sprains, bruises\\b"
      "|on more than \\d+ body areas\\b"
      "|in the eyes, nose or mouth\\b"
      "|to make a child sleepy\\b"
      "|in a child who is taking a prescription monoamine\\b"
      "|as a substitute for sleep\\b"
      "|heartburn with lightheadedness\\b"
      "|chest pain or shoulder pain with\\b"
      "|frequent chest pain\\b)"};

  // No point ends with one of these, so what follows still belongs to it.
  Regex unfinished{
      "(?:,|\\bdo not use this (?:product|medicine|drug)"
      "|\\b(?:a|an|the|and|or|not|use|used|with|of|in|on|to|for|by|as|if|from|than|together|along|only"
      "|when|who|are|is))$",
      true};
  Regex do_not_use{R"(do not use\s*:?$)", true};
  Regex repeated_heading{R"(^\s*do not use[\s:]+(?=do not use\b))", true};
  Regex word{R"(\w)"};
  Regex sentence_end{R"((?<=[a-z)]\.)\s+(?=[A-Z]))"};
};

const Patterns& patterns() {
  static const Patterns all;
  return all;
}

struct Point {
  std::string text;
  bool is_summary;
  std::string heading;  // the line ending in a colon that this point is listed under
};

std::vector<Point> lines_of(const std::string& text) {
  const Patterns& p = patterns();
  std::vector<Point> found;
  std::string heading;
  Regex::Match match;
  for (const std::string& raw : text::split(text, '\n')) {
    bool is_summary = raw.find(kSummaryEnd) != std::string::npos;
    std::string line = text::join(text::split_whitespace(text::replace_all(raw, kSummaryEnd, "")), " ");
    if (!p.word.contains(line)) {
      // Punctuation that a reference left behind.
      if (is_summary && !found.empty()) found.back().is_summary = true;
      continue;
    }
    if (!found.empty() &&
        (p.unfinished.contains(found.back().text) || p.do_not_use.match(found.back().text, match))) {
      line = found.back().text + " " + line;
      heading = found.back().heading;
      found.pop_back();
    }
    found.push_back({line, is_summary, heading});
    if (line.back() == ':') heading = line;
  }
  return found;
}

std::string same(const std::string& s) {
  return text::rstrip(text::join(text::split_whitespace(text::lower(s)), " "), " .;,");
}

// Drops a point that is the same as the one before it, and a point of the summary
// that the full text states word for word about the whole medicine.
std::vector<std::string> without_repeats(const std::vector<Point>& found, std::string_view generic_name) {
  // "Amlodipine besylate tablets are", but not "In children, amlodipine is".
  std::string subject = "(?:" + Regex::escape(text::lower(generic_name)) +
                        R"((?:(?!\b(?:and|with|in|for|when)\b)[\w\s-]){0,60}?)"
                        R"(\s(?:is|are)\s+(?:also\s+)?)?contraindicated)";
  Regex everyone(subject +
                 R"(\s+(?:in|for)(?:\s+the)?(?:\s+following)?(?:\s+(?:patients|persons|conditions))?)"
                 R"((?:\s+with)?\s*:)");
  Regex sentence(subject + R"(\s+in\s+((?:patients|persons)\s+(?:with\s+(?:an?\s+)?)?)(.+))");

  std::vector<Point> kept;
  for (const Point& point : found) {
    if (kept.empty() || same(kept.back().text) != same(point.text)) kept.push_back(point);
  }

  auto says = [&](const Point& other, const std::string& summary) {
    Regex::Match match;
    if (!other.heading.empty() && !everyone.fullmatch(same(other.heading), match)) return false;
    std::string text = same(patterns().sentence_end.before_first(other.text));
    if (text == summary) return true;
    if (!sentence.fullmatch(text, match)) return false;
    std::string who = match.group(text, 1), what = match.group(text, 2);
    return summary == what || summary == who + what || summary == "contraindicated in " + who + what;
  };

  for (size_t at = kept.size(); at-- > 0;) {
    bool follows_heading = at > 0 && kept[at - 1].text.back() == ':';
    if (!kept[at].is_summary || follows_heading) continue;
    std::string summary = same(kept[at].text);
    bool repeated = false;
    for (size_t i = 0; i < kept.size() && !repeated; ++i) repeated = i != at && says(kept[i], summary);
    if (repeated) kept.erase(kept.begin() + static_cast<std::ptrdiff_t>(at));
  }
  std::vector<std::string> texts;
  for (Point& point : kept) texts.push_back(std::move(point.text));
  return texts;
}

}  // namespace

std::string mark_references(std::string s) {
  const Patterns& p = patterns();
  for (const Regex* pattern : {&p.see, &p.reference}) {
    const std::string now = s;
    s = pattern->replace(now, [&](const Regex::Match& match) -> std::string {
      bool is_summary = false;
      if (pattern == &p.reference) is_summary = !match.has(1) || p.own_section.contains(match.group(now, 1));
      Regex::Match end;
      if (!p.ends_a_point.match(now, end, match.end[0])) return "";
      return is_summary ? std::string(kSummaryEnd) + "\n" : "\n";
    });
  }
  // The full stop belongs to the point before the reference.
  s = p.stop_after_reference.replace(std::string(s), [&, before = s](const Regex::Match& match) {
    return "." + match.group(before, 1) + "\n";
  });
  s = p.space_before_stop.replace(std::string(s), [&, before = s](const Regex::Match& match) {
    return match.group(before, 1);
  });
  size_t begin = s.find_first_not_of(" \n");
  if (begin == std::string::npos) return "";
  return s.substr(begin, s.find_last_not_of(" \n") - begin + 1);
}

std::string points(std::string s, std::string_view generic_name) {
  const Patterns& p = patterns();
  Regex::Match match;
  s = p.repeated_heading.replace(s, "");
  if (p.dash_list.match(s, match)) s = p.dash.replace(s, "\n");
  // "... of eplerenone Spironolactone tablets are contraindicated in ..."
  Regex named("(?<=[a-z)])\\s+(?=" + Regex::escape(text::capitalize(generic_name)) +
              R"(\b(?:\s[\w-]+){0,6}?\s(?:is|are)\s(?:also\s)?(?:contra)?indicated\b))");
  s = named.replace(s, "\n");
  s = p.list.replace(s, ":\n");
  s = p.starts_a_point.replace(s, [before = s](const Regex::Match& m) { return m.group(before, 1) + "\n"; });
  for (const Regex* pattern : {&p.bullet, &p.subsection, &p.sentence, &p.otc_point}) {
    s = pattern->replace(s, "\n");
  }
  return text::join(without_repeats(lines_of(s), generic_name), "\n");
}

}  // namespace medrec::label_text
