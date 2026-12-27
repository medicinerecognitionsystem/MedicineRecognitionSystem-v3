// medrec_server: see README.md.
#include <chrono>
#include <iostream>
#include <map>
#include <string>

#include "descriptions.h"
#include "medrec/core.h"
#include "server.h"

int main(int argc, char** argv) {
  std::map<std::string, std::string> options = {
      {"--host", "127.0.0.1"}, {"--port", "8003"}, {"--core", "../core"}, {"--page", "static"},
  };
  for (int i = 1; i < argc; i += 2) {
    auto option = options.find(argv[i]);
    if (option == options.end() || i + 1 == argc) {
      std::cerr << "Options, each followed by a value:\n";
      for (const auto& [name, value] : options) std::cerr << "  " << name << " (" << value << ")\n";
      return 2;
    }
    option->second = argv[i + 1];
  }

  try {
    auto started = std::chrono::steady_clock::now();
    const std::filesystem::path folder = options["--core"];
    auto core = medrec::Core::from_folder(folder.u8string());
    Descriptions descriptions(folder / "data/ingredient_descriptions.db");
    WebServer server({[&](std::string_view photo) { return core->scan_encoded(photo); },
                      [&](const std::string& name) { return descriptions.of(name); }},
                     options["--page"]);

    std::chrono::duration<double> seconds = std::chrono::steady_clock::now() - started;
    std::cout << "Ready in " << seconds.count() << " s: http://"
              << (options["--host"] == "0.0.0.0" ? "localhost" : options["--host"]) << ":" << options["--port"]
              << std::endl;
    server.run(options["--host"], static_cast<uint16_t>(std::stoi(options["--port"])));
    return 0;
  } catch (const std::exception& e) {
    std::cerr << e.what() << "\n";
    return 1;
  }
}
