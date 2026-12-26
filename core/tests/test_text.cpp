// The Python behaviour that the rules rely on, and v2's edit distance.
#include "check.h"
#include "levenshtein.h"
#include "text.h"

using namespace medrec::text;
using Strings = std::vector<std::string>;

static int distance(const std::string& a, const std::string& b, int limit = -1) {
  auto x = to_u32(a), y = to_u32(b);
  return medrec_levenshtein(reinterpret_cast<const uint32_t*>(x.data()), static_cast<int32_t>(x.size()),
                            reinterpret_cast<const uint32_t*>(y.data()), static_cast<int32_t>(y.size()), limit);
}

TEST(edit_distance_known_values) {
  CHECK_EQ(distance("kitten", "sitting"), 3);
  CHECK_EQ(distance("flaw", "lawn"), 2);
  CHECK_EQ(distance("", "abc"), 3);
  CHECK_EQ(distance("abc", ""), 3);
  CHECK_EQ(distance("", ""), 0);
  CHECK_EQ(distance("ibuprofen", "ibuprofn"), 1);
  CHECK_EQ(distance("omeprazole", "esomeprazole"), 2);
  CHECK_EQ(distance("caf\u00e9", "cafe"), 1);  // characters, not bytes
}

TEST(edit_distance_limit) {
  CHECK_EQ(distance("kitten", "sitting", 3), 3);
  CHECK_EQ(distance("kitten", "sitting", 2), 3);
  CHECK_EQ(distance("abc", "xyzuvw", 1), 2);
  CHECK_EQ(distance("same", "same", 0), 0);
}

TEST(edit_distance_is_symmetric) {
  for (const char* a : {"prednisone", "cetirizine", "x", "levocetirizine"}) {
    for (const char* b : {"prednisolone", "levocetirizine", "", "hydroxyzine"}) {
      CHECK_EQ(distance(a, b), distance(b, a));
    }
  }
}

TEST(case_as_in_python) {
  CHECK_EQ(lower("PARAC\u00c9TAMOL \u0130\u03a3 \u039f\u03a3"), std::string("parac\u00e9tamol i\u0307\u03c2 \u03bf\u03c2"));
  CHECK_EQ(capitalize("do NOT use"), std::string("Do not use"));
  CHECK_EQ(capitalize("\u00dfa"), std::string("Ssa"));
  CHECK_EQ(title("vitamin b12 co-trimoxazole"), std::string("Vitamin B12 Co-Trimoxazole"));
  CHECK_EQ(title("st john's wort"), std::string("St John'S Wort"));
}

TEST(splitting_as_in_python) {
  CHECK_EQ(split_whitespace("  a \t b\u00a0c\n"), Strings{"a", "b", "c"});
  CHECK_EQ(splitlines("a\nb\r\nc\n"), Strings{"a", "b", "c"});
  CHECK_EQ(splitlines("a\n\nb\u2028c"), Strings{"a", "", "b", "c"});
  CHECK_EQ(split("a++b", '+'), Strings{"a", "", "b"});
  CHECK_EQ(strip("\u3000 x y \x1c"), std::string("x y"));
}

TEST(rounding_as_in_python) {
  CHECK_EQ(round_to(2.675, 2), 2.67);
  CHECK_EQ(round_to(0.5, 0), 0.0);
  CHECK_EQ(round_to(1.5, 0), 2.0);
  CHECK_EQ(round_to(90.90909, 1), 90.9);
}

TEST(broken_utf8_is_replaced) {
  CHECK_EQ(valid_utf8("a\xff" "b"), std::string("a\ufffd" "b"));
  CHECK_EQ(valid_utf8("\xe2\x82"), std::string("\ufffd"));
  CHECK_EQ(valid_utf8("\xed\xa0\x80"), std::string("\ufffd\ufffd\ufffd"));
}

TEST(quoting) {
  CHECK_EQ(quote("folic acid/b\u00e9"), std::string("folic%20acid%2Fb%C3%A9"));
  CHECK_EQ(quote_plus("folic acid"), std::string("folic+acid"));
}

TEST(patterns_mean_what_they_mean_in_python) {
  CHECK_EQ(Regex(R"(\w+)").find_all("caf\u00e9 n\u0303 x_1").size(), size_t{3});  // no combining marks
  CHECK(Regex(R"(a\sb)").contains("a\x1f" "b"));
  CHECK(!Regex(R"(a\sb)").contains("a\u180e" "b"));
  CHECK_EQ(Regex(R"((?=b))").replace("abab", "-"), std::string("a-ba-b"));
  CHECK_EQ(Regex(R"(x*)").replace("abxd", "-"), std::string("-a-b--d-"));
  CHECK_EQ(Regex(R"([\d.]+\b)").replace("1.5mg 2 mg", "#"), std::string("#5mg # mg"));
  CHECK_EQ(Regex::escape("a.b (c)"), std::string("a\\.b\\ \\(c\\)"));
}
