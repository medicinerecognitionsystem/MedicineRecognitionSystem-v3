// The core from the command line: for a quick look at one photo, and for the
// comparison with v2 in tools/compare.
//
//   medrec_tool scan <photo>              the names, as JSON
//   medrec_tool batch <list.txt> [threads]  every photo in the list, one JSON line each
//   medrec_tool steps <list.txt> <n> [threads]  the same in one step and in two
//   medrec_tool mixed <list.txt> [threads]  in two steps, with the tiny model for the rest
//   medrec_tool trace <photo> <folder>    what each step made, for trace.py
//   medrec_tool rules                     answers JSON questions from standard input
//
// It finds models and data in MEDREC_FOLDER, or in the current folder.
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <nlohmann/json.hpp>
#include <opencv2/imgcodecs.hpp>

#ifdef _WIN32
#  include <windows.h>
#  include <psapi.h>
#  pragma comment(lib, "psapi.lib")
#  include <fcntl.h>
#  include <io.h>
#endif

#include "label_text.h"
#include "label_words.h"
#include "matcher.h"
#include "medrec/core.h"
#include "ocr.h"
#include "text.h"

using nlohmann::json;
namespace fs = std::filesystem;

static std::string folder() {
  const char* set = std::getenv("MEDREC_FOLDER");
  return set ? set : ".";
}

static std::string contents(const fs::path& path) {
  std::ifstream file(path, std::ios::binary);
  if (!file) throw std::runtime_error("cannot open " + path.string());
  return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}

static double peak_mb() {
#ifdef _WIN32
  PROCESS_MEMORY_COUNTERS counters{};
  GetProcessMemoryInfo(GetCurrentProcess(), &counters, sizeof counters);
  return static_cast<double>(counters.PeakWorkingSetSize) / (1024 * 1024);
#else
  return 0;
#endif
}

static int batch(const char* list, int threads) {
  auto core = medrec::Core::from_folder(folder(), threads);
  std::ifstream photos(list);
  std::string photo;
  bool warm = false;
  while (std::getline(photos, photo)) {
    if (!photo.empty() && photo.back() == '\r') photo.pop_back();
    std::string bytes = contents(photo);
    if (!warm) core->scan_encoded(bytes);  // the first one is slower
    warm = true;
    auto start = std::chrono::steady_clock::now();
    medrec::Scan scan = core->scan_encoded(bytes);
    std::chrono::duration<double> seconds = std::chrono::steady_clock::now() - start;
    json out = json::parse(medrec::scan_json(scan));
    out["photo"] = fs::path(photo).filename().string();
    out["seconds"] = seconds.count();
    out["peak_mb"] = peak_mb();
    std::cout << out.dump() << std::endl;
  }
  return 0;
}

// Each photo in one step and then in two, with the n tallest lines first.
static int steps(const char* list, int first_lines, int threads) {
  using clock = std::chrono::steady_clock;
  auto since = [](clock::time_point start) { return std::chrono::duration<double>(clock::now() - start).count(); };
  auto core = medrec::Core::from_folder(folder(), threads);
  std::ifstream photos(list);
  std::string photo;
  bool warm = false;
  while (std::getline(photos, photo)) {
    if (!photo.empty() && photo.back() == '\r') photo.pop_back();
    std::string bytes = contents(photo);
    if (!warm) core->scan_encoded(bytes);
    warm = true;
    json out;
    out["photo"] = photo;
    auto start = clock::now();
    medrec::Scan one = core->scan_encoded(bytes);
    out["one_seconds"] = since(start);
    start = clock::now();
    auto in_steps = core->steps_encoded(bytes, first_lines);
    medrec::Scan first = in_steps->first().value();
    out["first_seconds"] = since(start);
    out["more"] = in_steps->more();
    medrec::Scan full = in_steps->full().value();
    out["full_seconds"] = since(start);
    out["one"] = json::parse(medrec::scan_json(one));
    out["first"] = json::parse(medrec::scan_json(first));
    out["full"] = json::parse(medrec::scan_json(full));
    std::cout << out.dump() << std::endl;
  }
  return 0;
}

