// Ported from RapidOCR's Python package (https://github.com/RapidAI/RapidOCR,
// version 3.10.1), Copyright RapidAI and, for the model steps, PaddlePaddle Authors.
// Licensed under the Apache License, Version 2.0; see THIRD_PARTY.md. Changed:
// rewritten in C++, with only the options v2 uses.
//
// The arithmetic follows NumPy, single precision included, because a pixel or a
// rounding step can change a letter.
#include "ocr.h"

#include <onnxruntime_cxx_api.h>

#include <algorithm>
#include <clipper.hpp>
#include <cmath>
#include <cstring>
#include <numeric>
#include <opencv2/geometry.hpp>
#include <opencv2/imgproc.hpp>
#include <optional>
#include <stdexcept>

#include "text.h"

namespace medrec {

namespace {

using Quad = std::array<cv::Point2f, 4>;

// Global
constexpr double kTextScore = 0.5;
constexpr int kMinSide = 30, kMaxSide = 2000, kMinHeight = 30, kWidthHeightRatio = 8;
// Detection
constexpr int kDetMinSide = 736, kMaxCandidates = 1000, kMinBoxSide = 3, kSameLine = 10;
constexpr float kDetThreshold = 0.3f;
constexpr double kBoxThreshold = 0.5, kUnclipRatio = 1.6;
// Direction
constexpr int kClsHeight = 48, kClsWidth = 192;
constexpr float kClsThreshold = 0.9f;
// Recognition
constexpr int kRecHeight = 48, kRecWidth = 320;
constexpr size_t kBatch = 6;

// Python's round() for the sizes: to a multiple of 32, ties to even.
int to_32(int size) { return static_cast<int>(std::nearbyint(size / 32.0)) * 32; }

cv::Mat resized(const cv::Mat& image, int width, int height) {
  cv::Mat out;
  cv::resize(image, out, cv::Size(width, height));
  return out;
}

// --- Preparing the photo ----------------------------------------------------

// Scales so that `side` (one of the two) becomes `length`, then to multiples of 32.
cv::Mat scaled(const cv::Mat& image, int side, int length) {
  double ratio = static_cast<double>(length) / side;
  int height = to_32(static_cast<int>(image.rows * ratio));
  int width = to_32(static_cast<int>(image.cols * ratio));
  if (height <= 0 || width <= 0) throw std::runtime_error("the photo is too narrow");
  return resized(image, width, height);
}

cv::Mat within_bounds(cv::Mat image) {
  int longest = std::max(image.rows, image.cols);
  if (longest > kMaxSide) image = scaled(image, longest, kMaxSide);
  int shortest = std::min(image.rows, image.cols);
  if (shortest < kMinSide) image = scaled(image, shortest, kMinSide);
  return image;
}

// Very wide or low photos get black bars above and below. Returns their height.
int pad(cv::Mat& image) {
  int h = image.rows, w = image.cols;
  if (h > kMinHeight && static_cast<double>(w) / h <= kWidthHeightRatio) return 0;
  int height = std::max(w / kWidthHeightRatio, kMinHeight) * 2;
  int bar = static_cast<int>(std::abs(height - h) / 2.0);
  cv::Mat padded;
  cv::copyMakeBorder(image, padded, bar, bar, 0, 0, cv::BORDER_CONSTANT, cv::Scalar(0, 0, 0));
  image = padded;
  return bar;
}

// --- Models -----------------------------------------------------------------

// The value of each byte for the models: (x / 255 - 0.5) / 0.5, in the order and
// precision of each Python step. Detection multiplies by 1/255, the others divide.
std::array<float, 256> byte_values(bool multiply) {
  std::array<float, 256> values{};
  for (int i = 0; i < 256; ++i) {
    volatile float v = static_cast<float>(i);  // volatile: no fused steps
    v = multiply ? v * static_cast<float>(1 / 255.0) : v / 255.0f;
    v = v - 0.5f;
    v = v / 0.5f;
    values[static_cast<size_t>(i)] = v;
  }
  return values;
}

// Writes an image as three planes, `stride` floats a row.
void to_planes(const cv::Mat& image, const std::array<float, 256>& values, float* out, size_t stride,
               size_t height) {
  float* planes[3] = {out, out + stride * height, out + 2 * stride * height};
  for (int y = 0; y < image.rows; ++y) {
    const uchar* in = image.ptr<uchar>(y);
    for (int x = 0; x < image.cols; ++x) {
      for (int c = 0; c < 3; ++c) planes[c][x] = values[in[3 * x + c]];
    }
    for (float*& plane : planes) plane += stride;
  }
}

class Model {
 public:
  Model(const Ort::Env& env, std::string_view bytes, int threads)
      : session_(env, bytes.data(), bytes.size(), options(threads)) {
    Ort::AllocatorWithDefaultOptions allocator;
    input_ = session_.GetInputNameAllocated(0, allocator).get();
    output_ = session_.GetOutputNameAllocated(0, allocator).get();
  }

