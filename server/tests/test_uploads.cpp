// From v2's tests/test_uploads.py. Its tests of stored names and folders are left
// out, because nothing is stored here.
#include "check.h"
#include "uploads.h"

namespace {

const std::string kZeros(64, '\0');
const std::string kPng = "\x89PNG\r\n\x1a\n" + kZeros;
const std::string kJpeg = "\xff\xd8\xff\xe0" + kZeros;
const std::string kWebp = std::string("RIFF\x24\0\0\0WEBP", 12) + kZeros;
const std::string kPhp = "<?php system($_GET['c']); ?>";

std::string why(const std::string& name, const std::string& contents) { return refusal({name, contents}); }

std::string form(const std::string& disposition, const std::string& contents) {
  return "--XX\r\nContent-Disposition: form-data; " + disposition + "\r\nContent-Type: image/png\r\n\r\n" + contents +
         "\r\n--XX--\r\n";
}

std::optional<UploadedFile> photo_in(const std::string& body, const char* type = "multipart/form-data; boundary=XX") {
  return uploaded_file(type, body, "photo");
}

}  // namespace

TEST(reads_the_last_extension_in_lower_case) {
  CHECK_EQ(extension_of("scan.PNG"), std::string("png"));
  CHECK_EQ(extension_of("photo.jpeg"), std::string("jpeg"));
  CHECK_EQ(extension_of("archive.tar.png"), std::string("png"));
}

TEST(ignores_the_folders_in_a_name) {
  CHECK_EQ(extension_of("../../evil/x.png"), std::string("png"));
  CHECK_EQ(extension_of("..\\..\\evil\\x.png"), std::string("png"));
  CHECK_EQ(extension_of("/etc/passwd"), std::string());
  CHECK_EQ(extension_of("C:\\Windows\\System32\\config"), std::string());
  CHECK_EQ(extension_of("folder.png/file"), std::string());
}

TEST(names_without_a_usable_extension) {
  for (const char* name : {"noextension", "trailing.", "", "x.png;rm -rf", "x.png/../..", "x.toolongextension"}) {
    CHECK_EQ(extension_of(name), std::string());
  }
}

TEST(knows_each_type_by_its_first_bytes) {
  CHECK_EQ(image_type(kPng), std::string("png"));
  CHECK_EQ(image_type(kJpeg), std::string("jpg"));
  CHECK_EQ(image_type(kWebp), std::string("webp"));
  CHECK_EQ(image_type("BM1234"), std::string("bmp"));
  CHECK_EQ(image_type(std::string("II*\0", 4)), std::string("tif"));
  CHECK_EQ(image_type(std::string("MM\0*", 4)), std::string("tif"));
  for (const std::string& other : {kPhp, std::string(), std::string("just some text"), std::string("RIFF1234WAVE")}) {
    CHECK_EQ(image_type(other), std::string());
  }
}

TEST(accepts_a_real_picture) {
  CHECK_EQ(why("tablet.png", kPng), std::string());
  CHECK_EQ(why("tablet.jpg", kJpeg), std::string());
  CHECK_EQ(why("tablet.jpeg", kJpeg), std::string());
  CHECK_EQ(why("tablet.webp", kWebp), std::string());
  CHECK_EQ(why("tablet.tif", std::string("MM\0*", 4)), std::string());
  CHECK_EQ(why("tablet.tiff", std::string("II*\0", 4)), std::string());
}

TEST(says_why_a_file_is_refused) {
  CHECK_EQ(why("empty.png", ""), std::string("The uploaded file is empty."));
  CHECK_EQ(why("big.png", kPng + std::string(kMaxUploadBytes, '\0')),
           std::string("The image is larger than the 10 MB limit."));
  CHECK_EQ(why("../../../etc/passwd", kPng), std::string("The file has no usable extension."));
  CHECK_EQ(why("shell.php", kPng), std::string("Files of type \".php\" are not accepted."));
  CHECK_EQ(why("shell.png", kPhp), std::string("The file does not appear to be an image."));
  CHECK_EQ(why("tablet.webp", kPng), std::string("The file contents do not match its extension."));
}

TEST(exactly_ten_megabytes_is_accepted) {
  std::string photo = kPng;
  photo.resize(kMaxUploadBytes);
  CHECK_EQ(why("big.png", photo), std::string());
  CHECK_EQ(why("big.png", photo + "x"), std::string("The image is larger than the 10 MB limit."));
}

TEST(finds_the_photo_in_a_form) {
  std::string contents = kPng + "\r\n--X\r\n\r\n--";  // almost a boundary
  std::string body = form("name=\"photo\"; filename=\"a.png\"", contents);
  auto photo = photo_in(body);
  CHECK(photo.has_value());
  CHECK_EQ(photo->name, std::string("a.png"));
  CHECK_EQ(std::string(photo->contents), contents);

  // After another field, and with things written differently.
  std::string other = "--XX\r\ncontent-disposition: form-data; name=\"note\"\r\n\r\nphoto\r\n";
  body = other + form("NAME=photo;filename=b.png", "abc");
  photo = photo_in(body, "Multipart/Form-Data; charset=x; boundary=\"XX\"");
  CHECK(photo.has_value());
  CHECK_EQ(photo->name, std::string("b.png"));
  CHECK_EQ(std::string(photo->contents), std::string("abc"));

  body = form("name=\"photo\"; filename=\"\"", "");
  photo = photo_in(body);
  CHECK(photo.has_value());
  CHECK(photo->contents.empty());
}

TEST(file_names_with_signs_in_them) {
  CHECK_EQ(photo_in(form("name=\"photo\"; filename=\"box; front.png\"", "x"))->name, std::string("box; front.png"));
  CHECK_EQ(photo_in(form("name=\"photo\"; filename=\"a\\\"b.png\"", "x"))->name, std::string("a\"b.png"));
  CHECK_EQ(photo_in(form("name=\"photo\"; filename=\"..\\..\\x.png\"", "x"))->name, std::string("..\\..\\x.png"));
  CHECK_EQ(photo_in(form("filename=\"name=photo; x.png\"; name=\"photo\"", "x"))->name,
           std::string("name=photo; x.png"));
}

TEST(forms_without_a_photo) {
  CHECK(!photo_in(form("name=\"image\"; filename=\"a.png\"", kPng)));
  CHECK(!photo_in(form("name=\"photo\"", "text, not a file")));
  CHECK(!photo_in(""));
  CHECK(!photo_in("--XX--\r\n"));
  CHECK(!photo_in("--XX"));
  CHECK(!photo_in("--XX\r\n"));
  CHECK(!photo_in("--XX\r\n\r\n\r\n--XX"));
  CHECK(!photo_in("nothing like a form"));
  std::string whole = form("name=\"photo\"; filename=\"a.png\"", kPng);
  CHECK(photo_in(whole).has_value());
  CHECK(!photo_in(whole, "multipart/form-data"));
  CHECK(!photo_in(whole, "multipart/form-data; boundary="));
  CHECK(!photo_in(whole, "application/json; boundary=XX"));
  // Cut off anywhere before the boundary that ends the photo.
  for (size_t length = 0; length + 6 < whole.size(); ++length) CHECK(!photo_in(whole.substr(0, length)));
}
