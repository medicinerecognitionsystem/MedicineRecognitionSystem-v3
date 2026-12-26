#include "text.h"

#define PCRE2_CODE_UNIT_WIDTH 8
#include <pcre2.h>
#include <utf8proc.h>

#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <unordered_map>

namespace medrec::text {

namespace {

// What utf8proc's one-to-one functions leave out. Written by tools/unicode_tables.py.
#include "unicode_special.inc"

const std::u32string* special(const std::unordered_map<char32_t, std::u32string>& table, char32_t c) {
  auto found = table.find(c);
  return found == table.end() ? nullptr : &found->second;
}

bool is_cased(char32_t c) {
  auto category = utf8proc_category(static_cast<utf8proc_int32_t>(c));
  if (category == UTF8PROC_CATEGORY_LU || category == UTF8PROC_CATEGORY_LL ||
      category == UTF8PROC_CATEGORY_LT) {
    return true;
  }
  for (auto [first, last] : kOtherCased) {
    if (c >= first && c <= last) return true;
  }
  return false;
}

bool is_case_ignorable(char32_t c) {
  auto category = utf8proc_category(static_cast<utf8proc_int32_t>(c));
  return category == UTF8PROC_CATEGORY_MN || category == UTF8PROC_CATEGORY_ME ||
         category == UTF8PROC_CATEGORY_CF || category == UTF8PROC_CATEGORY_LM ||
         category == UTF8PROC_CATEGORY_SK || c == '\'' || c == '.' || c == ':' || c == 0xB7 ||
         c == 0x2019 || c == 0x2018 || c == 0x2024 || c == 0x2027;
}

void append_lower(std::u32string& out, std::u32string_view s, size_t i) {
  char32_t c = s[i];
  if (c < 0x80) {
    out.push_back(c >= 'A' && c <= 'Z' ? c + 32 : c);
  } else if (c == 0x130) {
    out += U"i\u0307";
  } else if (c == 0x3A3) {  // capital sigma: another letter at the end of a word
    size_t before = i;
    while (before > 0 && is_case_ignorable(s[before - 1])) --before;
    size_t after = i + 1;
    while (after < s.size() && is_case_ignorable(s[after])) ++after;
    bool final = before > 0 && is_cased(s[before - 1]) && !(after < s.size() && is_cased(s[after]));
    out.push_back(final ? 0x3C2 : 0x3C3);
  } else {
    out.push_back(static_cast<char32_t>(utf8proc_tolower(static_cast<utf8proc_int32_t>(c))));
  }
}

void append_title(std::u32string& out, char32_t c) {
  if (c < 0x80) {
    out.push_back(c >= 'a' && c <= 'z' ? c - 32 : c);
  } else if (auto* several = special(kTitle, c)) {
    out += *several;
  } else {
    out.push_back(static_cast<char32_t>(utf8proc_totitle(static_cast<utf8proc_int32_t>(c))));
  }
}

}  // namespace

void append_utf8(std::string& out, char32_t c) {
  if (c < 0x80) {
    out.push_back(static_cast<char>(c));
  } else if (c < 0x800) {
    out.push_back(static_cast<char>(0xC0 | (c >> 6)));
    out.push_back(static_cast<char>(0x80 | (c & 0x3F)));
  } else if (c < 0x10000) {
    out.push_back(static_cast<char>(0xE0 | (c >> 12)));
    out.push_back(static_cast<char>(0x80 | ((c >> 6) & 0x3F)));
    out.push_back(static_cast<char>(0x80 | (c & 0x3F)));
  } else {
    out.push_back(static_cast<char>(0xF0 | (c >> 18)));
    out.push_back(static_cast<char>(0x80 | ((c >> 12) & 0x3F)));
    out.push_back(static_cast<char>(0x80 | ((c >> 6) & 0x3F)));
    out.push_back(static_cast<char>(0x80 | (c & 0x3F)));
  }
}

// Decodes as Python does with errors="replace": one U+FFFD for each longest
// piece that could have started a character.
std::u32string to_u32(std::string_view s) {
  std::u32string out;
  out.reserve(s.size());
  size_t i = 0;
  while (i < s.size()) {
    auto b = static_cast<unsigned char>(s[i]);
    if (b < 0x80) {
      out.push_back(b);
      ++i;
      continue;
    }
    int extra = b >= 0xC2 && b <= 0xDF ? 1 : (b & 0xF0) == 0xE0 ? 2 : b >= 0xF0 && b <= 0xF4 ? 3 : 0;
    if (extra == 0) {
      out.push_back(0xFFFD);
      ++i;
      continue;
    }
    char32_t c = b & (0x3F >> extra);
    int taken = 1;
    bool ok = true;
    for (; taken <= extra; ++taken) {
      if (i + taken >= s.size()) { ok = false; break; }
      auto n = static_cast<unsigned char>(s[i + taken]);
      unsigned char low = 0x80, high = 0xBF;
      if (taken == 1) {
        if (b == 0xE0) low = 0xA0;
        if (b == 0xED) high = 0x9F;
        if (b == 0xF0) low = 0x90;
        if (b == 0xF4) high = 0x8F;
      }
      if (n < low || n > high) { ok = false; break; }
      c = (c << 6) | (n & 0x3F);
    }
    out.push_back(ok ? c : 0xFFFD);
    i += taken;
  }
  return out;
}

std::string to_utf8(std::u32string_view text) {
  std::string out;
  out.reserve(text.size());
  for (char32_t c : text) append_utf8(out, c);
  return out;
}

std::string valid_utf8(std::string_view bytes) { return to_utf8(to_u32(bytes)); }

size_t length(std::string_view s) {
  size_t n = 0;
  for (char c : s) n += (static_cast<unsigned char>(c) & 0xC0) != 0x80;
  return n;
}

bool is_space(char32_t c) {
  return (c >= 0x09 && c <= 0x0D) || (c >= 0x1C && c <= 0x20) || c == 0x85 || c == 0xA0 ||
         c == 0x1680 || (c >= 0x2000 && c <= 0x200A) || c == 0x2028 || c == 0x2029 || c == 0x202F ||
         c == 0x205F || c == 0x3000;
}

std::string lower(std::string_view s) {
  std::u32string in = to_u32(s), out;
  out.reserve(in.size());
  for (size_t i = 0; i < in.size(); ++i) append_lower(out, in, i);
  return to_utf8(out);
}

std::string upper(std::string_view s) {
  std::u32string out;
  for (char32_t c : to_u32(s)) {
    if (auto* several = special(kUpper, c)) out += *several;
    else out.push_back(static_cast<char32_t>(utf8proc_toupper(static_cast<utf8proc_int32_t>(c))));
  }
  return to_utf8(out);
}

std::string capitalize(std::string_view s) {
  std::u32string in = to_u32(s), out;
  out.reserve(in.size());
  for (size_t i = 0; i < in.size(); ++i) {
    if (i == 0) append_title(out, in[0]);
    else append_lower(out, in, i);
  }
  return to_utf8(out);
}

std::string title(std::string_view s) {
  std::u32string in = to_u32(s), out;
  bool after_letter = false;
  for (size_t i = 0; i < in.size(); ++i) {
    if (after_letter) append_lower(out, in, i);
    else append_title(out, in[i]);
    after_letter = is_cased(in[i]);
  }
  return to_utf8(out);
}

std::string strip(std::string_view s) {
  std::u32string in = to_u32(s);
  size_t begin = 0, end = in.size();
  while (begin < end && is_space(in[begin])) ++begin;
  while (end > begin && is_space(in[end - 1])) --end;
  return to_utf8(std::u32string_view(in).substr(begin, end - begin));
}

std::string rstrip(std::string_view s, std::string_view ascii) {
  while (!s.empty() && ascii.find(s.back()) != std::string_view::npos) s.remove_suffix(1);
  return std::string(s);
}

std::vector<std::string> split_whitespace(std::string_view s) {
  std::vector<std::string> parts;
  std::string part;
  for (char32_t c : to_u32(s)) {
    if (!is_space(c)) {
      append_utf8(part, c);
    } else if (!part.empty()) {
      parts.push_back(std::move(part));
      part.clear();
    }
  }
  if (!part.empty()) parts.push_back(std::move(part));
  return parts;
}

std::vector<std::string> split(std::string_view s, char separator) {
  std::vector<std::string> parts;
  size_t begin = 0;
  for (;;) {
    size_t end = s.find(separator, begin);
    if (end == std::string_view::npos) {
      parts.emplace_back(s.substr(begin));
      return parts;
    }
    parts.emplace_back(s.substr(begin, end - begin));
    begin = end + 1;
  }
}

std::vector<std::string> splitlines(std::string_view s) {
  std::vector<std::string> lines;
  std::u32string in = to_u32(s);
  std::string line;
  bool open = false;
  for (size_t i = 0; i < in.size(); ++i) {
    char32_t c = in[i];
    if ((c >= 0x0A && c <= 0x0D) || (c >= 0x1C && c <= 0x1E) || c == 0x85 || c == 0x2028 ||
        c == 0x2029) {
      if (c == 0x0D && i + 1 < in.size() && in[i + 1] == 0x0A) ++i;
      lines.push_back(std::move(line));
      line.clear();
      open = false;
    } else {
      append_utf8(line, c);
      open = true;
    }
  }
  if (open) lines.push_back(std::move(line));
  return lines;
}

std::string join(const std::vector<std::string>& parts, std::string_view separator) {
  std::string out;
  for (size_t i = 0; i < parts.size(); ++i) {
    if (i) out += separator;
    out += parts[i];
  }
  return out;
}

std::string replace_all(std::string s, std::string_view from, std::string_view to) {
  if (from.empty()) return s;
  for (size_t at = 0; (at = s.find(from, at)) != std::string::npos; at += to.size()) {
    s.replace(at, from.size(), to);
  }
  return s;
}

std::string decomposed_without_marks(std::string_view s) {
  auto options = static_cast<utf8proc_option_t>(UTF8PROC_DECOMPOSE | UTF8PROC_COMPAT | UTF8PROC_STABLE);
  auto* bytes = reinterpret_cast<const utf8proc_uint8_t*>(s.data());
  auto size = static_cast<utf8proc_ssize_t>(s.size());
  utf8proc_ssize_t needed = utf8proc_decompose(bytes, size, nullptr, 0, options);
  if (needed < 0) throw std::runtime_error(utf8proc_errmsg(needed));
  std::vector<utf8proc_int32_t> buffer(static_cast<size_t>(needed) + 1);
  needed = utf8proc_decompose(bytes, size, buffer.data(), static_cast<utf8proc_ssize_t>(buffer.size()), options);
  if (needed < 0) throw std::runtime_error(utf8proc_errmsg(needed));
  std::string out;
  for (utf8proc_ssize_t i = 0; i < needed; ++i) {
    if (utf8proc_get_property(buffer[i])->combining_class == 0) {
      append_utf8(out, static_cast<char32_t>(buffer[i]));
    }
  }
  return out;
}

static std::string percent_encoded(std::string_view value, bool plus) {
  static const char* hex = "0123456789ABCDEF";
  std::string out;
  for (char ch : value) {
    auto c = static_cast<unsigned char>(ch);
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' ||
        c == '.' || c == '-' || c == '~') {
      out.push_back(ch);
    } else if (plus && c == ' ') {
      out.push_back('+');
    } else {
      out.push_back('%');
      out.push_back(hex[c >> 4]);
      out.push_back(hex[c & 15]);
    }
  }
  return out;
}

