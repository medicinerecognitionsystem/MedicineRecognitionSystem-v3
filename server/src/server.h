// The web server: RxIntel's page and POST /api/upload, with Crow.
#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <string_view>

#include "medrec/core.h"

// What the server uses. The tests put stand-ins here.
struct Services {
  std::function<medrec::Scan(std::string_view)> scan;
  std::function<medrec::HttpAnswer(const medrec::HttpRequest&)> fetch;
  medrec::LabelStore& labels;
  std::function<void()> save_labels;  // after new ones were fetched
};

class WebServer {
 public:
  // Reads the files of the page once. Throws if one is missing.
  WebServer(Services services, const std::filesystem::path& page);
  ~WebServer();

  // Serves until Ctrl+C or stop(). Throws if the address is not free.
  void run(const std::string& host, uint16_t port);
  // For another thread: the port once it is serving, or 0 after three seconds.
  uint16_t wait_until_ready();
  void stop();

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};
