// The whole core, through both interfaces. From v2's tests/test_api.py and
// test_image_processor.py, plus a photo made here so that no packet is needed.
#include <algorithm>
#include <atomic>
#include <cstring>
#include <fstream>
#include <iterator>
#include <nlohmann/json.hpp>
#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>
#include <stdexcept>
#include <thread>

#include "check.h"
#include "medrec/c_api.h"
#include "medrec/core.h"
#include "ocr.h"

using namespace medrec;
using nlohmann::json;

namespace {

const Core& core() {
  static const auto one = Core::from_folder(MEDREC_ROOT);
  return *one;
}

// Drawn for these tests: "Ibuprofen 400 mg" and "Tablets", black on white.
cv::Mat packet() {
  cv::Mat image = cv::imread(std::string(MEDREC_ROOT) + "/tests/packet.png");
  if (image.empty()) throw std::runtime_error("tests/packet.png is missing");
  return image;
}

std::string encoded(const cv::Mat& image, const char* extension) {
  std::vector<uchar> bytes;
  cv::imencode(extension, image, bytes);
  return {bytes.begin(), bytes.end()};
}

std::vector<TextLine> lines(std::initializer_list<const char*> texts) {
  std::vector<TextLine> out;
  for (const char* text : texts) out.push_back({text, 1.0, {}});
  return out;
}

std::string taken(char* text) {
  std::string out = text ? text : "(null)";
  medrec_free(text);
  return out;
}

const char* kLabel = R"({"results":[{"purpose":["Pain reliever"],"do_not_use":["If allergic to NSAIDs"]}]})";
const char* kAnswer =
    R"({"genericName":"Ibuprofen","purpose":["Pain reliever"],"do_not_use":["If allergic to nsaids"],)"
    R"("medicines":[{"name":"Ibuprofen","confidence":100,"matchedBy":"ingredient",)"
    R"("printedAs":"ibuprofen","labelStatus":"found"}]})";

}  // namespace

TEST(reads_a_photo_in_every_format) {
  for (const char* extension : {".jpg", ".png", ".bmp", ".webp", ".tiff"}) {
    Scan scan = core().scan_encoded(encoded(packet(), extension));
    CHECK_EQ(std::string(to_string(scan.status)), std::string("found"));
    CHECK_EQ(scan.medicines.at(0).display_name, std::string("Ibuprofen"));
    CHECK(scan.lines.at(0).corners[0][0] > 30 && scan.lines.at(0).corners[2][1] < 200);
  }
}

TEST(pixels_give_the_same_as_a_file) {
  cv::Mat bgr = packet();
  std::string wanted = scan_json(core().scan_encoded(encoded(bgr, ".png")));
  struct Case { int conversion; PixelFormat format; };
  for (Case c : {Case{cv::COLOR_BGR2RGB, PixelFormat::rgb}, Case{cv::COLOR_BGR2RGBA, PixelFormat::rgba},
                 Case{cv::COLOR_BGR2BGRA, PixelFormat::bgra}}) {
    cv::Mat other;
    cv::cvtColor(bgr, other, c.conversion);
    CHECK_EQ(scan_json(core().scan_pixels(other.data, other.cols, other.rows, other.step, c.format)), wanted);
  }
  // Rows with unused bytes at the end.
  cv::Mat wide(bgr.rows, bgr.cols + 7, CV_8UC3, cv::Scalar(0, 0, 0));
  bgr.copyTo(wide.colRange(0, bgr.cols));
  CHECK_EQ(scan_json(core().scan_pixels(wide.data, bgr.cols, bgr.rows, wide.step, PixelFormat::bgr)), wanted);
}

TEST(an_upside_down_photo_is_read) {
  cv::Mat turned;
  cv::rotate(packet(), turned, cv::ROTATE_180);
  CHECK_EQ(core().scan_encoded(encoded(turned, ".png")).medicines.at(0).name, std::string("ibuprofen"));
}

