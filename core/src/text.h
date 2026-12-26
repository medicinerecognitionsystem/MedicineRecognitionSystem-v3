// Text helpers that behave like Python's str methods and re module, because the
// matching and label rules were written, tuned and tested in Python (v2).
//
// All text is UTF-8 in std::string. Functions here expect valid UTF-8; clean
// anything that arrives from outside with valid_utf8() first.
#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace medrec::text {

std::u32string to_u32(std::string_view utf8);
std::string to_utf8(std::u32string_view text);
void append_utf8(std::string& out, char32_t c);

// bytes.decode("utf-8", errors="replace")
std::string valid_utf8(std::string_view bytes);

// Number of characters, not bytes: len(text).
size_t length(std::string_view utf8);

bool is_space(char32_t c);  // str.isspace() for one character

std::string lower(std::string_view s);
std::string upper(std::string_view s);
std::string capitalize(std::string_view s);
std::string title(std::string_view s);
std::string strip(std::string_view s);                          // s.strip()
std::string rstrip(std::string_view s, std::string_view ascii);  // s.rstrip(" .;,")
std::vector<std::string> split_whitespace(std::string_view s);  // s.split()
std::vector<std::string> split(std::string_view s, char separator);
std::vector<std::string> splitlines(std::string_view s);
std::string join(const std::vector<std::string>& parts, std::string_view separator);
std::string replace_all(std::string s, std::string_view from, std::string_view to);

// NFKD without the combining marks: "é" becomes "e".
std::string decomposed_without_marks(std::string_view s);

// urllib.parse.quote(value, safe="") and quote_plus(value).
std::string quote(std::string_view value);
std::string quote_plus(std::string_view value);

// round(value, digits): correct decimal rounding, ties to even.
double round_to(double value, int digits);

// A regular expression written as for Python's re. \w, \d, \s, \b and their
// negations get Python's meaning, which differs a little from PCRE2's.
class Regex {
 public:
  struct Match {
    // Byte offsets; group 0 is the whole match, npos marks an unused group.
    std::vector<size_t> begin, end;
    std::string group(std::string_view subject, size_t i) const {
      return begin[i] == std::string::npos ? std::string()
                                           : std::string(subject.substr(begin[i], end[i] - begin[i]));
    }
    bool has(size_t i) const { return begin[i] != std::string::npos; }
  };

  explicit Regex(std::string_view pattern, bool ignore_case = false);
  ~Regex();
  Regex(Regex&&) noexcept;
  Regex& operator=(Regex&&) noexcept;

  bool search(std::string_view subject, Match& match, size_t from = 0) const;
  // re.match(pattern, subject[from:]), so nothing before `from` is seen.
  bool match(std::string_view subject, Match& match, size_t from = 0) const;
  bool fullmatch(std::string_view subject, Match& match) const;
  bool contains(std::string_view subject) const;

  std::vector<Match> find_all(std::string_view subject) const;
  // The replacement is used as it is; \1 has no meaning in it.
  std::string replace(std::string_view subject, std::string_view replacement) const;
  std::string replace(std::string_view subject,
                      const std::function<std::string(const Match&)>& replacement) const;

  // re.split(pattern, subject, maxsplit=1)[0]
  std::string before_first(std::string_view subject) const;

  static std::string escape(std::string_view literal);  // re.escape

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
  bool run(std::string_view subject, size_t from, uint32_t options, Match& match) const;
};

}  // namespace medrec::text
