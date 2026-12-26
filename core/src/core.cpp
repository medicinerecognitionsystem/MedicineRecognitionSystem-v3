#include "medrec/core.h"

#include <algorithm>
#include <atomic>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <mutex>
#include <nlohmann/json.hpp>
#include <numeric>
#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>
#include <stdexcept>

#include "matcher.h"
#include "ocr.h"
#include "text.h"

namespace medrec {

namespace {

constexpr size_t kMinLetters = 4;         // shorter lines are not looked at
constexpr double kMinConfidence = 25.0;   // percent
constexpr const char* kNothing = "No medicines detected in the image";

std::string file_contents(const std::filesystem::path& path) {
  std::ifstream file(path, std::ios::binary);
  if (!file) throw std::runtime_error("cannot open " + path.filename().string());
  return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}

int rounded(double confidence) { return static_cast<int>(text::round_to(confidence, 0)); }

}  // namespace

const char* version() { return "3.0.0"; }

const char* to_string(ScanStatus status) {
  switch (status) {
    case ScanStatus::found: return "found";
    case ScanStatus::uncertain: return "uncertain";
    case ScanStatus::nothing: return "nothing";
    default: return "bad_image";
  }
}

struct Core::Impl {
  OcrEngine ocr;
  MedicineMatcher matcher;
  MemoryStore store;
  std::mutex one_photo_at_a_time;

  Impl(const Files& f, int threads)
      : ocr(f.det_model, f.cls_model, f.rec_model, threads, f.rest_model),
        matcher({f.ingredients, f.ingredients_extra}, f.brands) {}
};

Core::Core(const Files& files, int threads) : impl_(new Impl(files, threads)) {}
Core::~Core() = default;

std::unique_ptr<Core> Core::from_folder(const std::string& folder, int threads) {
  namespace fs = std::filesystem;
  // u8path is what C++17 has for this; C++20 renamed it.
  fs::path root = fs::u8path(folder);
  auto contents = [&](const char* inside, const char* name) {
    fs::path direct = root / name;
    return file_contents(fs::exists(direct) ? direct : root / inside / name);
  };
  std::string det = contents("models", "PP-OCRv6_det_small.onnx");
  std::string cls = contents("models", "ch_ppocr_mobile_v2.0_cls_mobile.onnx");
  std::string rec = contents("models", "PP-OCRv6_rec_small.onnx");
  std::string ingredients = contents("data", "ingredients.txt");
  std::string extra = contents("data", "ingredients_extra.txt");
  std::string brands = contents("data", "brands_nepal.csv");
  return std::make_unique<Core>(Files{det, cls, rec, ingredients, extra, brands, {}}, threads);
}

static std::vector<TextLine> text_lines(std::vector<OcrLine> read) {
  std::vector<TextLine> lines;
  for (OcrLine& line : read) {
    TextLine out{std::move(line.text), line.score, {}};
    for (size_t i = 0; i < 4; ++i) out.corners[i] = {line.box[i].x, line.box[i].y};
    lines.push_back(std::move(out));
  }
  return lines;
}

static Scan bad_image() {
  Scan scan;
  scan.status = ScanStatus::bad_image;
  scan.message = "Invalid image format";
  return scan;
}

static Scan read_photo(const OcrEngine& ocr, std::mutex& mutex, const Core& core, const cv::Mat& image) {
  if (image.empty()) return bad_image();
  std::vector<OcrLine> read;
  {
    std::lock_guard<std::mutex> lock(mutex);
    read = ocr.read(image);
  }
  return core.match_lines(text_lines(std::move(read)));
}

// Both give an empty image for what is not a picture.
static cv::Mat opened(std::string_view bytes) {
  if (bytes.empty() || bytes.size() > static_cast<size_t>(INT32_MAX)) return {};
  try {
    cv::Mat data(1, static_cast<int>(bytes.size()), CV_8UC1, const_cast<char*>(bytes.data()));
    return cv::imdecode(data, cv::IMREAD_COLOR);
  } catch (const cv::Exception&) {
    // More pixels than OpenCV agrees to decode, for example.
    return {};
  }
}

// PixelFormat::bgr is not copied.
static cv::Mat opened(const uint8_t* pixels, int width, int height, size_t stride, PixelFormat format) {
  int channels = format == PixelFormat::gray ? 1
                 : format == PixelFormat::rgba || format == PixelFormat::bgra ? 4 : 3;
  if (!pixels || width <= 0 || height <= 0 || stride < static_cast<size_t>(width) * static_cast<size_t>(channels)) {
    return {};
  }
  cv::Mat given(height, width, CV_8UC(channels), const_cast<uint8_t*>(pixels), stride), image;
  switch (format) {
    case PixelFormat::bgr: image = given; break;
    case PixelFormat::rgb: cv::cvtColor(given, image, cv::COLOR_RGB2BGR); break;
    case PixelFormat::rgba: cv::cvtColor(given, image, cv::COLOR_RGBA2BGR); break;
    case PixelFormat::bgra: cv::cvtColor(given, image, cv::COLOR_BGRA2BGR); break;
    case PixelFormat::gray: cv::cvtColor(given, image, cv::COLOR_GRAY2BGR); break;
  }
  return image;
}

Scan Core::scan_encoded(std::string_view bytes) const {
  return read_photo(impl_->ocr, impl_->one_photo_at_a_time, *this, opened(bytes));
}

Scan Core::scan_pixels(const uint8_t* pixels, int width, int height, size_t stride, PixelFormat format) const {
  return read_photo(impl_->ocr, impl_->one_photo_at_a_time, *this, opened(pixels, width, height, stride, format));
}

struct ScanInSteps::Impl {
  const Core& core;
  const OcrEngine& ocr;
  std::mutex& one_photo_at_a_time;
  cv::Mat image;  // until the lines are found
  int first_lines;
  bool is_picture;
  std::atomic<bool> stopped{false};
  std::optional<FoundLines> lines;
  std::vector<size_t> rest;  // the lines that the first step leaves

