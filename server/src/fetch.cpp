#include "fetch.h"

#include <curl/curl.h>

#include <chrono>
#include <memory>
#include <stdexcept>
#include <thread>

namespace {

size_t append(char* data, size_t, size_t size, void* body) {
  static_cast<std::string*>(body)->append(data, size);
  return size;
}

struct Connection {
  std::unique_ptr<CURL, void (*)(CURL*)> handle{nullptr, curl_easy_cleanup};
  std::unique_ptr<curl_slist, void (*)(curl_slist*)> headers{nullptr, curl_slist_free_all};

  Connection() {
    static const CURLcode started = curl_global_init(CURL_GLOBAL_DEFAULT);
    handle.reset(curl_easy_init());
    headers.reset(curl_slist_append(nullptr, "Accept: application/json"));
    if (started != CURLE_OK || !handle || !headers) throw std::runtime_error("libcurl did not start");
    curl_easy_setopt(handle.get(), CURLOPT_HTTPHEADER, headers.get());
    curl_easy_setopt(handle.get(), CURLOPT_USERAGENT,
                     "MedicineRecognitionSystem/3.0 (+https://github.com/medicinerecognitionsystem)");
    curl_easy_setopt(handle.get(), CURLOPT_ACCEPT_ENCODING, "gzip");  // a label is about six times smaller
    curl_easy_setopt(handle.get(), CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(handle.get(), CURLOPT_MAXREDIRS, 10L);
    curl_easy_setopt(handle.get(), CURLOPT_NOSIGNAL, 1L);
    // Certificates are checked by default. This only lets Windows go on when the
    // list of withdrawn ones cannot be fetched.
    curl_easy_setopt(handle.get(), CURLOPT_SSL_OPTIONS, static_cast<long>(CURLSSLOPT_REVOKE_BEST_EFFORT));
    curl_easy_setopt(handle.get(), CURLOPT_WRITEFUNCTION, append);
  }
};

}  // namespace

medrec::HttpAnswer fetch(const medrec::HttpRequest& request) {
  thread_local Connection connection;
  CURL* handle = connection.handle.get();
  std::string body;
  bool is_secure = request.url.rfind("https:", 0) == 0;
  curl_easy_setopt(handle, CURLOPT_URL, request.url.c_str());
  curl_easy_setopt(handle, CURLOPT_PROTOCOLS_STR, "http,https");
  curl_easy_setopt(handle, CURLOPT_REDIR_PROTOCOLS_STR, is_secure ? "https" : "http,https");
  curl_easy_setopt(handle, CURLOPT_TIMEOUT_MS, static_cast<long>(request.timeout_ms));
  curl_easy_setopt(handle, CURLOPT_WRITEDATA, &body);

  std::this_thread::sleep_for(std::chrono::milliseconds(request.delay_ms));
  CURLcode result = curl_easy_perform(handle);
  if (result == CURLE_OPERATION_TIMEDOUT) return medrec::HttpAnswer::timeout();
  if (result != CURLE_OK) return medrec::HttpAnswer::failed();
  long status = 0;
  curl_easy_getinfo(handle, CURLINFO_RESPONSE_CODE, &status);
  return medrec::HttpAnswer::response(static_cast<int>(status), std::move(body));
}
