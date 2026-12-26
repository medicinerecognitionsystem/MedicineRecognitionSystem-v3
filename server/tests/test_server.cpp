// From v2's tests/test_api.py and test_upload_endpoint.py: real HTTP against the
// real server. Most tests have stand-ins for the OCR and openFDA, as there.
#include <curl/curl.h>

#include <atomic>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <mutex>
#include <thread>

#include "check.h"
#include "new_folder.h"
#include "server.h"
#include "uploads.h"

using namespace medrec;
namespace fs = std::filesystem;

namespace {

const std::string kPng = "\x89PNG\r\n\x1a\n" + std::string(64, '\0');
const std::string kLabel = R"({"results":[{"purpose":["Pain reliever"],"do_not_use":["If allergic to NSAIDs"]}]})";

const Core& core() {
  static const auto one = Core::from_folder(CORE_FOLDER);
  return *one;
}

std::string contents_of(const fs::path& path) {
  std::ifstream file(path, std::ios::binary);
  return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}

struct Reply {
  int status = 0;
  std::string body, headers;
  std::string header(const std::string& name) const {
    size_t at = headers.find("\n" + name + ": ");
    return at == std::string::npos ? "" : headers.substr(at + name.size() + 3, headers.find('\r', at) - at - name.size() - 3);
  }
};

size_t append(char* data, size_t, size_t size, void* text) {
  static_cast<std::string*>(text)->append(data, size);
  return size;
}

// A server for one test, with everything it uses in here.
struct Site {
  std::vector<const char*> packet = {"Ibuprofen 400 mg"};    // what the photo says
  std::function<Scan(std::string_view)> scan;                // or how to read it
  std::function<HttpAnswer(const HttpRequest&)> fetch;
  MemoryStore labels;
  std::atomic<int> scans{0}, fetches{0}, saves{0};
  std::unique_ptr<WebServer> server;
  std::thread thread;
  uint16_t port = 0;

  Site() {
    core();  // loads the models, so that no request waits for it
    scan = [this](std::string_view) {
      std::vector<TextLine> lines;
      for (const char* text : packet) lines.push_back({text, 1.0, {}});
      return core().match_lines(std::move(lines));
    };
    fetch = [](const HttpRequest& request) {
      bool is_label = request.url.find("api.fda.gov") != std::string::npos;
      return HttpAnswer::response(is_label ? 200 : 404, is_label ? kLabel : "");
    };
    server = std::make_unique<WebServer>(
        Services{[this](std::string_view photo) { ++scans; return scan(photo); },
                 [this](const HttpRequest& request) { ++fetches; return fetch(request); }, labels, [this] { ++saves; }},
        PAGE_FOLDER);
    thread = std::thread([this] { server->run("127.0.0.1", 0); });
    port = server->wait_until_ready();
  }
  ~Site() {
    server->stop();
    thread.join();
  }

  // Any request; `prepare` can add to it.
  Reply ask(const std::string& path, const std::function<void(CURL*)>& prepare = {}) const {
    std::unique_ptr<CURL, void (*)(CURL*)> handle(curl_easy_init(), curl_easy_cleanup);
    return ask(handle.get(), path, prepare);
  }
  Reply ask(CURL* handle, const std::string& path, const std::function<void(CURL*)>& prepare = {}) const {
    Reply reply;
    std::string url = "http://127.0.0.1:" + std::to_string(port) + path;
    curl_easy_setopt(handle, CURLOPT_URL, url.c_str());
    curl_easy_setopt(handle, CURLOPT_TIMEOUT, 30L);
    curl_easy_setopt(handle, CURLOPT_WRITEFUNCTION, append);
    curl_easy_setopt(handle, CURLOPT_WRITEDATA, &reply.body);
    curl_easy_setopt(handle, CURLOPT_HEADERFUNCTION, append);
    curl_easy_setopt(handle, CURLOPT_HEADERDATA, &reply.headers);
    if (prepare) prepare(handle);
    if (curl_easy_perform(handle) == CURLE_OK) {
      long status = 0;
      curl_easy_getinfo(handle, CURLINFO_RESPONSE_CODE, &status);
      reply.status = static_cast<int>(status);
    }
    return reply;
  }