std::string quote(std::string_view value) { return percent_encoded(value, false); }
std::string quote_plus(std::string_view value) { return percent_encoded(value, true); }

double round_to(double value, int digits) {
  char buffer[400];
  std::snprintf(buffer, sizeof buffer, "%.*f", digits, value);
  return std::strtod(buffer, nullptr);
}

// ---------------------------------------------------------------------------
// Regex
// ---------------------------------------------------------------------------

namespace {

// Python's \w is str.isalnum() or "_"; PCRE2's also takes combining marks.
constexpr const char* kWord = "\\p{L}\\p{N}_";
constexpr const char* kSpace =
    "\\x{09}-\\x{0D}\\x{1C}-\\x{20}\\x{85}\\x{A0}\\x{1680}\\x{2000}-\\x{200A}\\x{2028}\\x{2029}"
    "\\x{202F}\\x{205F}\\x{3000}";

std::string translated(std::string_view pattern) {
  std::string out;
  bool in_class = false;
  for (size_t i = 0; i < pattern.size(); ++i) {
    char c = pattern[i];
    if (c == '\\' && i + 1 < pattern.size()) {
      char next = pattern[++i];
      std::string word = kWord, space = kSpace;
      switch (next) {
        case 'w': out += in_class ? word : "[" + word + "]"; break;
        case 's': out += in_class ? space : "[" + space + "]"; break;
        case 'd': out += "\\p{Nd}"; break;
        case 'W':
        case 'S':
        case 'D':
          if (in_class) throw std::logic_error("negated class inside a class");
          out += next == 'W' ? "[^" + word + "]" : next == 'S' ? "[^" + space + "]" : "\\P{Nd}";
          break;
        case 'b':
          out += "(?:(?<=[" + word + "])(?![" + word + "])|(?<![" + word + "])(?=[" + word + "]))";
          break;
        default:
          out.push_back('\\');
          out.push_back(next);
      }
      continue;
    }
    if (!in_class && c == '[') {
      in_class = true;
      out.push_back(c);
      if (i + 1 < pattern.size() && pattern[i + 1] == '^') out.push_back(pattern[++i]);
      continue;
    }
    if (in_class && c == ']') in_class = false;
    if (in_class && c == '[') out.push_back('\\');  // a plain "[" in Python
    out.push_back(c);
  }
  return out;
}

}  // namespace