  Ort::Value run(std::vector<float>& values, std::array<int64_t, 4> shape) const {
    auto memory = Ort::MemoryInfo::CreateCpu(OrtDeviceAllocator, OrtMemTypeCPU);
    auto input = Ort::Value::CreateTensor<float>(memory, values.data(), values.size(), shape.data(), 4);
    const char* input_name = input_.c_str();
    const char* output_name = output_.c_str();
    // Run does not change the session, but the C++ wrapper is not const.
    auto outputs = const_cast<Ort::Session&>(session_).Run(Ort::RunOptions{nullptr}, &input_name, &input, 1,
                                                           &output_name, 1);
    return std::move(outputs[0]);
  }

  std::vector<std::string> characters() const {
    Ort::AllocatorWithDefaultOptions allocator;
    auto value = session_.GetModelMetadata().LookupCustomMetadataMapAllocated("character", allocator);
    if (!value) throw std::runtime_error("the recognition model has no character list");
    return text::splitlines(value.get());
  }

 private:
  static Ort::SessionOptions options(int threads) {
    Ort::SessionOptions options;
    options.SetLogSeverityLevel(4);
    options.DisableCpuMemArena();
    options.SetGraphOptimizationLevel(ORT_ENABLE_ALL);
    if (threads > 0) options.SetIntraOpNumThreads(threads);
    return options;
  }