  Reply upload(const std::string& name, const std::string& contents, const char* field = "photo") const {
    std::unique_ptr<curl_mime, void (*)(curl_mime*)> form(nullptr, curl_mime_free);
    return ask("/api/upload", [&](CURL* handle) {
      form.reset(curl_mime_init(handle));
      curl_mimepart* part = curl_mime_addpart(form.get());
      curl_mime_name(part, field);
      curl_mime_filename(part, name.c_str());
      curl_mime_data(part, contents.data(), contents.size());
      curl_easy_setopt(handle, CURLOPT_MIMEPOST, form.get());
    });
  }
};

std::string error(const std::string& message) { return "{\"error\":\"" + message + "\"}"; }

void check_reply(const Reply& reply, int status, const std::string& body) {
  CHECK_EQ(reply.status, status);
  CHECK_EQ(reply.body, body);
}

const char* kIbuprofen =
    R"({"genericName":"Ibuprofen","purpose":["Pain reliever"],"do_not_use":["If allergic to nsaids"],)"
    R"("medicines":[{"name":"Ibuprofen","confidence":100,"matchedBy":"ingredient",)"
    R"("printedAs":"ibuprofen","labelStatus":"found"}]})";

}  // namespace

// --- A medicine is found ------------------------------------------------------

TEST(upload_returns_the_medicine) {
  Site site;
  Reply reply = site.upload("pill.png", kPng);
  check_reply(reply, 200, kIbuprofen);
  CHECK_EQ(reply.header("Content-Type"), std::string("application/json"));
}

TEST(upload_returns_several_medicines_in_order) {
  Site site;
  site.packet = {"Ibuprofen", "Aspirin"};
  site.fetch = [](const HttpRequest& request) {
    if (request.url.find("api.fda.gov") == std::string::npos) return HttpAnswer::response(404, "");
    bool is_aspirin = request.url.find("aspirin") != std::string::npos;
    return HttpAnswer::response(200, is_aspirin ? R"({"results":[{"purpose":["Fever"],"do_not_use":["Ulcers"]}]})" : kLabel);
  };
  std::string body = site.upload("pill.png", kPng).body;
  CHECK(body.find(R"("genericName":"Ibuprofen, Aspirin","purpose":["Pain reliever","Fever"],)"
                  R"("do_not_use":["If allergic to nsaids","Ulcers"])") != std::string::npos);
}

TEST(upload_without_a_label_still_names_the_medicine) {
  struct Case { HttpAnswer answer; const char* status; int asked; };
  for (const Case& c : {Case{HttpAnswer::response(404, ""), "no_label", 1}, Case{HttpAnswer::response(429, ""), "unreachable", 1},
                        Case{HttpAnswer::timeout(), "unreachable", 1}, Case{HttpAnswer::failed(), "unreachable", 2}}) {
    Site site;
    site.packet = {"Paracetamol"};  // its US name is known, so only openFDA is asked
    site.fetch = [&](const HttpRequest&) { return c.answer; };
    Reply reply = site.upload("pill.png", kPng);
    CHECK_EQ(reply.status, 200);
    CHECK(reply.body.find(R"("genericName":"Paracetamol","purpose":[""],"do_not_use":[""])") != std::string::npos);
    CHECK(reply.body.find("\"labelStatus\":\"" + std::string(c.status) + "\"") != std::string::npos);
    CHECK_EQ(site.fetches.load(), c.asked);
  }
}

TEST(upload_tries_openfda_again_once_it_works) {
  Site site;
  site.packet = {"Paracetamol"};
  site.fetch = [](const HttpRequest&) { return HttpAnswer::failed(); };
  CHECK(site.upload("pill.png", kPng).body.find("unreachable") != std::string::npos);
  site.fetch = [](const HttpRequest&) { return HttpAnswer::response(200, kLabel); };
  CHECK(site.upload("pill.png", kPng).body.find("Pain reliever") != std::string::npos);
  CHECK_EQ(site.scans.load(), 1);
}

// --- What is remembered -------------------------------------------------------

