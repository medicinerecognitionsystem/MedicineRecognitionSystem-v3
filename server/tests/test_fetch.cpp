// From v2's tests/test_http_client.py: against a real server, because how real
// sockets behave is what can go wrong.
#include <asio.hpp>
#include <chrono>
#include <thread>

#include "check.h"
#include "fetch.h"

using namespace medrec;
using Outcome = HttpAnswer::Outcome;
using tcp = asio::ip::tcp;

namespace {

// gzip of {"zipped": true}
const unsigned char kGzip[] = {
    0x1f, 0x8b, 0x08, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xff, 0xab, 0x56, 0xaa, 0xca, 0x2c, 0x28, 0x48, 0x4d, 0x51, 0xb2,
    0x52, 0x28, 0x29, 0x2a, 0x4d, 0xad, 0x05, 0x00, 0xcc, 0xa5, 0xde, 0x0d, 0x10, 0x00, 0x00, 0x00};

std::string reply(const std::string& status, const std::string& body, const std::string& headers = "") {
  return "HTTP/1.1 " + status + "\r\nContent-Length: " + std::to_string(body.size()) + "\r\n" + headers + "\r\n" + body;
}

// Answers by the path asked for, and then closes.
class OldFashionedServer {
 public:
  OldFashionedServer() : acceptor_(context_, {asio::ip::make_address("127.0.0.1"), 0}) {
    thread_ = std::thread([this] {
      for (;;) {
        asio::error_code error;
        tcp::socket socket(context_);
        acceptor_.accept(socket, error);
        std::string request;
        if (!error) asio::read_until(socket, asio::dynamic_buffer(request), "\r\n\r\n", error);
        if (request.rfind("GET /stop", 0) == 0) return;
        if (!error) answer(socket, request);
      }
    });
  }
  ~OldFashionedServer() {
    asio::error_code error;
    tcp::socket socket(context_);
    socket.connect(acceptor_.local_endpoint(), error);
    asio::write(socket, asio::buffer(std::string("GET /stop\r\n\r\n")), error);
    thread_.join();
  }
  std::string address() const { return "http://127.0.0.1:" + std::to_string(acceptor_.local_endpoint().port()); }

 private:
  static void answer(tcp::socket& socket, const std::string& request) {
    asio::error_code error;
    auto send = [&](const std::string& text) { asio::write(socket, asio::buffer(text), error); };
    auto asks = [&](const char* path) { return request.rfind(std::string("GET ") + path, 0) == 0; };
    std::string close = "Connection: close\r\n";
    if (asks("/ok")) send(reply("200 OK", "{\"results\": []}", close));
    else if (asks("/notfound")) send(reply("404 Not Found", "{\"error\": 1}", close));
    else if (asks("/ratelimited")) send(reply("429 Too Many Requests", "{}", close));
    else if (asks("/servererror")) send(reply("500 Oops", "upstream exploded", close));
    else if (asks("/echo")) send(reply("200 OK", request, close));
    else if (asks("/moved")) send(reply("302 Found", "", close + "Location: /ok\r\n"));
    else if (asks("/round")) send(reply("302 Found", "", close + "Location: /round\r\n"));
    else if (asks("/file")) send(reply("302 Found", "", close + "Location: file:///C:/Windows/win.ini\r\n"));
    else if (asks("/gzip")) send(reply("200 OK", std::string(kGzip, kGzip + sizeof kGzip), close + "Content-Encoding: gzip\r\n"));
    else if (asks("/damaged")) send(reply("200 OK", std::string(kGzip, kGzip + 12) + "xxxxxxxx", close + "Content-Encoding: gzip\r\n"));
    else if (asks("/cut")) send("HTTP/1.1 200 OK\r\nContent-Length: 100\r\n\r\n{\"half\":");
    else if (asks("/silent")) std::this_thread::sleep_for(std::chrono::milliseconds(700));
    else if (asks("/trickle")) {
      send("HTTP/1.1 200 OK\r\nContent-Length: 100\r\n\r\n");
      for (int i = 0; i < 20 && !error; ++i) {
        send(" ");
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
      }
    }
  }

