// Splits openFDA label text into its separate points, one per line.
// Port of v2's utils/helper/label_text.py.
//
// openFDA flattens each section of a label to one string. A list loses its line
// breaks, and the short summary from the front of a prescription label is joined
// to the full section, so a contraindication is often printed twice.
//
// This is medical text, so nothing is reworded. When it is unclear whether a point
// ends, the text stays joined; when it is unclear whether a point is a repeat,
// both stay. Works on the text as openFDA sent it: the capitals mark where points
// begin.
#pragma once

#include <string>
#include <string_view>

namespace medrec::label_text {

// Takes out the references, leaving a line break where one ends a point.
std::string mark_references(std::string text);

// mark_references' text with one point per line, and no repeats.
std::string points(std::string text, std::string_view generic_name);

}  // namespace medrec::label_text