TEST(several_threads_can_share_one_core) {
  std::string photo = encoded(packet(), ".png"), wanted = scan_json(core().scan_encoded(photo));
  std::vector<std::string> answers(4);
  std::vector<std::thread> threads;
  for (std::string& answer : answers) {
    threads.emplace_back([&] { answer = scan_json(core().scan_encoded(photo)); });
  }
  for (std::thread& thread : threads) thread.join();
  for (const std::string& answer : answers) CHECK_EQ(answer, wanted);
}

TEST(photos_without_text) {
  for (cv::Size size : {cv::Size(60, 40), cv::Size(1, 1), cv::Size(3000, 100), cv::Size(900, 900)}) {
    Scan scan = core().scan_encoded(encoded(cv::Mat(size, CV_8UC3, cv::Scalar(255, 255, 255)), ".png"));
    CHECK_EQ(std::string(to_string(scan.status)), std::string("nothing"));
    CHECK_EQ(scan.message, std::string("No medicines detected in the image"));
  }
}

TEST(a_photo_that_is_too_narrow_is_an_error) {
  // v2's server answers 500 to this one. Here C++ throws and C gives NULL.
  std::string strip = encoded(cv::Mat(5, 3000, CV_8UC3, cv::Scalar(255, 255, 255)), ".png");
  bool threw = false;
  try {
    core().scan_encoded(strip);
  } catch (const std::exception&) {
    threw = true;
  }
  CHECK(threw);
}

TEST(what_is_not_a_picture) {
  for (std::string bytes : {"", "this is not an image", "\xff\xd8\xff"}) {
    CHECK_EQ(std::string(to_string(core().scan_encoded(bytes).status)), std::string("bad_image"));
  }
  CHECK_EQ(std::string(to_string(core().scan_pixels(nullptr, 5, 5, 15, PixelFormat::bgr).status)),
           std::string("bad_image"));
}

TEST(short_and_doubtful_lines_are_left_out) {
  std::vector<TextLine> all = lines({"Iron"});
  all.push_back({"Ibuprofen", 0.25, {}});  // must be above, not at
  all.push_back({"zinc", 0.9, {}});
  Scan scan = core().match_lines(all);
  CHECK_EQ(scan.medicines.size(), size_t{1});
  CHECK_EQ(scan.medicines.at(0).name, std::string("zinc"));
  CHECK_EQ(scan.lines.size(), size_t{3});
  CHECK(core().match_lines(lines({"Tablets", "400mg"})).status == ScanStatus::nothing);
}

TEST(a_doubtful_name_says_what_it_could_be) {
  // Halfway between the two.
  Scan scan = core().match_lines(lines({"prednisoone"}));
  CHECK_EQ(std::string(to_string(scan.status)), std::string("uncertain"));
  CHECK(scan.message.rfind("Could be Predniso", 0) == 0);
  CHECK(scan.message.find(" or ") != std::string::npos);
  CHECK(scan.message.find(". Check the packet") != std::string::npos);
  CHECK(scan.medicines.empty());
}

TEST(the_answer_is_v2s) {
  Scan scan = core().match_lines(lines({"Ibuprofen 400 mg"}));
  MemoryStore store;
  LabelLookup lookup = core().look_up(scan, store);
  while (auto* request = lookup.next()) {
    bool fda = request->url.find("api.fda.gov") != std::string::npos;
    lookup.answer(HttpAnswer::response(fda ? 200 : 404, fda ? kLabel : ""));
  }
  CHECK_EQ(response_json(scan, lookup.results()), std::string(kAnswer));
}

TEST(a_medicine_without_a_label_is_still_reported) {
  Scan scan = core().match_lines(lines({"Aspirin", "Ibuprofen"}));
  std::vector<LabelResult> labels = {{LabelStatus::no_label, {}},
                                     {LabelStatus::found, LabelInfo{"ibuprofen", "pain reliever", ""}}};
  json answer = json::parse(response_json(scan, labels));
  CHECK_EQ(answer["genericName"].get<std::string>(), std::string("Aspirin, Ibuprofen"));
  CHECK_EQ(answer["purpose"].dump(), std::string(R"(["","Pain reliever"])"));
  CHECK_EQ(answer["medicines"][0]["labelStatus"].get<std::string>(), std::string("no_label"));
  CHECK(!answer["medicines"][0].contains("strength"));  // v2 had it at first
  // Asked before any answer arrived.
  answer = json::parse(response_json(scan, {}));
  CHECK_EQ(answer["medicines"][1]["labelStatus"].get<std::string>(), std::string("unreachable"));
}