  Ort::Session session_;
  std::string input_, output_;
};

// --- Finding text -----------------------------------------------------------

// The smallest rectangle around the points, from the top left clockwise, and its
// shorter side.
std::pair<Quad, double> smallest_rectangle(const std::vector<cv::Point>& contour) {
  cv::RotatedRect rectangle = cv::minAreaRect(contour);
  cv::Mat corners;
  cv::boxPoints(rectangle, corners);
  std::array<cv::Point2f, 4> p;
  for (int i = 0; i < 4; ++i) p[static_cast<size_t>(i)] = {corners.at<float>(i, 0), corners.at<float>(i, 1)};
  std::stable_sort(p.begin(), p.end(), [](const auto& a, const auto& b) { return a.x < b.x; });
  bool left = p[1].y > p[0].y, right = p[3].y > p[2].y;
  return {{p[left ? 0 : 1], p[right ? 2 : 3], p[right ? 3 : 2], p[left ? 1 : 0]},
          std::min(rectangle.size.width, rectangle.size.height)};
}

// The mean of the map inside the box.
double box_score(const cv::Mat& map, const Quad& box) {
  auto [min_x, max_x] = std::minmax({box[0].x, box[1].x, box[2].x, box[3].x});
  auto [min_y, max_y] = std::minmax({box[0].y, box[1].y, box[2].y, box[3].y});
  int x0 = std::clamp(static_cast<int>(std::floor(min_x)), 0, map.cols - 1);
  int x1 = std::clamp(static_cast<int>(std::ceil(max_x)), 0, map.cols - 1);
  int y0 = std::clamp(static_cast<int>(std::floor(min_y)), 0, map.rows - 1);
  int y1 = std::clamp(static_cast<int>(std::ceil(max_y)), 0, map.rows - 1);
  cv::Mat mask = cv::Mat::zeros(y1 - y0 + 1, x1 - x0 + 1, CV_8UC1);
  std::vector<cv::Point> inside;
  for (const auto& p : box) {
    inside.emplace_back(static_cast<int>(static_cast<float>(static_cast<double>(p.x) - x0)),
                        static_cast<int>(static_cast<float>(static_cast<double>(p.y) - y0)));
  }
  cv::fillPoly(mask, std::vector<std::vector<cv::Point>>{inside}, cv::Scalar(1));
  return cv::mean(map(cv::Range(y0, y1 + 1), cv::Range(x0, x1 + 1)), mask)[0];
}

// The box grown on every side: the model marks only the middle of the letters.
std::vector<cv::Point> grown(const Quad& box) {
  // Area and length as in GEOS, which Python uses through shapely.
  double sum = 0, length = 0;
  for (size_t i = 0; i < 4; ++i) {
    const cv::Point2d before = box[(i + 3) % 4], here = box[i], after = box[(i + 1) % 4];
    if (i > 0) sum += (here.x - static_cast<double>(box[0].x)) * (before.y - after.y);
    length += std::sqrt((after.x - here.x) * (after.x - here.x) + (after.y - here.y) * (after.y - here.y));
  }
  double distance = std::fabs(sum / 2.0) * kUnclipRatio / length;

  ClipperLib::Path path;
  for (const auto& p : box) {
    path.emplace_back(static_cast<ClipperLib::cInt>(p.x), static_cast<ClipperLib::cInt>(p.y));
  }
  ClipperLib::ClipperOffset offset(2.0, 0.25);
  offset.AddPath(path, ClipperLib::jtRound, ClipperLib::etClosedPolygon);
  ClipperLib::Paths paths;
  offset.Execute(paths, distance);
  std::vector<cv::Point> points;
  for (const auto& one : paths) {
    for (const auto& p : one) points.emplace_back(static_cast<int>(p.X), static_cast<int>(p.Y));
  }
  return points;
}

float distance(const cv::Point2f& a, const cv::Point2f& b) {
  float dx = a.x - b.x, dy = a.y - b.y;
  return std::sqrt(dx * dx + dy * dy);
}

// From the top left clockwise, inside the photo.
Quad in_order(Quad p, int height, int width) {
  std::stable_sort(p.begin(), p.end(), [](const auto& a, const auto& b) { return a.x < b.x; });
  if (p[1].y < p[0].y) std::swap(p[0], p[1]);
  if (p[3].y < p[2].y) std::swap(p[2], p[3]);
  Quad ordered = {p[0], p[2], p[3], p[1]};
  for (auto& point : ordered) {
    point.x = std::clamp(point.x, 0.0f, static_cast<float>(width - 1));
    point.y = std::clamp(point.y, 0.0f, static_cast<float>(height - 1));
  }
  return ordered;
}

std::vector<Quad> boxes_in(const cv::Mat& map, int height, int width, std::vector<double>* scores) {
  cv::Mat mask = map > kDetThreshold;  // 255 where text is likely
  cv::dilate(mask, mask, cv::Mat::ones(2, 2, CV_8UC1));
  std::vector<std::vector<cv::Point>> contours;
  cv::findContours(mask, contours, cv::RETR_LIST, cv::CHAIN_APPROX_SIMPLE);
  if (contours.size() > kMaxCandidates) contours.resize(kMaxCandidates);

  std::vector<Quad> boxes;
  for (const auto& contour : contours) {
    auto [inner, inner_side] = smallest_rectangle(contour);
    if (inner_side < kMinBoxSide) continue;
    double score = box_score(map, inner);
    if (kBoxThreshold > score) continue;
    auto outline = grown(inner);
    if (outline.empty()) continue;
    auto [box, side] = smallest_rectangle(outline);
    if (side < kMinBoxSide + 2) continue;
    for (auto& p : box) {
      p.x = std::clamp(std::nearbyint(p.x / static_cast<float>(map.cols) * static_cast<float>(width)), 0.0f,
                       static_cast<float>(width));
      p.y = std::clamp(std::nearbyint(p.y / static_cast<float>(map.rows) * static_cast<float>(height)), 0.0f,
                       static_cast<float>(height));
    }
    box = in_order(box, height, width);
    if (static_cast<int>(distance(box[0], box[1])) <= 3 || static_cast<int>(distance(box[0], box[3])) <= 3) {
      continue;
    }
    boxes.push_back(box);
    if (scores) scores->push_back(score);
  }
  return boxes;
}

// Top to bottom, and left to right within a line.
void sort_boxes(std::vector<Quad>& boxes) {
  std::stable_sort(boxes.begin(), boxes.end(), [](const Quad& a, const Quad& b) { return a[0].y < b[0].y; });
  for (size_t begin = 0; begin < boxes.size();) {
    size_t end = begin + 1;
    while (end < boxes.size() && boxes[end][0].y - boxes[end - 1][0].y < kSameLine) ++end;
    std::stable_sort(boxes.begin() + static_cast<std::ptrdiff_t>(begin),
                     boxes.begin() + static_cast<std::ptrdiff_t>(end),
                     [](const Quad& a, const Quad& b) { return a[0].x < b[0].x; });
    begin = end;
  }
}

// The line inside the box, laid flat. A tall one is turned on its side.
cv::Mat cropped(const cv::Mat& image, const Quad& box) {
  int width = static_cast<int>(std::max(distance(box[0], box[1]), distance(box[2], box[3])));
  int height = static_cast<int>(std::max(distance(box[0], box[3]), distance(box[1], box[2])));
  auto w = static_cast<float>(width), h = static_cast<float>(height);
  std::vector<cv::Point2f> from(box.begin(), box.end()), to = {{0, 0}, {w, 0}, {w, h}, {0, h}};
  cv::Mat out;
  cv::warpPerspective(image, out, cv::getPerspectiveTransform(from, to), cv::Size(width, height),
                      cv::INTER_CUBIC, cv::BORDER_REPLICATE);
  if (static_cast<double>(out.rows) / out.cols >= 1.5) cv::rotate(out, out, cv::ROTATE_90_COUNTERCLOCKWISE);
  return out;
}

// --- Reading lines ----------------------------------------------------------

double shape_ratio(const cv::Mat& line) { return line.cols / static_cast<double>(line.rows); }

// Lines of about the same shape are read together. Equal ones keep their order;
// NumPy's order for those depends on the processor.
std::vector<size_t> by_shape(const std::vector<cv::Mat>& lines) {
  std::vector<size_t> order(lines.size());
  std::iota(order.begin(), order.end(), size_t{0});
  std::stable_sort(order.begin(), order.end(),
                   [&](size_t a, size_t b) { return shape_ratio(lines[a]) < shape_ratio(lines[b]); });
  return order;
}

// Scales a line to the model's height, at most `width` wide, into a zeroed place.
void place_line(const cv::Mat& line, int height, int width, float* out) {
  static const auto values = byte_values(false);
  double wide = std::ceil(height * shape_ratio(line));
  int used = wide > width ? width : static_cast<int>(wide);
  to_planes(resized(line, used, height), values, out, static_cast<size_t>(width), static_cast<size_t>(height));
}

// numpy.mean: the sum is made in pairs, which changes the last digits.
double pairwise_sum(const double* v, size_t n) {
  if (n < 8) {
    double sum = n ? v[0] : 0.0;
    for (size_t i = 1; i < n; ++i) sum += v[i];
    return sum;
  }
  if (n <= 128) {
    double r[8];
    std::copy(v, v + 8, r);
    size_t i = 8;
    for (; i < n - n % 8; i += 8) {
      for (size_t k = 0; k < 8; ++k) r[k] += v[i + k];
    }
    double sum = ((r[0] + r[1]) + (r[2] + r[3])) + ((r[4] + r[5]) + (r[6] + r[7]));
    for (; i < n; ++i) sum += v[i];
    return sum;
  }
  size_t half = n / 2;
  half -= half % 8;
  return pairwise_sum(v, half) + pairwise_sum(v + half, n - half);
}

}  // namespace

// A recognition model with its own list of characters.
struct Reader {
  Model model;
  std::vector<std::string> characters;  // by the model's numbers; 0 is "no letter"

