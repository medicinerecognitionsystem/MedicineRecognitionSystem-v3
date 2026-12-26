// Reads the text in a photo: the steps of the Python package rapidocr 3.10.1 with
// the settings v2 uses (its own config.yaml), and the same three models.
//
//   resize -> find text (DB) -> crop each line -> turn upside-down lines ->
//   read each line (CTC) -> drop what is empty or below 0.5
#pragma once

#include <array>
#include <atomic>
#include <memory>
#include <opencv2/core.hpp>
#include <string>
#include <string_view>
#include <vector>

namespace medrec {

struct OcrLine {
  std::array<cv::Point2f, 4> box;  // in the photo's pixels, clockwise from the top left
  std::string text;
  double score = 0;  // 0 to 1
};

// The lines found in a photo, and the text of those that were read so far.
struct FoundLines {
  cv::Size photo;
  float ratio_w = 1, ratio_h = 1;                  // from the resized photo to the photo
  int bar = 0;                                     // the padding above it
  std::vector<std::array<cv::Point2f, 4>> boxes;   // in reading order
  std::vector<cv::Mat> crops;                      // laid flat; empty once read
  std::vector<std::pair<std::string, double>> text;  // empty until read
};

// What each step made, for comparing with Python. See tools/medrec_tool.cpp.
struct OcrTrace {
  cv::Mat resized;                               // after the size limits and padding
  cv::Mat det_input, det_output;                 // 3 x H x W and H x W, 32-bit floats
  std::vector<std::array<cv::Point2f, 4>> boxes;  // in reading order
  std::vector<double> box_scores;                // in the order they were found
  std::vector<cv::Mat> crops;
  std::vector<std::pair<int, float>> directions;  // 1 is upside down
  std::vector<std::pair<std::string, double>> read;
};

class OcrEngine {
 public:
  // The contents of the three .onnx files. threads = 0 lets ONNX Runtime choose.
  // rest_model: a second recognition model for read() with `rest`; empty for none.
  OcrEngine(std::string_view det_model, std::string_view cls_model, std::string_view rec_model,
            int threads = 0, std::string_view rest_model = {});
  ~OcrEngine();

  // `image` is 8-bit BGR. Safe to call from several threads.
  std::vector<OcrLine> read(const cv::Mat& image, OcrTrace* trace = nullptr) const;

  // The same in parts. `which` are numbers of lines that were not read yet.
  // Returns false if `stop` became true, which is looked at before each group of six.
  FoundLines find(const cv::Mat& image, OcrTrace* trace = nullptr) const;
  bool read(FoundLines& lines, const std::vector<size_t>& which, const std::atomic<bool>* stop = nullptr,
            OcrTrace* trace = nullptr, bool rest = false) const;
  static std::vector<OcrLine> result(const FoundLines& lines);
  bool has_rest_model() const;

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace medrec