TEST(the_c_interface_does_all_of_it) {
  char* error = nullptr;
  CHECK(medrec_core_open("no such folder", 0, &error) == nullptr);
  CHECK(taken(error).find("cannot open") != std::string::npos);
  medrec_core* c = medrec_core_open(MEDREC_ROOT, 0, &error);
  CHECK(c != nullptr);
  CHECK(error == nullptr);

  std::string photo = encoded(packet(), ".jpg");
  medrec_scan* scan = medrec_scan_encoded(c, photo.data(), photo.size());
  json names = json::parse(taken(medrec_scan_json(scan)));
  CHECK_EQ(names["status"].get<std::string>(), std::string("found"));
  CHECK_EQ(names["medicines"][0]["name"].get<std::string>(), std::string("Ibuprofen"));

  medrec_lookup* lookup = medrec_lookup_start(c, scan);
  medrec_scan_free(scan);
  medrec_request request;
  int asked = 0;
  while (medrec_lookup_next(lookup, &request)) {
    ++asked;
    if (std::strstr(request.url, "api.fda.gov")) {
      medrec_lookup_answer(lookup, MEDREC_RESPONSE, 200, kLabel, std::strlen(kLabel));
    } else {
      medrec_lookup_answer(lookup, MEDREC_FAILED, 0, nullptr, 0);
    }
  }
  CHECK_EQ(asked, 2);
  CHECK_EQ(taken(medrec_lookup_json(lookup)), std::string(kAnswer));
  medrec_lookup_free(lookup);

  std::string saved = taken(medrec_store_save(c));
  CHECK(saved.find("ibuprofen") != std::string::npos);
  CHECK_EQ(medrec_store_load(c, saved.c_str()), 1);
  CHECK_EQ(medrec_store_load(c, "nonsense"), 0);

  // Again, without loading the models. The label is remembered.
  scan = medrec_scan_encoded(c, photo.data(), photo.size());
  lookup = medrec_lookup_start(c, scan);
  CHECK_EQ(medrec_lookup_next(lookup, &request), 0);
  CHECK_EQ(taken(medrec_lookup_json(lookup)), std::string(kAnswer));
  medrec_lookup_free(lookup);
  medrec_scan_free(scan);
  medrec_core_close(c);
}

// Small print above and below one large name, to have more lines than are read first.
cv::Mat full_packet() {
  cv::Mat large = packet(), small, image(1100, large.cols, CV_8UC3, cv::Scalar(255, 255, 255));
  cv::resize(large, small, cv::Size(), 0.4, 0.4, cv::INTER_AREA);
  int y = 0;
  for (; y + small.rows <= 350; y += small.rows) small.copyTo(image(cv::Rect(0, y, small.cols, small.rows)));
  large.copyTo(image(cv::Rect(0, y, large.cols, large.rows)));
  for (y += large.rows; y + small.rows <= image.rows; y += small.rows) {
    small.copyTo(image(cv::Rect(0, y, small.cols, small.rows)));
  }
  return image;
}