TEST(upload_of_the_same_photo_is_read_once) {
  Site site;
  Reply first = site.upload("a.png", kPng), again = site.upload("b.png", kPng);
  CHECK_EQ(again.body, first.body);
  CHECK_EQ(site.scans.load(), 1);
  int fetches = site.fetches;
  CHECK_EQ(site.saves.load(), 1);
  site.upload("c.png", kPng + "x");  // another photo of the same medicine
  CHECK_EQ(site.scans.load(), 2);
  CHECK_EQ(site.fetches.load(), fetches);
  CHECK_EQ(site.saves.load(), 1);
}

TEST(upload_of_a_photo_long_ago_is_read_again) {
  Site site;
  for (int i = 0; i <= 200; ++i) site.upload("a.png", kPng + std::to_string(i));
  CHECK_EQ(site.scans.load(), 201);
  site.upload("a.png", kPng + "200");
  CHECK_EQ(site.scans.load(), 201);
  site.upload("a.png", kPng + "0");
  CHECK_EQ(site.scans.load(), 202);
}

TEST(labels_that_cannot_be_saved_do_not_stop_the_answer) {
  MemoryStore labels;
  WebServer server({[](std::string_view) { return core().match_lines({{"Ibuprofen 400 mg", 1.0, {}}}); },
                    [](const HttpRequest&) { return HttpAnswer::response(200, kLabel); }, labels,
                    [] { throw std::runtime_error("the disk is full"); }}, PAGE_FOLDER);
  std::thread thread([&] { server.run("127.0.0.1", 0); });
  Site client;
  client.port = server.wait_until_ready();
  CHECK_EQ(client.upload("pill.png", kPng).status, 200);
  server.stop();
  thread.join();
}

// --- No medicine --------------------------------------------------------------

TEST(upload_with_a_doubtful_name) {
  Site site;
  site.packet = {"prednisoone"};
  Reply reply = site.upload("pill.png", kPng);
  CHECK_EQ(reply.status, 409);
  CHECK(reply.body.rfind("{\"error\":\"Could be Predniso", 0) == 0);
  CHECK(reply.body.find(". Check the packet\"}") != std::string::npos);
  CHECK_EQ(site.fetches.load(), 0);
}

TEST(upload_with_nothing_in_it) {
  Site site;
  site.packet = {};
  check_reply(site.upload("blank.png", kPng), 422, error("No medicines detected in the image"));
  site.packet = {"tablets", "400mg"};
  check_reply(site.upload("box.png", kPng + "x"), 422, error("No medicines detected in the image"));
}

TEST(upload_that_is_refused) {
  Site site;
  check_reply(site.upload("shell.png", "<?php system($_GET['c']); ?>"), 415, error("The file does not appear to be an image."));
  check_reply(site.upload("shell.php", kPng), 415, error("Files of type \\\".php\\\" are not accepted."));
  check_reply(site.upload("empty.png", ""), 415, error("The uploaded file is empty."));
  check_reply(site.upload("notes.txt", "this is not an image"), 415, error("Files of type \\\".txt\\\" are not accepted."));
  check_reply(site.upload("big.png", kPng + std::string(kMaxUploadBytes, 'x')), 413,
              error("The image is larger than the 10 MB limit."));
  CHECK_EQ(site.scans.load(), 0);
  // The server goes on.
  CHECK_EQ(site.upload("pill.png", kPng).status, 200);
}

TEST(upload_without_a_photo) {
  Site site;
  check_reply(site.upload("pill.png", kPng, "image"), 422, error("Photo not received"));
  check_reply(site.ask("/api/upload", [](CURL* handle) { curl_easy_setopt(handle, CURLOPT_POSTFIELDS, ""); }), 422,
              error("Photo not received"));
}

TEST(upload_that_goes_wrong_inside) {
  Site site;
  site.scan = [](std::string_view) -> Scan { throw std::runtime_error("the models are on fire"); };
  check_reply(site.upload("pill.png", kPng), 500, error("Internal server error during processing"));
  CHECK_EQ(site.scans.load(), 1);
  site.upload("pill.png", kPng);
  CHECK_EQ(site.scans.load(), 2);  // a failure is not remembered
  site.scan = [](std::string_view) { return core().match_lines({{"Ibuprofen", 1.0, {}}}); };
  site.fetch = [](const HttpRequest&) -> HttpAnswer { throw std::runtime_error("so is the network"); };
  check_reply(site.upload("pill.png", kPng), 500, error("Unexpected server error"));
}