  Impl(const Core& c, const OcrEngine& o, std::mutex& m, cv::Mat photo, int first)
      : core(c), ocr(o), one_photo_at_a_time(m), image(std::move(photo)), first_lines(first),
        is_picture(!image.empty()) {}

  // The numbers of the tallest lines, in reading order; the others go to `rest`.
  std::vector<size_t> tallest() {
    std::vector<size_t> order(lines->crops.size());
    std::iota(order.begin(), order.end(), size_t{0});
    if (first_lines <= 0 || order.size() <= static_cast<size_t>(first_lines)) return order;
    std::stable_sort(order.begin(), order.end(),
                     [&](size_t a, size_t b) { return lines->crops[a].rows > lines->crops[b].rows; });
    auto middle = order.begin() + first_lines;
    rest.assign(middle, order.end());
    order.erase(middle, order.end());
    std::sort(order.begin(), order.end());
    std::sort(rest.begin(), rest.end());
    return order;
  }

  std::optional<Scan> read(bool all) {
    if (!is_picture) return bad_image();
    {
      std::lock_guard<std::mutex> lock(one_photo_at_a_time);
      if (stopped) return std::nullopt;
      if (!lines) {
        lines = ocr.find(image);
        image.release();
        if (!ocr.read(*lines, tallest(), &stopped)) return std::nullopt;
      }
      if (all && !rest.empty()) {
        // The other model misses more names, so it only gets the rest of a photo whose
        // first lines gave one: exactly when the app may show an early result.
        bool other_model = ocr.has_rest_model() && so_far().status == ScanStatus::found;
        if (!ocr.read(*lines, rest, &stopped, nullptr, other_model)) return std::nullopt;
        rest.clear();
      }
    }
    return so_far();
  }