  Reader(const Ort::Env& env, std::string_view bytes, int threads) : model(env, bytes, threads) {
    characters = model.characters();
    characters.insert(characters.begin(), "");
    characters.emplace_back(" ");
  }
};

struct OcrEngine::Impl {
  Ort::Env env{ORT_LOGGING_LEVEL_FATAL, "medrec"};
  Model det, cls;
  Reader rec;
  std::optional<Reader> rest;  // for the lines after the first ones

  Impl(std::string_view det_model, std::string_view cls_model, std::string_view rec_model, int threads,
       std::string_view rest_model)
      : det(env, det_model, threads), cls(env, cls_model, threads), rec(env, rec_model, threads) {
    if (!rest_model.empty()) rest.emplace(env, rest_model, threads);
  }

  std::vector<Quad> find(const cv::Mat& image, OcrTrace* trace) const {
    int shortest = std::min(image.rows, image.cols);
    double ratio = shortest < kDetMinSide ? static_cast<double>(kDetMinSide) / shortest : 1.0;
    int height = to_32(static_cast<int>(image.rows * ratio));
    int width = to_32(static_cast<int>(image.cols * ratio));
    if (height <= 0 || width <= 0) return {};

    static const auto values = byte_values(true);
    std::vector<float> input(static_cast<size_t>(height) * static_cast<size_t>(width) * 3);
    to_planes(resized(image, width, height), values, input.data(), static_cast<size_t>(width),
              static_cast<size_t>(height));
    Ort::Value output = det.run(input, {1, 3, height, width});
    auto shape = output.GetTensorTypeAndShapeInfo().GetShape();
    cv::Mat map(static_cast<int>(shape[2]), static_cast<int>(shape[3]), CV_32FC1,
                output.GetTensorMutableData<float>());
    auto boxes = boxes_in(map, image.rows, image.cols, trace ? &trace->box_scores : nullptr);
    sort_boxes(boxes);
    if (trace) {
      trace->det_input = cv::Mat(3 * height, width, CV_32FC1, input.data()).clone();
      trace->det_output = map.clone();
      trace->boxes = boxes;
    }
    return boxes;
  }