// --- Whatever the file is called, nothing is written --------------------------

TEST(upload_names_cannot_choose_a_place) {
  NewFolder folder;
  fs::path before = fs::current_path(), root = folder.path;
  fs::create_directories(root / "a" / "b");
  fs::current_path(root / "a" / "b");
  {
    Site site;
    std::string absolute = (root / "absolute.png").string();
    for (const std::string& name : {std::string("../escaped.png"), std::string("../../escaped.png"),
                                    std::string("..\\..\\escaped.png"), std::string("subdir/escaped.png"), absolute}) {
      CHECK_EQ(site.upload(name, kPng).status, 200);
    }
    CHECK_EQ(site.upload("box; front.png", kPng).status, 200);
  }
  for (const auto& entry : fs::recursive_directory_iterator(root)) CHECK(entry.is_directory());
  fs::current_path(before);
}

// --- Several at once ----------------------------------------------------------

TEST(uploads_at_once_get_their_own_answers) {
  Site site;
  std::atomic<int> reading{0}, most{0};
  site.scan = [&](std::string_view photo) {
    int now = ++reading;
    if (now > most) most = now;
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    --reading;
    const char* names[] = {"Ibuprofen", "Aspirin", "Metformin", "Loratadine"};
    return core().match_lines({{names[photo.back() - '0'], 1.0, {}}});
  };
  std::vector<std::string> bodies(12);
  std::vector<std::thread> people;
  for (size_t i = 0; i < bodies.size(); ++i) {
    people.emplace_back([&, i] { bodies[i] = site.upload("a.png", kPng + std::to_string(i % 4)).body; });
  }
  for (std::thread& person : people) person.join();
  const char* names[] = {"Ibuprofen", "Aspirin", "Metformin", "Loratadine"};
  for (size_t i = 0; i < bodies.size(); ++i) {
    CHECK(bodies[i].find("{\"genericName\":\"" + std::string(names[i % 4]) + "\"") == 0);
  }
  CHECK_EQ(most.load(), 1);
  CHECK_EQ(site.scans.load(), 4);  // equal photos wait for the first one's result
}

TEST(the_page_answers_while_photos_are_read) {
  Site site;
  std::mutex slow;
  slow.lock();
  site.scan = [&](std::string_view) { std::lock_guard<std::mutex> wait(slow); return Scan{}; };
  std::vector<std::thread> people;
  for (int i = 0; i < 8; ++i) people.emplace_back([&, i] { site.upload("a.png", kPng + std::to_string(i)); });
  while (site.scans == 0) std::this_thread::sleep_for(std::chrono::milliseconds(5));
  for (int i = 0; i < 12; ++i) {
    CHECK_EQ(site.ask("/", [](CURL* handle) { curl_easy_setopt(handle, CURLOPT_TIMEOUT, 5L); }).status, 200);
  }
  slow.unlock();
  for (std::thread& person : people) person.join();
}

TEST(someone_who_leaves_early_does_no_harm) {
  Site site;
  site.scan = [](std::string_view) { std::this_thread::sleep_for(std::chrono::milliseconds(400)); return Scan{}; };
  std::unique_ptr<curl_mime, void (*)(curl_mime*)> form(nullptr, curl_mime_free);
  Reply reply = site.ask("/api/upload", [&](CURL* handle) {
    form.reset(curl_mime_init(handle));
    curl_mimepart* part = curl_mime_addpart(form.get());
    curl_mime_name(part, "photo");
    curl_mime_filename(part, "a.png");
    curl_mime_data(part, kPng.data(), kPng.size());
    curl_easy_setopt(handle, CURLOPT_MIMEPOST, form.get());
    curl_easy_setopt(handle, CURLOPT_TIMEOUT_MS, 150L);
  });
  CHECK_EQ(reply.status, 0);
  CHECK_EQ(site.upload("b.png", kPng + "x").status, 422);
  CHECK_EQ(site.ask("/").status, 200);
}

