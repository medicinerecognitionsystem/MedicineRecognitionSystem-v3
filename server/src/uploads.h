// What may be uploaded. The rules and messages are v2's (utils/helper/uploads.py).
#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

constexpr size_t kMaxUploadBytes = 10 * 1024 * 1024;
extern const std::string kTooLarge;

struct UploadedFile {
  std::string name;           // as the sender wrote it, so never used as a path
  std::string_view contents;  // inside the request's body
};

// The file in one field of a multipart form. Nothing if it is not there. Crow's
// own reader cuts a file name at "; " and copies the photo several times.
std::optional<UploadedFile> uploaded_file(std::string_view content_type, std::string_view body,
                                          std::string_view field);

// The lowercase extension without the dot, or "" if there is no usable one.
std::string extension_of(std::string_view file_name);
// The type that the first bytes show, or "".
std::string image_type(std::string_view contents);
// Why the file is refused, or "" if it is not. Name and contents must agree.
std::string refusal(const UploadedFile& file);