// The time for finding the lines is measured apart, by finding them once more.
static int mixed(const char* list, int threads) {
  using clock = std::chrono::steady_clock;
  auto since = [](clock::time_point start) { return std::chrono::duration<double>(clock::now() - start).count(); };
  auto file = [](const char* name) { return contents(fs::path(folder()) / name); };
  std::string det = file("models/PP-OCRv6_det_small.onnx"), cls = file("models/ch_ppocr_mobile_v2.0_cls_mobile.onnx"),
              rec = file("models/PP-OCRv6_rec_small.onnx"), tiny = file("models/PP-OCRv6_rec_tiny.onnx");
  std::string a = file("data/ingredients.txt"), b = file("data/ingredients_extra.txt"), c = file("data/brands_nepal.csv");
  medrec::Core core(medrec::Files{det, cls, rec, a, b, c, tiny}, threads);
  medrec::OcrEngine finder(det, cls, rec, threads);
  std::ifstream photos(list);
  std::string photo;
  bool warm = false;
  while (std::getline(photos, photo)) {
    if (!photo.empty() && photo.back() == '\r') photo.pop_back();
    std::string bytes = contents(photo);
    cv::Mat image = cv::imdecode(std::vector<uchar>(bytes.begin(), bytes.end()), cv::IMREAD_COLOR);
    if (!warm) {
      finder.find(image);
      core.steps_encoded(bytes)->full();
      warm = true;
    }
    json out;
    out["photo"] = photo;
    auto start = clock::now();
    out["found"] = finder.find(image).boxes.size();
    out["find_seconds"] = since(start);
    auto steps = core.steps_encoded(bytes);
    start = clock::now();
    medrec::Scan first = steps->first().value();
    out["first_seconds"] = since(start);  // with finding
    out["more"] = steps->more();
    start = clock::now();
    medrec::Scan full = steps->full().value();
    out["rest_seconds"] = since(start);
    out["first"] = json::parse(medrec::scan_json(first));
    out["full"] = json::parse(medrec::scan_json(full));
    std::cout << out.dump() << std::endl;
  }
  return 0;
}

static int trace(const char* photo, const fs::path& out) {
  std::string det = contents(fs::path(folder()) / "models/PP-OCRv6_det_small.onnx");
  std::string cls = contents(fs::path(folder()) / "models/ch_ppocr_mobile_v2.0_cls_mobile.onnx");
  std::string rec = contents(fs::path(folder()) / "models/PP-OCRv6_rec_small.onnx");
  medrec::OcrEngine engine(det, cls, rec);
  std::string bytes = contents(photo);
  cv::Mat image = cv::imdecode(std::vector<uchar>(bytes.begin(), bytes.end()), cv::IMREAD_COLOR);
  medrec::OcrTrace trace;
  auto lines = engine.read(image, &trace);

  fs::create_directories(out);
  json index;
  auto save = [&](const std::string& name, const cv::Mat& mat) {
    cv::Mat whole = mat.isContinuous() ? mat : mat.clone();
    std::ofstream(out / (name + ".bin"), std::ios::binary)
        .write(reinterpret_cast<const char*>(whole.data), static_cast<std::streamsize>(whole.total() * whole.elemSize()));
    index["shapes"][name] = {whole.rows, whole.cols, whole.channels()};
  };
  save("image", image);
  save("resized", trace.resized);
  save("det_input", trace.det_input);
  save("det_output", trace.det_output);
  for (size_t i = 0; i < trace.crops.size(); ++i) save("crop" + std::to_string(i), trace.crops[i]);
  for (const auto& box : trace.boxes) {
    json corners;
    for (const auto& p : box) corners.push_back({p.x, p.y});
    index["boxes"].push_back(corners);
  }
  index["box_scores"] = trace.box_scores;
  index["directions"] = trace.directions;
  index["read"] = trace.read;
  for (const auto& line : lines) {
    json corners;
    for (const auto& p : line.box) corners.push_back({p.x, p.y});
    index["lines"].push_back({corners, line.text, line.score});
  }
  std::ofstream(out / "index.json") << index.dump();
  return 0;
}

