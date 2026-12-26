// From a photo of a medicine packet to the medicines' names, and then to what
// openFDA says about them. This is the C++ interface; c_api.h has the same for
// Kotlin (through JNI) and Swift.
//
//   auto core = medrec::Core::from_folder("...");      // loads the models once
//   medrec::Scan scan = core->scan_encoded(jpeg);      // names, before any request
//   show(scan.medicines);
//   medrec::LabelLookup lookup = core->look_up(scan);  // then the labels
//   while (auto* request = lookup.next()) lookup.answer(fetch(*request));
//   std::string json = medrec::response_json(scan, lookup.results());
//
// ScanInSteps gives the names sooner, from the largest lines alone.
#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "medrec/labels.h"

namespace medrec {

const char* version();

struct Medicine {
  std::string name;                     // lowercase, as openFDA is asked for it
  std::string display_name;             // "Folic Acid"
  double confidence = 0;                // likeness of the printed name, 0 to 100
  std::string matched_by;               // "ingredient" or "brand"
  std::string printed_as;
};

struct TextLine {
  std::string text;
  double score = 0;                             // 0 to 1
  std::array<std::array<float, 2>, 4> corners;  // in the photo's pixels, clockwise
};

enum class ScanStatus {
  found,      // `medicines` has at least one
  uncertain,  // a name could be more than one medicine; `message` says which
  nothing,    // no medicine, or no text at all
  bad_image,  // not a picture that can be read
};
const char* to_string(ScanStatus status);  // "found", "uncertain", "nothing", "bad_image"

struct Scan {
  ScanStatus status = ScanStatus::nothing;
  std::string message;                   // v2's sentence for the user; empty when found
  std::vector<Medicine> medicines;
  std::vector<std::vector<std::string>> uncertain;  // the names each doubtful word could be
  std::vector<TextLine> lines;           // everything that was read
};

enum class PixelFormat { bgr, rgb, rgba, bgra, gray };

// The contents of the files the core needs, for callers that keep them in an
// archive, as Android does. Not used any more once the core is made.
struct Files {
  std::string_view det_model, cls_model, rec_model;
  std::string_view ingredients, ingredients_extra, brands;
  // The phone apps use it, see "A mix of models" in README.md. A faster recognition model for the
  // lines that a ScanInSteps leaves for full(), used only if first() gave `found`;
  // otherwise, or if this is empty, rec_model reads them.
  std::string_view rest_model = {};
};

// How many lines the first step of a ScanInSteps reads.
constexpr int kFirstLines = 12;

// One photo, read in two steps: the tallest lines first, then the rest. No line
// is found or read twice.
//
//   auto steps = core->steps_encoded(jpeg);
//   auto early = steps->first();
//   if (early && steps->more() && early->status == ScanStatus::found) show(*early);
//   auto scan = steps->full();       // replaces the early result
//   if (!scan) return;               // stopped
//
// What an early result means, while more() is true: only the medicines of `found`
// are worth showing. The rest of the photo can still add a medicine, and replace a name
// with matched_by "brand" (a brand counts only when no ingredient is printed). `uncertain`, `nothing` and the list `uncertain`
// say nothing yet: wait for full(). When more() is false after first(), every line was
// read, and the result is the final one, the same as scan_encoded gives.
//
// For one thread at a time, except stop(). The core must outlive it.
class ScanInSteps {
 public:
  ~ScanInSteps();
  // Both are empty if stop() was called, and throw what scan_encoded throws.
  std::optional<Scan> first();
  std::optional<Scan> full();  // does the first step too, if that was not done
  bool more() const;           // whether lines are left to read, once first() is back
  // From any thread, for good. Works between groups of six lines; finding the
  // lines cannot be interrupted.
  void stop();

 private:
  friend class Core;
  struct Impl;
  explicit ScanInSteps(std::unique_ptr<Impl> impl);
  std::unique_ptr<Impl> impl_;
};

// Safe to use from several threads; photos are read one at a time.
class Core {
 public:
  // threads: for the models. 0 lets ONNX Runtime choose. Throws std::exception.
  explicit Core(const Files& files, int threads = 0);
  // A folder (path in UTF-8) holding the files under their usual names, either
  // directly or in "models" and "data".
  static std::unique_ptr<Core> from_folder(const std::string& folder, int threads = 0);
  ~Core();

  // A JPEG, PNG, WebP, BMP or TIFF file. Turned upright by its EXIF note, like v2.
  Scan scan_encoded(std::string_view bytes) const;
  // Pixels that were decoded elsewhere, already upright. stride: bytes in a row.
  // Transparency is ignored.
  Scan scan_pixels(const uint8_t* pixels, int width, int height, size_t stride, PixelFormat format) const;
  // The same photos in two steps. These only open the picture, and keep a copy of it.
  // first_lines: 0 or less reads all lines in the first step.
  std::unique_ptr<ScanInSteps> steps_encoded(std::string_view bytes, int first_lines = kFirstLines) const;
  std::unique_ptr<ScanInSteps> steps_pixels(const uint8_t* pixels, int width, int height, size_t stride,
                                            PixelFormat format, int first_lines = kFirstLines) const;
  // The matching alone, on lines that something else read, with scores of 0 to 1.
  Scan match_lines(std::vector<TextLine> lines) const;

  LabelLookup look_up(const Scan& scan) const;                     // uses store()
  LabelLookup look_up(const Scan& scan, LabelStore& store) const;  // or your own
  MemoryStore& store() const;

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

// v2's answer to /api/upload for a photo with medicines, without the strength.
std::string response_json(const Scan& scan, const std::vector<LabelResult>& labels);
// The names alone, for showing them first. See README.md for the fields.
std::string scan_json(const Scan& scan);

// A capital at the start of each line, as v2 shows label text.
std::string capitalized(std::string_view label_text);

}  // namespace medrec
