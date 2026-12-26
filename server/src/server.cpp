#include "server.h"

#include <crow_all.h>

#include <chrono>
#include <deque>
#include <fstream>
#include <iostream>
#include <iterator>
#include <map>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <unordered_map>

#include "uploads.h"

// Crow 1.3.5 frees a connection in the middle of end() when the answer comes later
// than the handler's return, because the last thing that owns it is cleared there.
// This copies that owner, to be held until end() is over. crow::response lets
// every crow::Connection see its owner, so this is one, for a type of our own.
struct OwnerOnly {};
namespace crow {
template <>
class Connection<OwnerOnly, OwnerOnly> {
 public:
  static std::function<void()> of(const response& r) { return r.complete_request_handler_; }
};
}  // namespace crow

namespace {

// As many uploads can wait for openFDA at once. Photos are read one at a time.
constexpr size_t kUploadThreads = 16;
constexpr size_t kPhotosRemembered = 200;

struct Answer {
  int status;
  std::string body;
};

Answer error(int status, const std::string& message) {
  return {status, crow::json::wvalue{{"error", message}}.dump()};
}

std::string digest_of(std::string_view bytes) {
  sha1::SHA1 hash;
  hash.processBytes(bytes.data(), bytes.size());
  sha1::SHA1::digest8_t digest;
  hash.getDigestBytes(digest);
  return crow::utility::base64encode(digest, sizeof digest);
}

std::string local_time() {
  std::time_t now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
  std::tm parts{};
#ifdef _WIN32
  localtime_s(&parts, &now);
#else
  localtime_r(&now, &parts);
#endif
  char text[32];
  std::strftime(text, sizeof text, "%Y-%m-%dT%H:%M:%S", &parts);
  return text;
}

// The same picture again is not read again. Only what was read is kept, in
// memory; the photo is not.
class PhotoReader {
 public:
  explicit PhotoReader(std::function<medrec::Scan(std::string_view)> scan) : scan_(std::move(scan)) {}

  medrec::Scan read(std::string_view photo) {
    std::string digest = digest_of(photo);
    if (auto known = find(digest)) return *known;
    // The core reads one photo at a time anyway. Waiting here lets the second of
    // two equal photos use the first one's result.
    std::lock_guard<std::mutex> one_at_a_time(reading_);
    if (auto known = find(digest)) return *known;
    medrec::Scan scan = scan_(photo);
    std::lock_guard<std::mutex> lock(mutex_);
    if (order_.size() == kPhotosRemembered) {
      scans_.erase(order_.front());
      order_.pop_front();
    }
    order_.push_back(digest);
    scans_.emplace(std::move(digest), scan);
    return scan;
  }

 private:
  std::optional<medrec::Scan> find(const std::string& digest) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto found = scans_.find(digest);
    if (found == scans_.end()) return std::nullopt;
    return found->second;
  }

  std::function<medrec::Scan(std::string_view)> scan_;
  std::mutex reading_, mutex_;
  std::unordered_map<std::string, medrec::Scan> scans_;
  std::deque<std::string> order_;  // oldest first
};

struct PageFile {
  std::string type, body, tag;

  explicit PageFile(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) throw std::runtime_error("cannot open " + path.string());
    body.assign(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
    type = crow::response::get_mime_type(path.extension().string().substr(1));
    tag = '"' + digest_of(body) + '"';
  }

  crow::response answer(const crow::request& request) const {
    crow::response response(request.get_header_value("If-None-Match") == tag ? 304 : 200);
    if (response.code == 200) {
      response.body = body;
      response.set_header("Content-Type", type);
    }
    response.set_header("ETag", tag);
    response.set_header("Cache-Control", "no-cache");  // ask each time whether it changed
    return response;
  }
};

}  // namespace

struct WebServer::Impl {
  Services services;
  PhotoReader photos;
  std::map<std::string, PageFile> page;
  crow::SimpleApp app;
  asio::thread_pool uploads{kUploadThreads};  // after app, so that it ends first