// One JSON question a line, one JSON answer a line.
static int rules() {
  std::string root = folder();
  auto matcher = [&](double threshold, double margin) {
    std::string a = contents(fs::path(root) / "data/ingredients.txt"),
                b = contents(fs::path(root) / "data/ingredients_extra.txt"),
                c = contents(fs::path(root) / "data/brands_nepal.csv");
    return medrec::MedicineMatcher({a, b}, c, threshold, margin);
  };
  auto shipped = matcher(85, 8);
  std::string line;
  while (std::getline(std::cin, line)) {
    json ask = json::parse(line), out;
    std::string what = ask["ask"];
    try {
      if (what == "read") {
        medrec::Reading reading = shipped.read(ask["lines"].get<std::vector<std::string>>());
        out = {{"matches", json::array()}, {"uncertain", json::array()}};
        for (const auto& m : reading.matches) {
          out["matches"].push_back({m.name, m.confidence, m.printed_as, m.matched_by});
        }
        for (const auto& u : reading.uncertain) out["uncertain"].push_back({u.printed_as, u.candidates});
      } else if (what == "words") {
        out = medrec::words_in(ask["text"].get<std::string>());
      } else if (what == "references") {
        out = medrec::label_text::mark_references(ask["text"]);
      } else if (what == "points") {
        out = medrec::label_text::points(ask["text"], ask["name"].get<std::string>());
      } else if (what == "label") {
        auto info = medrec::read_label(ask["body"].get<std::string>(), ask["name"]);
        if (info) out = {info->generic_name, info->purpose, info->do_not_use};
      } else if (what == "lookup") {
        // Answers the requests with the ones given, then with "failed".
        medrec::MemoryStore store;
        medrec::LabelLookup lookup(ask["names"].get<std::vector<std::string>>(), store);
        json asked = json::array(), results = json::array();
        while (const auto* request = lookup.next()) {
          asked.push_back({request->url, request->timeout_ms});
          size_t at = asked.size() - 1;
          medrec::HttpAnswer answer;
          if (at < ask["answers"].size()) {
            const json& given = ask["answers"][at];
            if (given[0] == "response") answer = medrec::HttpAnswer::response(given[1], given[2]);
            if (given[0] == "timeout") answer = medrec::HttpAnswer::timeout();
          }
          lookup.answer(answer);
        }
        for (const auto& result : lookup.results()) {
          json info;
          if (result.info) info = {result.info->generic_name, result.info->purpose, result.info->do_not_use};
          results.push_back({medrec::to_string(result.status), info});
        }
        out = {asked, results};
      } else if (what == "case") {
        std::string text = ask["text"];
        using namespace medrec::text;
        out = {lower(text), upper(text), capitalize(text), title(text), strip(text),
               decomposed_without_marks(text), split_whitespace(text), splitlines(text)};
      }
    } catch (const std::exception& e) {
      out = {{"error", e.what()}};
    }
    std::cout << out.dump() << "\n";
  }
  return 0;
}

int main(int argc, char** argv) {
  std::string command = argc > 1 ? argv[1] : "";
#ifdef _WIN32
  _setmode(_fileno(stdin), _O_BINARY);
  _setmode(_fileno(stdout), _O_BINARY);
#endif
  try {
    if (command == "scan" && argc == 3) {
      std::cout << medrec::scan_json(medrec::Core::from_folder(folder())->scan_encoded(contents(argv[2]))) << "\n";
      return 0;
    }
    if (command == "batch" && argc >= 3) return batch(argv[2], argc > 3 ? std::atoi(argv[3]) : 0);
    if (command == "steps" && argc >= 4) {
      return steps(argv[2], std::atoi(argv[3]), argc > 4 ? std::atoi(argv[4]) : 0);
    }
    if (command == "mixed" && argc >= 3) return mixed(argv[2], argc > 3 ? std::atoi(argv[3]) : 0);
    if (command == "trace" && argc == 4) return trace(argv[2], argv[3]);
    if (command == "rules") return rules();
  } catch (const std::exception& e) {
    std::cerr << e.what() << "\n";
    return 1;
  }
  std::cerr << "medrec_tool scan <photo> | batch <list> [threads] | steps <list> <n> [threads] | mixed <list> [threads] | trace <photo> <folder> | rules\n";
  return 2;
}