  bool turn_upright(std::vector<cv::Mat>& lines, const std::atomic<bool>* stop, OcrTrace* trace) const {
    auto order = by_shape(lines);
    if (trace) trace->directions.resize(lines.size());
    constexpr size_t size = 3 * kClsHeight * kClsWidth;
    for (size_t begin = 0; begin < lines.size(); begin += kBatch) {
      if (stop && *stop) return false;
      size_t count = std::min(kBatch, lines.size() - begin);
      std::vector<float> input(count * size, 0.0f);
      for (size_t i = 0; i < count; ++i) {
        cv::Mat line = lines[order[begin + i]];
        // The middle of a long line, rather than all of it squeezed together.
        int keep = static_cast<int>(std::ceil(line.rows * kClsWidth / static_cast<double>(kClsHeight)));
        if (line.cols > keep) line = line.colRange((line.cols - keep) / 2, (line.cols - keep) / 2 + keep);
        place_line(line, kClsHeight, kClsWidth, input.data() + i * size);
      }
      Ort::Value output = cls.run(input, {static_cast<int64_t>(count), 3, kClsHeight, kClsWidth});
      const float* scores = output.GetTensorData<float>();
      for (size_t i = 0; i < count; ++i, scores += 2) {
        int direction = scores[1] > scores[0] ? 1 : 0;
        cv::Mat& line = lines[order[begin + i]];
        if (direction == 1 && scores[1] > kClsThreshold) {
          cv::Mat turned;
          cv::rotate(line, turned, cv::ROTATE_180);
          line = turned;
        }
        if (trace) trace->directions[order[begin + i]] = {direction, scores[direction]};
      }
    }
    return true;
  }

  // One row for each step along the line, one score for each character.
  static std::pair<std::string, double> decoded(const std::vector<std::string>& characters, const float* scores,
                                                size_t steps, size_t classes) {
    std::string text;
    std::vector<double> confidences;
    size_t before = 0;
    for (size_t step = 0; step < steps; ++step, scores += classes) {
      auto best = static_cast<size_t>(std::max_element(scores, scores + classes) - scores);
      if (best != 0 && !(step > 0 && best == before)) {
        text += characters.at(best);
        confidences.push_back(text::round_to(static_cast<double>(scores[best]), 5));
      }
      before = best;
    }
    if (confidences.empty()) return {text, 0.0};
    double mean = pairwise_sum(confidences.data(), confidences.size()) / static_cast<double>(confidences.size());
    return {text, std::nearbyint(mean * 1e5) / 1e5};
  }