TEST(the_largest_lines_can_be_read_first) {
  std::string photo = encoded(full_packet(), ".png");
  Scan whole = core().scan_encoded(photo);
  CHECK(whole.lines.size() > 4);
  auto steps = core().steps_encoded(photo, 2);
  std::optional<Scan> first = steps->first();
  CHECK(steps->more());
  CHECK_EQ(first->lines.size(), size_t{2});
  auto height = [](const TextLine& line) { return line.corners[3][1] - line.corners[0][1]; };
  float smallest = std::min(height(first->lines[0]), height(first->lines[1]));
  CHECK(first->lines[0].corners[0][1] <= first->lines[1].corners[0][1]);  // still in reading order
  CHECK_EQ(std::string(to_string(first->status)), std::string("found"));
  CHECK_EQ(first->medicines.at(0).name, std::string("ibuprofen"));

  std::optional<Scan> full = steps->full();
  CHECK(!steps->more());
  CHECK_EQ(full->lines.size(), whole.lines.size());
  int taller = 0;
  for (size_t i = 0; i < full->lines.size(); ++i) {
    CHECK(full->lines[i].corners == whole.lines[i].corners);
    taller += height(full->lines[i]) > smallest;
  }
  CHECK(taller <= 1);
  CHECK_EQ(full->medicines.at(0).name, whole.medicines.at(0).name);
  // Asking again reads nothing again and changes nothing.
  CHECK_EQ(scan_json(*steps->full()), scan_json(*full));
  // Without asking for the first result.
  CHECK_EQ(scan_json(*core().steps_encoded(photo, 2)->full()), scan_json(*full));
}

TEST(few_lines_give_one_result) {
  cv::Mat image = packet();
  std::string photo = encoded(image, ".png"), wanted = scan_json(core().scan_encoded(photo));
  auto lines = static_cast<int>(core().scan_encoded(photo).lines.size());
  for (int first_lines : {lines, kFirstLines, 0, -1}) {
    auto steps = core().steps_encoded(photo, first_lines);
    CHECK_EQ(scan_json(*steps->first()), wanted);
    CHECK(!steps->more());
    CHECK_EQ(scan_json(*steps->full()), wanted);
  }
  // The pixels are copied, so the caller may reuse them.
  auto steps = core().steps_pixels(image.data, image.cols, image.rows, image.step, PixelFormat::bgr);
  image.setTo(cv::Scalar(255, 255, 255));
  CHECK_EQ(scan_json(*steps->first()), wanted);
}

TEST(steps_without_text_or_picture) {
  auto steps = core().steps_encoded(encoded(cv::Mat(300, 300, CV_8UC3, cv::Scalar(255, 255, 255)), ".png"));
  CHECK(steps->first()->status == ScanStatus::nothing);
  CHECK(!steps->more());
  steps = core().steps_encoded("this is not an image");
  CHECK(steps->first()->status == ScanStatus::bad_image);
  CHECK(!steps->more());
  CHECK(steps->full()->status == ScanStatus::bad_image);
}

TEST(steps_can_be_stopped) {
  std::string photo = encoded(full_packet(), ".png");
  auto steps = core().steps_encoded(photo, 2);
  steps->stop();
  CHECK(!steps->first());
  steps = core().steps_encoded(photo, 2);
  CHECK(steps->first().has_value());
  steps->stop();
  CHECK(!steps->full());
  CHECK(!steps->full());

  // From another thread, during the reading. Whether it still finishes is chance,
  // but it must end, and the core must go on working.
  steps = core().steps_encoded(photo, 2);
  std::thread reader([&] { steps->full(); });
  steps->stop();
  reader.join();
  CHECK(!steps->full());
  CHECK(core().scan_encoded(photo).status == ScanStatus::found);
}

TEST(a_stop_is_noticed_between_groups_of_lines) {
  auto contents = [](const char* name) {
    std::ifstream file(std::string(MEDREC_ROOT) + "/models/" + name, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(file), {});
  };
  OcrEngine engine(contents("PP-OCRv6_det_small.onnx"), contents("ch_ppocr_mobile_v2.0_cls_mobile.onnx"),
                   contents("PP-OCRv6_rec_small.onnx"));
  FoundLines lines = engine.find(full_packet());
  std::atomic<bool> stop{true};
  CHECK(!engine.read(lines, {0}, &stop));
  CHECK(OcrEngine::result(lines).empty());
}