  Scan so_far() const { return core.match_lines(text_lines(OcrEngine::result(*lines))); }
};

ScanInSteps::ScanInSteps(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
ScanInSteps::~ScanInSteps() = default;
std::optional<Scan> ScanInSteps::first() { return impl_->read(false); }
std::optional<Scan> ScanInSteps::full() { return impl_->read(true); }
bool ScanInSteps::more() const { return !impl_->rest.empty(); }
void ScanInSteps::stop() { impl_->stopped = true; }

std::unique_ptr<ScanInSteps> Core::steps_encoded(std::string_view bytes, int first_lines) const {
  return std::unique_ptr<ScanInSteps>(new ScanInSteps(std::make_unique<ScanInSteps::Impl>(
      *this, impl_->ocr, impl_->one_photo_at_a_time, opened(bytes), first_lines)));
}

std::unique_ptr<ScanInSteps> Core::steps_pixels(const uint8_t* pixels, int width, int height, size_t stride,
                                                PixelFormat format, int first_lines) const {
  cv::Mat image = opened(pixels, width, height, stride, format);
  if (format == PixelFormat::bgr) image = image.clone();  // the caller's memory
  return std::unique_ptr<ScanInSteps>(new ScanInSteps(std::make_unique<ScanInSteps::Impl>(
      *this, impl_->ocr, impl_->one_photo_at_a_time, std::move(image), first_lines)));
}

Scan Core::match_lines(std::vector<TextLine> lines) const {
  std::vector<std::string> usable;
  for (const TextLine& line : lines) {
    if (text::length(line.text) >= kMinLetters && line.score * 100 > kMinConfidence) {
      usable.push_back(text::lower(line.text));
    }
  }
  Reading reading = impl_->matcher.read(usable);

  Scan scan;
  scan.lines = std::move(lines);
  for (Match& match : reading.matches) {
    std::string shown = text::title(match.name);
    scan.medicines.push_back({std::move(match.name), std::move(shown), match.confidence,
                              std::move(match.matched_by), std::move(match.printed_as)});
  }
  for (const Uncertain& item : reading.uncertain) {
    std::vector<std::string> names;
    for (const std::string& name : item.candidates) names.push_back(text::title(name));
    scan.uncertain.push_back(std::move(names));
  }
  if (!scan.medicines.empty()) {
    scan.status = ScanStatus::found;
  } else if (!scan.uncertain.empty()) {
    scan.status = ScanStatus::uncertain;
    std::vector<std::string> names = scan.uncertain[0];
    if (names.size() > 3) names.resize(3);
    scan.message = "Could be " + text::join(names, " or ") + ". Check the packet";
  } else {
    scan.message = kNothing;
  }
  return scan;
}

MemoryStore& Core::store() const { return impl_->store; }
LabelLookup Core::look_up(const Scan& scan) const { return look_up(scan, impl_->store); }

LabelLookup Core::look_up(const Scan& scan, LabelStore& store) const {
  std::vector<std::string> names;
  for (const Medicine& medicine : scan.medicines) names.push_back(medicine.name);
  return LabelLookup(std::move(names), store);
}

std::string capitalized(std::string_view label_text) {
  std::vector<std::string> lines = text::split(label_text, '\n');
  for (std::string& line : lines) line = text::capitalize(line);
  return text::join(lines, "\n");
}

std::string response_json(const Scan& scan, const std::vector<LabelResult>& labels) {
  using json = nlohmann::ordered_json;
  std::vector<std::string> names;
  json purposes = json::array(), warnings = json::array(), medicines = json::array();
  for (size_t i = 0; i < scan.medicines.size(); ++i) {
    const Medicine& m = scan.medicines[i];
    // A lookup that was given up is one that could not say.
    LabelResult label = i < labels.size() ? labels[i] : LabelResult{};
    names.push_back(m.display_name);
    purposes.push_back(label.info ? capitalized(label.info->purpose) : "");
    warnings.push_back(label.info ? capitalized(label.info->do_not_use) : "");
    medicines.push_back({{"name", m.display_name},
                         {"confidence", rounded(m.confidence)},
                         {"matchedBy", m.matched_by},
                         {"printedAs", m.printed_as},
                         {"labelStatus", to_string(label.status)}});
  }
  return json{{"genericName", text::join(names, ", ")},
              {"purpose", purposes},
              {"do_not_use", warnings},
              {"medicines", medicines}}.dump();
}

std::string scan_json(const Scan& scan) {
  using json = nlohmann::ordered_json;
  json medicines = json::array(), lines = json::array();
  for (const Medicine& m : scan.medicines) {
    medicines.push_back({{"name", m.display_name},
                         {"confidence", rounded(m.confidence)},
                         {"matchedBy", m.matched_by},
                         {"printedAs", m.printed_as}});
  }
  for (const TextLine& line : scan.lines) {
    lines.push_back({{"text", line.text}, {"score", line.score}, {"corners", line.corners}});
  }
  return json{{"status", to_string(scan.status)},
              {"message", scan.message},
              {"medicines", medicines},
              {"uncertain", scan.uncertain},
              {"lines", lines}}.dump();
}

}  // namespace medrec