struct Regex::Impl {
  pcre2_code* code = nullptr;
  uint32_t groups = 0;
  ~Impl() { pcre2_code_free(code); }
};

Regex::Regex(std::string_view pattern, bool ignore_case) : impl_(new Impl) {
  std::string text = translated(pattern);
  int error = 0;
  PCRE2_SIZE at = 0;
  auto* context = pcre2_compile_context_create(nullptr);
  pcre2_set_newline(context, PCRE2_NEWLINE_LF);
  impl_->code = pcre2_compile(reinterpret_cast<PCRE2_SPTR>(text.data()), text.size(),
                              PCRE2_UTF | (ignore_case ? PCRE2_CASELESS : 0u), &error, &at, context);
  pcre2_compile_context_free(context);
  if (!impl_->code) {
    PCRE2_UCHAR message[200];
    pcre2_get_error_message(error, message, sizeof message);
    throw std::logic_error("bad pattern at " + std::to_string(at) + " of " + text + ": " +
                           reinterpret_cast<const char*>(message));
  }
  pcre2_pattern_info(impl_->code, PCRE2_INFO_CAPTURECOUNT, &impl_->groups);
}

Regex::~Regex() = default;
Regex::Regex(Regex&&) noexcept = default;
Regex& Regex::operator=(Regex&&) noexcept = default;