  bool read(const Reader& reader, const std::vector<cv::Mat>& lines, const std::atomic<bool>* stop,
            std::vector<std::pair<std::string, double>>& found) const {
    found.assign(lines.size(), {});
    auto order = by_shape(lines);
    for (size_t begin = 0; begin < lines.size(); begin += kBatch) {
      if (stop && *stop) return false;
      size_t count = std::min(kBatch, lines.size() - begin);
      double widest = static_cast<double>(kRecWidth) / kRecHeight;
      for (size_t i = 0; i < count; ++i) widest = std::max(widest, shape_ratio(lines[order[begin + i]]));
      int width = static_cast<int>(kRecHeight * widest);
      size_t size = 3 * static_cast<size_t>(kRecHeight) * static_cast<size_t>(width);
      std::vector<float> input(count * size, 0.0f);
      for (size_t i = 0; i < count; ++i) {
        place_line(lines[order[begin + i]], kRecHeight, width, input.data() + i * size);
      }
      Ort::Value output = reader.model.run(input, {static_cast<int64_t>(count), 3, kRecHeight, width});
      auto shape = output.GetTensorTypeAndShapeInfo().GetShape();
      auto steps = static_cast<size_t>(shape[1]), classes = static_cast<size_t>(shape[2]);
      const float* scores = output.GetTensorData<float>();
      for (size_t i = 0; i < count; ++i) {
        found[order[begin + i]] = decoded(reader.characters, scores + i * steps * classes, steps, classes);
      }
    }
    return true;
  }
};

OcrEngine::OcrEngine(std::string_view det_model, std::string_view cls_model, std::string_view rec_model,
                     int threads, std::string_view rest_model)
    : impl_(new Impl(det_model, cls_model, rec_model, threads, rest_model)) {}

OcrEngine::~OcrEngine() = default;

bool OcrEngine::has_rest_model() const { return impl_->rest.has_value(); }

std::vector<OcrLine> OcrEngine::read(const cv::Mat& photo, OcrTrace* trace) const {
  FoundLines lines = find(photo, trace);
  std::vector<size_t> all(lines.boxes.size());
  std::iota(all.begin(), all.end(), size_t{0});
  read(lines, all, nullptr, trace);
  return result(lines);
}

FoundLines OcrEngine::find(const cv::Mat& photo, OcrTrace* trace) const {
  CV_Assert(photo.type() == CV_8UC3 && !photo.empty());
  cv::Mat image = within_bounds(photo);
  FoundLines lines;
  lines.photo = photo.size();
  lines.ratio_h = static_cast<float>(static_cast<double>(photo.rows) / image.rows);
  lines.ratio_w = static_cast<float>(static_cast<double>(photo.cols) / image.cols);
  lines.bar = pad(image);
  if (trace) trace->resized = image.clone();

  lines.boxes = impl_->find(image, trace);
  for (const Quad& box : lines.boxes) lines.crops.push_back(cropped(image, box));
  lines.text.resize(lines.boxes.size());
  if (trace) trace->crops = lines.crops;
  return lines;
}

bool OcrEngine::read(FoundLines& lines, const std::vector<size_t>& which, const std::atomic<bool>* stop,
                     OcrTrace* trace, bool rest) const {
  if (which.empty()) return true;
  std::vector<cv::Mat> crops;
  for (size_t i : which) crops.push_back(std::move(lines.crops[i]));
  std::vector<std::pair<std::string, double>> text;
  const Reader& reader = rest && impl_->rest ? *impl_->rest : impl_->rec;
  if (!impl_->turn_upright(crops, stop, trace) || !impl_->read(reader, crops, stop, text)) return false;
  if (trace) trace->read = text;
  for (size_t i = 0; i < which.size(); ++i) lines.text[which[i]] = std::move(text[i]);
  return true;
}

std::vector<OcrLine> OcrEngine::result(const FoundLines& lines) {
  std::vector<OcrLine> found;
  for (size_t i = 0; i < lines.boxes.size(); ++i) {
    const auto& [text, score] = lines.text[i];
    if (text::strip(text).empty() || score < kTextScore) continue;
    OcrLine line{lines.boxes[i], text, score};
    for (auto& p : line.box) {
      p.x = std::clamp(p.x * lines.ratio_w, 0.0f, static_cast<float>(lines.photo.width));
      p.y = std::clamp((p.y - static_cast<float>(lines.bar)) * lines.ratio_h, 0.0f,
                       static_cast<float>(lines.photo.height));
    }
    found.push_back(std::move(line));
  }
  return found;
}

}  // namespace medrec