TEST(an_early_result_can_change) {
  // Why only the names are shown early, and a brand's can be replaced.
  Scan early = core().match_lines(lines({"Disprin"}));
  Scan full = core().match_lines(lines({"Disprin", "Paracetamol 500 mg"}));
  CHECK_EQ(early.medicines.at(0).matched_by, std::string("brand"));
  CHECK_EQ(full.medicines.size(), size_t{1});
  CHECK_EQ(full.medicines.at(0).name, std::string("paracetamol"));
}

TEST(the_c_interface_reads_in_steps) {
  char* error = nullptr;
  medrec_core* c = medrec_core_open(MEDREC_ROOT, 0, &error);
  cv::Mat image = full_packet();
  medrec_steps* steps = medrec_steps_pixels(c, image.data, image.cols, image.rows, image.step, MEDREC_BGR, 2);
  medrec_scan* early = medrec_steps_first(steps);
  CHECK_EQ(medrec_steps_more(steps), 1);
  medrec_scan* full = medrec_steps_full(steps);
  CHECK_EQ(medrec_steps_more(steps), 0);
  medrec_steps_free(steps);
  json first = json::parse(taken(medrec_scan_json(early))), all = json::parse(taken(medrec_scan_json(full)));
  CHECK_EQ(first["status"].get<std::string>(), std::string("found"));
  CHECK(first["lines"].size() < all["lines"].size());
  medrec_scan_free(early);
  medrec_scan_free(full);

  std::string photo = encoded(packet(), ".png");
  steps = medrec_steps_encoded(c, photo.data(), photo.size(), MEDREC_FIRST_LINES);
  medrec_steps_stop(steps);
  CHECK(medrec_steps_first(steps) == nullptr);
  CHECK(medrec_steps_full(steps) == nullptr);
  medrec_steps_free(steps);
  medrec_core_close(c);

  medrec_steps_stop(nullptr);
  medrec_steps_free(nullptr);
  CHECK(medrec_steps_encoded(nullptr, "", 0, 12) == nullptr);
  CHECK(medrec_steps_first(nullptr) == nullptr);
  CHECK(medrec_steps_full(nullptr) == nullptr);
  CHECK_EQ(medrec_steps_more(nullptr), 0);
}

// The tiny model is optional, so these use a copy of the small one that knows only
// one letter: what it reads is easy to tell.
std::string file(const char* name) {
  std::ifstream in(std::string(MEDREC_ROOT) + "/" + name, std::ios::binary);
  return {std::istreambuf_iterator<char>(in), {}};
}

std::string only_z(std::string model) {
  size_t at = model.find("\nA\nB\nC\n");
  if (at == std::string::npos) throw std::runtime_error("no letters in the model");
  for (size_t i = 0; i < 52; ++i) model[at + 1 + 2 * i] = 'Z';  // A to Z, a to z
  return model;
}

struct MixedCore {
  std::string det = file("models/PP-OCRv6_det_small.onnx"), rec = file("models/PP-OCRv6_rec_small.onnx"),
              cls = file("models/ch_ppocr_mobile_v2.0_cls_mobile.onnx"), a = file("data/ingredients.txt"),
              b = file("data/ingredients_extra.txt"), c = file("data/brands_nepal.csv");
  medrec_files files{bytes(det), bytes(cls), bytes(rec), bytes(a), bytes(b), bytes(c)};

  static medrec_bytes bytes(const std::string& s) { return {s.data(), s.size()}; }
  medrec_core* open(const std::string& rest, char** error = nullptr) const {
    medrec_bytes model = bytes(rest);
    return medrec_core_create_mixed(&files, &model, 0, error);
  }
};

// The full result of two steps, with the two tallest lines first.
std::string in_two_steps(medrec_core* core, const cv::Mat& image, bool ask_for_first) {
  medrec_steps* steps = medrec_steps_pixels(core, image.data, image.cols, image.rows, image.step, MEDREC_BGR, 2);
  if (ask_for_first) medrec_scan_free(medrec_steps_first(steps));
  medrec_scan* full = medrec_steps_full(steps);
  std::string answer = taken(medrec_scan_json(full));
  medrec_scan_free(full);
  medrec_steps_free(steps);
  return answer;
}

