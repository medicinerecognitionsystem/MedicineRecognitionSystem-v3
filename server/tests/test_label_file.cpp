#include <filesystem>
#include <fstream>

#include "check.h"
#include "label_file.h"
#include "new_folder.h"

using namespace medrec;
namespace fs = std::filesystem;

TEST(labels_are_kept_between_starts) {
  NewFolder folder;
  fs::path path = folder.path / "data" / "labels.json";
  {
    MemoryStore store;
    LabelFile file(store, path);  // there is none yet
    store.save_medicine({"ibuprofen", "pain reliever\nfever reducer", "if allergic, \"caf\u00e9\""});
    store.save_synonym({"dolo", "acetaminophen", "161", "rxnorm"});
    file.save();
    file.save();  // over the one that is there
  }
  MemoryStore store;
  LabelFile file(store, path);
  CHECK_EQ(store.medicine("ibuprofen", false)->purpose, std::string("pain reliever\nfever reducer"));
  CHECK_EQ(store.medicine("ibuprofen", false)->do_not_use, std::string("if allergic, \"caf\u00e9\""));
  CHECK_EQ(store.synonym("dolo")->resolved_name, std::string("acetaminophen"));
  CHECK_EQ(std::distance(fs::directory_iterator(path.parent_path()), fs::directory_iterator()), std::ptrdiff_t{1});
}

TEST(a_damaged_label_file_is_replaced) {
  NewFolder folder;
  fs::path path = folder.path / "labels.json";
  std::ofstream(path) << "{\"medicines\": [";
  MemoryStore store;
  LabelFile file(store, path);
  CHECK(!store.medicine("ibuprofen", true));
  store.save_medicine({"ibuprofen", "", ""});
  file.save();
  MemoryStore again;
  LabelFile(again, path);
  CHECK(again.medicine("ibuprofen", false).has_value());
}

TEST(labels_that_cannot_be_written_are_an_error) {
  NewFolder folder;
  fs::create_directories(folder.path / "labels.json");  // a folder in the way
  MemoryStore store;
  LabelFile file(store, folder.path / "labels.json");
  bool threw = false;
  try {
    file.save();
  } catch (const std::exception&) {
    threw = true;
  }
  CHECK(threw);
}