bool Regex::run(std::string_view subject, size_t from, uint32_t options, Match& match) const {
  std::unique_ptr<pcre2_match_data, void (*)(pcre2_match_data*)> data(
      pcre2_match_data_create_from_pattern(impl_->code, nullptr), pcre2_match_data_free);
  // An empty string_view may have no address.
  const char* start = subject.data() ? subject.data() : "";
  int count = pcre2_match(impl_->code, reinterpret_cast<PCRE2_SPTR>(start), subject.size(), from,
                          options | (from ? PCRE2_NO_UTF_CHECK : 0u), data.get(), nullptr);
  if (count == PCRE2_ERROR_NOMATCH) return false;
  if (count < 0) throw std::runtime_error("regular expression failed: " + std::to_string(count));
  const PCRE2_SIZE* offsets = pcre2_get_ovector_pointer(data.get());
  match.begin.assign(impl_->groups + 1, std::string::npos);
  match.end.assign(impl_->groups + 1, std::string::npos);
  for (int i = 0; i < count; ++i) {
    if (offsets[2 * i] == PCRE2_UNSET) continue;
    match.begin[i] = offsets[2 * i];
    match.end[i] = offsets[2 * i + 1];
  }
  return true;
}

bool Regex::search(std::string_view subject, Match& match, size_t from) const {
  return run(subject, from, 0, match);
}

bool Regex::match(std::string_view subject, Match& match, size_t from) const {
  if (!run(subject.substr(from), 0, PCRE2_ANCHORED, match)) return false;
  for (size_t i = 0; from && i < match.begin.size(); ++i) {
    if (match.begin[i] == std::string::npos) continue;
    match.begin[i] += from;
    match.end[i] += from;
  }
  return true;
}

bool Regex::fullmatch(std::string_view subject, Match& match) const {
  return run(subject, 0, PCRE2_ANCHORED | PCRE2_ENDANCHORED, match);
}

bool Regex::contains(std::string_view subject) const {
  Match match;
  return search(subject, match);
}

std::vector<Regex::Match> Regex::find_all(std::string_view subject) const {
  std::vector<Match> found;
  Match match;
  size_t from = 0;
  uint32_t options = 0;
  while (run(subject, from, options, match)) {
    // As in Python 3.7 and later: after an empty match, look for one that is
    // not empty at the same place.
    from = match.end[0];
    options = match.begin[0] == match.end[0] ? PCRE2_NOTEMPTY_ATSTART : 0;
    found.push_back(match);
  }
  return found;
}

std::string Regex::replace(std::string_view subject,
                           const std::function<std::string(const Match&)>& replacement) const {
  std::string out;
  size_t copied = 0;
  for (const Match& match : find_all(subject)) {
    out += subject.substr(copied, match.begin[0] - copied);
    out += replacement(match);
    copied = match.end[0];
  }
  out += subject.substr(copied);
  return out;
}

std::string Regex::replace(std::string_view subject, std::string_view replacement) const {
  return replace(subject, [&](const Match&) { return std::string(replacement); });
}

std::string Regex::before_first(std::string_view subject) const {
  Match match;
  return std::string(search(subject, match) ? subject.substr(0, match.begin[0]) : subject);
}

std::string Regex::escape(std::string_view literal) {
  std::string out;
  for (char c : literal) {
    if (std::string_view("()[]{}?*+-|^$\\.&~# \t\n\r\v\f").find(c) != std::string_view::npos) {
      out.push_back('\\');
    }
    out.push_back(c);
  }
  return out;
}

}  // namespace medrec::text