TEST(the_other_model_reads_the_rest_after_a_name) {
  MixedCore mixed;
  medrec_core* c = mixed.open(only_z(mixed.rec));
  CHECK(c != nullptr);
  cv::Mat image = full_packet();  // the name is among the two tallest lines
  auto steps = core().steps_pixels(image.data, image.cols, image.rows, image.step, PixelFormat::bgr, 2);
  auto early = steps->first();
  auto normal = steps->full();
  CHECK(early->status == ScanStatus::found);
  for (bool ask_for_first : {true, false}) {
    json full = json::parse(in_two_steps(c, image, ask_for_first));
    CHECK_EQ(full["medicines"].size(), size_t{1});
    int ordinary = 0, only_zs = 0;
    for (const json& line : full["lines"]) {
      std::string text = line["text"];
      bool zs = text.find('Z') != std::string::npos && text.find_first_of("abcdefghijklmnopqrstuvwxyz") == std::string::npos;
      ++(zs ? only_zs : ordinary);
    }
    CHECK_EQ(ordinary, 2);
    CHECK_EQ(only_zs, static_cast<int>(normal->lines.size()) - 2);
  }
  medrec_core_close(c);
}

TEST(the_usual_model_reads_the_rest_without_a_name) {
  // "Tablets" twice in large letters, and the name only in small ones.
  cv::Mat large = packet()(cv::Rect(0, 230, 400, 80)), image(1000, 900, CV_8UC3, cv::Scalar(255, 255, 255)), small;
  cv::resize(large, large, cv::Size(), 2, 2, cv::INTER_CUBIC);
  cv::resize(packet(), small, cv::Size(), 0.5, 0.5, cv::INTER_AREA);
  large.copyTo(image(cv::Rect(0, 0, large.cols, large.rows)));
  large.copyTo(image(cv::Rect(0, 200, large.cols, large.rows)));
  small.copyTo(image(cv::Rect(0, 450, small.cols, small.rows)));
  small.copyTo(image(cv::Rect(0, 700, small.cols, small.rows)));
  auto steps = core().steps_pixels(image.data, image.cols, image.rows, image.step, PixelFormat::bgr, 2);
  auto early = steps->first();
  CHECK(early->status == ScanStatus::nothing);
  CHECK(steps->more());
  std::string wanted = scan_json(*steps->full());
  CHECK_EQ(json::parse(wanted)["medicines"][0]["name"].get<std::string>(), std::string("Ibuprofen"));

  MixedCore mixed;
  medrec_core* c = mixed.open(only_z(mixed.rec));
  CHECK_EQ(in_two_steps(c, image, true), wanted);
  CHECK_EQ(in_two_steps(c, image, false), wanted);
  medrec_core_close(c);
}

TEST(without_another_model_nothing_changes) {
  MixedCore mixed;
  cv::Mat image = full_packet();
  std::string wanted =
      scan_json(*core().steps_pixels(image.data, image.cols, image.rows, image.step, PixelFormat::bgr, 2)->full());
  for (medrec_core* c : {mixed.open(""), medrec_core_create(&mixed.files, 0, nullptr),
                         medrec_core_create_mixed(&mixed.files, nullptr, 0, nullptr)}) {
    CHECK_EQ(in_two_steps(c, image, true), wanted);
    medrec_core_close(c);
  }
  // A model of another kind is refused.
  char* error = nullptr;
  CHECK(mixed.open(mixed.cls, &error) == nullptr);
  CHECK(!taken(error).empty());
}

TEST(the_c_interface_survives_nothing) {
  medrec_core_close(nullptr);
  medrec_scan_free(nullptr);
  medrec_lookup_free(nullptr);
  medrec_free(nullptr);
  CHECK(medrec_scan_encoded(nullptr, "", 0) == nullptr);
  CHECK(medrec_scan_json(nullptr) == nullptr);
  CHECK(medrec_lookup_start(nullptr, nullptr) == nullptr);
  medrec_files files{};
  char* error = nullptr;
  CHECK(medrec_core_create(&files, 0, &error) == nullptr);
  CHECK(!taken(error).empty());
}
