// Words on a label that are not a medicine's name, and how to set them aside.
// Port of v2's src/label_words.py.
#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace medrec {

// Lowercase, without accents or trademark signs, micro signs as "u".
std::string normalised(std::string_view text);

bool is_filler(const std::string& word);

// The words of a line, with amounts such as "500 mg" removed.
std::vector<std::string> words_in(std::string_view text);

}  // namespace medrec
