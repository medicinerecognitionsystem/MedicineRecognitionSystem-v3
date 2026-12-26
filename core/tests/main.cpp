#include "check.h"

#include <cstring>

namespace check {
std::vector<Test>& tests() {
  static std::vector<Test> all;
  return all;
}
int& failures() {
  static int count = 0;
  return count;
}
}  // namespace check

// medrec_tests [part of a name]
int main(int argc, char** argv) {
  int run = 0, failed = 0;
  for (const auto& test : check::tests()) {
    if (argc > 1 && !std::strstr(test.name, argv[1])) continue;
    int before = check::failures();
    try {
      test.run();
    } catch (const std::exception& e) {
      ++check::failures();
      std::cout << test.name << ": " << e.what() << "\n";
    }
    ++run;
    if (check::failures() != before) {
      ++failed;
      std::cout << "FAILED " << test.name << "\n";
    }
  }
  std::cout << run - failed << " of " << run << " tests passed\n";
  return failed || !run ? 1 : 0;
}