TEST(one_connection_serves_several_requests) {
  Site site;
  std::unique_ptr<CURL, void (*)(CURL*)> handle(curl_easy_init(), curl_easy_cleanup);
  long opened = 0, all = 0;
  for (const char* path : {"/", "/static/app.js", "/health", "/nowhere", "/"}) {
    site.ask(handle.get(), path);
    curl_easy_getinfo(handle.get(), CURLINFO_NUM_CONNECTS, &opened);
    all += opened;
  }
  CHECK_EQ(all, 1L);
}

// --- The page and the rest ----------------------------------------------------

TEST(serves_the_page_and_its_files) {
  Site site;
  struct Case { const char *path, *file, *type; };
  for (const Case& c : {Case{"/", "home.html", "text/html"}, Case{"/favicon.ico", "favicon.ico", "image/x-icon"},
                        Case{"/static/app.js", "app.js", "application/javascript"}, Case{"/static/app.css", "app.css", "text/css"},
                        Case{"/static/icon.svg", "icon.svg", "image/svg+xml"},
                        Case{"/static/apple-touch-icon.png", "apple-touch-icon.png", "image/png"}}) {
    Reply reply = site.ask(c.path);
    CHECK_EQ(reply.status, 200);
    CHECK_EQ(reply.header("Content-Type"), std::string(c.type));
    CHECK(reply.body == contents_of(fs::path(PAGE_FOLDER) / c.file));
  }
}

TEST(a_file_that_did_not_change_is_not_sent_again) {
  Site site;
  std::string tag = site.ask("/static/app.css").header("ETag");
  CHECK(!tag.empty());
  std::unique_ptr<curl_slist, void (*)(curl_slist*)> headers(
      curl_slist_append(nullptr, ("If-None-Match: " + tag).c_str()), curl_slist_free_all);
  Reply reply = site.ask("/static/app.css", [&](CURL* handle) { curl_easy_setopt(handle, CURLOPT_HTTPHEADER, headers.get()); });
  CHECK_EQ(reply.status, 304);
  CHECK(reply.body.empty());
}

TEST(serves_nothing_else) {
  Site site;
  for (const char* path : {"/nowhere", "/static/", "/static/none.js", "/static/..%2fCMakeLists.txt",
                           "/static/..%5cCMakeLists.txt", "/static/../CMakeLists.txt", "/data/labels.json"}) {
    check_reply(site.ask(path, [](CURL* handle) { curl_easy_setopt(handle, CURLOPT_PATH_AS_IS, 1L); }), 404,
                error("Not Found"));
  }
  check_reply(site.ask("/api/upload"), 405, error("Method Not Allowed"));
}

TEST(says_that_it_is_healthy) {
  Site site;
  Reply reply = site.ask("/health");
  CHECK_EQ(reply.status, 200);
  CHECK(reply.body.find("\"status\":\"healthy\"") != std::string::npos);
  CHECK(reply.body.find("\"version\":\"3.0.0\"") != std::string::npos);
  CHECK(reply.body.find("\"timestamp\":\"20") != std::string::npos);
}

TEST(a_port_that_is_taken_is_an_error) {
  Site site;
  WebServer second({site.scan, site.fetch, site.labels, [] {}}, PAGE_FOLDER);
  bool threw = false;
  try {
    second.run("127.0.0.1", site.port);
  } catch (const std::exception&) {
    threw = true;
  }
  CHECK(threw);
}

TEST(a_missing_page_is_an_error) {
  MemoryStore labels;
  bool threw = false;
  try {
    WebServer({{}, {}, labels, {}}, fs::path(PAGE_FOLDER) / "..");
  } catch (const std::exception&) {
    threw = true;
  }
  CHECK(threw);
}

// --- With the real core -------------------------------------------------------

TEST(a_real_photo_from_upload_to_answer) {
  Site site;
  site.scan = [](std::string_view photo) { return core().scan_encoded(photo); };
  check_reply(site.upload("packet.png", contents_of(fs::path(CORE_FOLDER) / "tests/packet.png")), 200, kIbuprofen);
  check_reply(site.upload("broken.png", kPng), 415, error("Invalid image format"));
}