  asio::io_context context_;
  tcp::acceptor acceptor_;
  std::thread thread_;
};

HttpAnswer get(const std::string& url, int timeout_ms = 5000, int delay_ms = 0) {
  return fetch({url, timeout_ms, delay_ms});
}
std::string outcome(const HttpAnswer& answer) {
  return answer.outcome == Outcome::timeout ? "timeout"
         : answer.outcome == Outcome::failed ? "failed" : std::to_string(answer.status);
}
double seconds_of(const std::function<void()>& work) {
  auto started = std::chrono::steady_clock::now();
  work();
  return std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
}

}  // namespace

TEST(every_status_is_an_answer) {
  OldFashionedServer server;
  HttpAnswer ok = get(server.address() + "/ok");
  CHECK_EQ(outcome(ok), std::string("200"));
  CHECK_EQ(ok.body, std::string("{\"results\": []}"));
  HttpAnswer missing = get(server.address() + "/notfound");
  CHECK_EQ(outcome(missing), std::string("404"));
  CHECK_EQ(missing.body, std::string("{\"error\": 1}"));
  CHECK_EQ(outcome(get(server.address() + "/ratelimited")), std::string("429"));
  CHECK_EQ(outcome(get(server.address() + "/servererror")), std::string("500"));
}

TEST(the_address_and_headers_arrive) {
  OldFashionedServer server;
  std::string request = get(server.address() + "/echo?search=openfda.generic_name:%22a%20b%22&limit=3").body;
  CHECK(request.find("GET /echo?search=openfda.generic_name:%22a%20b%22&limit=3 HTTP/1.1\r\n") == 0);
  CHECK(request.find("\r\nAccept: application/json\r\n") != std::string::npos);
  CHECK(request.find("\r\nAccept-Encoding: gzip\r\n") != std::string::npos);
  CHECK(request.find("\r\nUser-Agent: MedicineRecognitionSystem/3.0") != std::string::npos);
}

TEST(redirects_are_followed_but_not_for_ever) {
  OldFashionedServer server;
  CHECK_EQ(outcome(get(server.address() + "/moved")), std::string("200"));
  CHECK_EQ(outcome(get(server.address() + "/round")), std::string("failed"));
  CHECK_EQ(outcome(get(server.address() + "/file")), std::string("failed"));
}

TEST(a_zipped_reply_is_unzipped) {
  OldFashionedServer server;
  CHECK_EQ(get(server.address() + "/gzip").body, std::string("{\"zipped\": true}"));
  CHECK_EQ(outcome(get(server.address() + "/damaged")), std::string("failed"));
}

TEST(the_time_limit_covers_the_whole_request) {
  OldFashionedServer server;
  // Each byte arrives in time, so a limit for each wait would never end it.
  double seconds = seconds_of([&] { CHECK_EQ(outcome(get(server.address() + "/trickle", 500)), std::string("timeout")); });
  CHECK(seconds > 0.4 && seconds < 1.5);
}

TEST(no_answer_in_time_is_a_timeout) {
  OldFashionedServer server;
  CHECK_EQ(outcome(get(server.address() + "/silent", 300)), std::string("timeout"));
}

TEST(a_broken_or_missing_connection_is_a_failure) {
  OldFashionedServer server;
  CHECK_EQ(outcome(get(server.address() + "/cut")), std::string("failed"));
  CHECK_EQ(outcome(get(server.address() + "/unknown")), std::string("failed"));  // closed without a word
  CHECK_EQ(outcome(get("http://127.0.0.1:1/nothing")), std::string("failed"));
  CHECK_EQ(outcome(get("http://no-such-host.invalid/x")), std::string("failed"));
  // The same thread's connection still works afterwards.
  CHECK_EQ(outcome(get(server.address() + "/ok")), std::string("200"));
}

TEST(waits_before_it_asks_when_told_to) {
  OldFashionedServer server;
  // The wait is not part of the limit.
  double seconds = seconds_of([&] { CHECK_EQ(outcome(get(server.address() + "/ok", 400, 500)), std::string("200")); });
  CHECK(seconds >= 0.5);
}
