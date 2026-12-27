#include <fstream>
#include <thread>
#include <vector>

#include "check.h"
#include "descriptions.h"
#include "new_folder.h"

using medrec::LabelStatus;
namespace fs = std::filesystem;

namespace {

const fs::path kFile = fs::path(CORE_FOLDER) / "data/ingredient_descriptions.db";

bool opens(const fs::path& path) {
  try {
    Descriptions descriptions(path);
    return true;
  } catch (const std::exception&) {
    return false;
  }
}

}  // namespace

TEST(describes_an_ingredient_by_the_name_on_the_packet) {
  Descriptions descriptions(kFile);
  auto paracetamol = descriptions.of("paracetamol");
  CHECK(paracetamol.status == LabelStatus::found);
  CHECK(paracetamol.info->purpose.find("pain reliever") != std::string::npos);
  CHECK(paracetamol.info->do_not_use.find("acetaminophen") == std::string::npos);
}

TEST(says_when_there_is_no_description) {
  Descriptions descriptions(kFile);
  CHECK(descriptions.of("ornidazole").status == LabelStatus::no_label);
  CHECK(descriptions.of("ferrous bisglycinate").status == LabelStatus::no_label);
  CHECK(!descriptions.of("").info);
  CHECK(descriptions.of("ibuprofen").status == LabelStatus::found);  // goes on
}

TEST(descriptions_from_several_threads) {
  Descriptions descriptions(kFile);
  std::vector<int> found(8);
  std::vector<std::thread> threads;
  for (int& count : found) {
    threads.emplace_back([&] { for (int i = 0; i < 100; ++i) count += descriptions.of("cetirizine").info.has_value(); });
  }
  for (std::thread& thread : threads) thread.join();
  for (int count : found) CHECK_EQ(count, 100);
}

TEST(a_file_without_descriptions_is_an_error) {
  NewFolder folder;
  CHECK(!opens(folder.path / "missing.db"));
  CHECK(!fs::exists(folder.path / "missing.db"));
  std::ofstream(folder.path / "empty.db").close();
  CHECK(!opens(folder.path / "empty.db"));
  std::ofstream(folder.path / "text.db") << std::string(5000, 'x');
  CHECK(!opens(folder.path / "text.db"));
}
