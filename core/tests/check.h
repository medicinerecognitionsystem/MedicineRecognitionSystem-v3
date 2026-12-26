// A very small test framework: TEST(name) { CHECK(...); CHECK_EQ(got, wanted); }
#pragma once

#include <functional>
#include <iostream>
#include <optional>
#include <string>
#include <vector>

namespace check {

struct Test {
  const char* name;
  std::function<void()> run;
};
std::vector<Test>& tests();
int& failures();

struct Register {
  Register(const char* name, std::function<void()> run) { tests().push_back({name, std::move(run)}); }
};

template <typename T>
void show(std::ostream& out, const T& value) { out << value; }
template <typename T>
void show(std::ostream& out, const std::optional<T>& value) {
  if (value) show(out, *value);
  else out << "(none)";
}
template <typename T>
void show(std::ostream& out, const std::vector<T>& values) {
  out << "[";
  for (const auto& value : values) { show(out, value); out << " | "; }
  out << "]";
}

template <typename A, typename B>
void equal(const A& got, const B& wanted, const char* text, const char* file, int line) {
  if (got == wanted) return;
  ++failures();
  std::cout << file << ":" << line << ": " << text << "\n    got    ";
  show(std::cout, got);
  std::cout << "\n    wanted ";
  show(std::cout, wanted);
  std::cout << "\n";
}

}  // namespace check

#define TEST(name)                                         \
  static void name();                                      \
  static const check::Register register_##name(#name, name); \
  static void name()
#define CHECK_EQ(got, ...) check::equal(got, __VA_ARGS__, #got, __FILE__, __LINE__)
#define CHECK(what) check::equal(static_cast<bool>(what), true, #what, __FILE__, __LINE__)