  Impl(Services given, const std::filesystem::path& folder) : services(std::move(given)), photos(services.scan) {
    for (const auto& entry : std::filesystem::directory_iterator(folder)) {
      if (entry.is_regular_file() && entry.path().has_extension()) {
        page.emplace(entry.path().filename().string(), PageFile(entry.path()));
      }
    }
    for (const char* needed : {"home.html", "favicon.ico"}) {
      if (!page.count(needed)) throw std::runtime_error("cannot open " + (folder / needed).string());
    }

    CROW_ROUTE(app, "/")([this](const crow::request& request) { return page.at("home.html").answer(request); });
    CROW_ROUTE(app, "/favicon.ico")
    ([this](const crow::request& request) { return page.at("favicon.ico").answer(request); });
    CROW_ROUTE(app, "/static/<string>")
    ([this](const crow::request& request, crow::response& response, const std::string& name) {
      auto file = page.find(name);
      if (file == page.end()) return send(response, error(404, "Not Found"));
      response = file->second.answer(request);
      response.end();
    });
    CROW_ROUTE(app, "/health")([] {
      return crow::response(crow::json::wvalue{
          {"status", "healthy"}, {"timestamp", local_time()}, {"version", medrec::version()}});
    });
    CROW_ROUTE(app, "/api/upload")
        .methods(crow::HTTPMethod::Post)([this](const crow::request& request, crow::response& response) {
          // Reading takes seconds. On Crow's own thread it would hold up the
          // others there. Both objects belong to the connection.
          auto connection = crow::Connection<OwnerOnly, OwnerOnly>::of(response);
          asio::post(uploads, [this, &request, &response, connection] {
            Answer answer = upload(request);
            asio::post(*request.io_context, [&response, connection, answer = std::move(answer)]() mutable {
              send(response, std::move(answer));
            });
          });
        });
    CROW_CATCHALL_ROUTE(app)
    ([](crow::response& response) {
      send(response, response.code == 405 ? error(405, "Method Not Allowed") : error(404, "Not Found"));
    });
  }

  static void send(crow::response& response, Answer answer) {
    response.code = answer.status;
    response.set_header("Content-Type", "application/json");
    response.body = std::move(answer.body);
    response.end();
  }

  Answer upload(const crow::request& request) {
    auto started = std::chrono::steady_clock::now();
    Answer answer;
    try {
      answer = identify(request);
    } catch (const std::exception& e) {
      std::cerr << "Unexpected: " + std::string(e.what()) + "\n";
      answer = error(500, "Unexpected server error");
    }
    // Not what was read: it is about someone's medicine.
    std::chrono::duration<double> seconds = std::chrono::steady_clock::now() - started;
    char line[80];
    std::snprintf(line, sizeof line, "%s upload %d in %.2f s\n", local_time().c_str(), answer.status, seconds.count());
    std::cout << line << std::flush;
    return answer;
  }

  Answer identify(const crow::request& request) {
    auto photo = uploaded_file(request.get_header_value("Content-Type"), request.body, "photo");
    if (!photo) return error(422, "Photo not received");
    if (request.body.size() > kMaxUploadBytes) return error(413, kTooLarge);
    if (std::string reason = refusal(*photo); !reason.empty()) return error(415, reason);

    medrec::Scan scan;
    try {
      scan = photos.read(photo->contents);
    } catch (const std::exception& e) {
      std::cerr << "Reading failed: " + std::string(e.what()) + "\n";
      return error(500, "Internal server error during processing");
    }
    switch (scan.status) {
      case medrec::ScanStatus::found: break;
      case medrec::ScanStatus::uncertain: return error(409, scan.message);
      case medrec::ScanStatus::nothing: return error(422, scan.message);
      case medrec::ScanStatus::bad_image: return error(415, scan.message);
    }

    std::vector<std::string> names;
    for (const medrec::Medicine& medicine : scan.medicines) names.push_back(medicine.name);
    medrec::LabelLookup lookup(std::move(names), services.labels);
    bool asked = false;
    while (const medrec::HttpRequest* wanted = lookup.next()) {
      lookup.answer(services.fetch(*wanted));
      asked = true;
    }
    if (asked) {
      try {
        services.save_labels();
      } catch (const std::exception& e) {
        std::cerr << "Labels not saved: " + std::string(e.what()) + "\n";  // still in memory
      }
    }
    return {200, medrec::response_json(scan, lookup.results())};
  }
};

WebServer::WebServer(Services services, const std::filesystem::path& page)
    : impl_(new Impl(std::move(services), page)) {}
WebServer::~WebServer() = default;

void WebServer::run(const std::string& host, uint16_t port) {
  {
    // Crow lets Windows give one port to two programs, so look first.
    asio::io_context context;
    asio::ip::tcp::endpoint address(asio::ip::make_address(host), port);
    asio::ip::tcp::acceptor(context, address, false);
  }
  impl_->app.loglevel(crow::LogLevel::Warning);
  impl_->app.server_name("").bindaddr(host).port(port).timeout(30).concurrency(4).run();
}

uint16_t WebServer::wait_until_ready() {
  return impl_->app.wait_for_server_start() == std::cv_status::no_timeout ? impl_->app.port() : uint16_t{0};
}

void WebServer::stop() { impl_->app.stop(); }
