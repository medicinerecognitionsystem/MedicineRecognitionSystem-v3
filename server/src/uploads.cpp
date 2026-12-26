#include "uploads.h"

#include <algorithm>

const std::string kTooLarge = "The image is larger than the 10 MB limit.";

namespace {

constexpr auto npos = std::string_view::npos;

char lower(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; }

bool same_word(std::string_view a, std::string_view b) {
  return std::equal(a.begin(), a.end(), b.begin(), b.end(), [](char x, char y) { return lower(x) == lower(y); });
}

std::string_view trimmed(std::string_view s) {
  size_t first = s.find_first_not_of(" \t");
  return first == npos ? "" : s.substr(first, s.find_last_not_of(" \t") - first + 1);
}

// One parameter of a header such as: form-data; name="photo"; filename="a; b.jpg"
std::optional<std::string> parameter(std::string_view header, std::string_view wanted) {
  size_t at = header.find(';');
  while (at != npos) {
    size_t equals = header.find_first_of("=;", at + 1);
    if (equals == npos) return std::nullopt;
    if (header[equals] == ';') {
      at = equals;
      continue;
    }
    std::string_view name = trimmed(header.substr(at + 1, equals - at - 1));
    std::string value;
    at = equals + 1;
    if (at < header.size() && header[at] == '"') {
      for (++at; at < header.size() && header[at] != '"'; ++at) {
        bool escaped = header[at] == '\\' && at + 1 < header.size() && (header[at + 1] == '"' || header[at + 1] == '\\');
        if (escaped) ++at;
        value += header[at];
      }
      at = header.find(';', at);
    } else {
      size_t end = header.find(';', at);
      value = trimmed(header.substr(at, end == npos ? npos : end - at));
      at = end;
    }
    if (same_word(name, wanted)) return value;
  }
  return std::nullopt;
}

std::string_view header_value(std::string_view headers, std::string_view wanted) {
  while (!headers.empty()) {
    size_t end = headers.find("\r\n");
    std::string_view line = headers.substr(0, end);
    size_t colon = line.find(':');
    if (colon != npos && same_word(line.substr(0, colon), wanted)) return trimmed(line.substr(colon + 1));
    headers = end == npos ? "" : headers.substr(end + 2);
  }
  return "";
}

struct Signature {
  std::string_view extension, start;
};
constexpr Signature kSignatures[] = {
    {"png", "\x89PNG\r\n\x1a\n"}, {"jpg", "\xff\xd8\xff"}, {"webp", "RIFF"}, {"bmp", "BM"},
    {"tif", {"II*\0", 4}},        {"tif", {"MM\0*", 4}},
};

// jpg and jpeg are one format, and so are tif and tiff.
std::string_view format_of(std::string_view extension) {
  return extension == "jpeg" ? "jpg" : extension == "tiff" ? "tif" : extension;
}

bool is_accepted(std::string_view extension) {
  return std::any_of(std::begin(kSignatures), std::end(kSignatures),
                     [&](const Signature& s) { return s.extension == format_of(extension); });
}

}  // namespace

std::optional<UploadedFile> uploaded_file(std::string_view content_type, std::string_view body,
                                          std::string_view field) {
  auto boundary = parameter(content_type, "boundary");
  if (!same_word(trimmed(content_type.substr(0, content_type.find(';'))), "multipart/form-data") || !boundary ||
      boundary->empty()) {
    return std::nullopt;
  }
  const std::string delimiter = "\r\n--" + *boundary;
  // The first one has no line before it.
  size_t at = body.substr(0, delimiter.size() - 2) == std::string_view(delimiter).substr(2)
                  ? delimiter.size() - 2
                  : body.find(delimiter);
  if (at == npos) return std::nullopt;
  if (at != delimiter.size() - 2) at += delimiter.size();
  while (body.substr(at, 2) != "--") {
    size_t headers = body.find("\r\n", at);
    size_t contents = headers == npos ? npos : body.find("\r\n\r\n", headers);
    size_t end = contents == npos ? npos : body.find(delimiter, contents + 4);
    if (end == npos) return std::nullopt;
    std::string_view disposition =
        header_value(body.substr(headers + 2, contents - std::min(contents, headers + 2)), "content-disposition");
    if (parameter(disposition, "name") == field) {
      if (auto name = parameter(disposition, "filename")) {
        return UploadedFile{std::move(*name), body.substr(contents + 4, end - contents - 4)};
      }
    }
    at = end + delimiter.size();
  }
  return std::nullopt;
}

std::string extension_of(std::string_view file_name) {
  // Only the last part of a path counts.
  size_t slash = file_name.find_last_of("/\\");
  if (slash != npos) file_name.remove_prefix(slash + 1);
  size_t dot = file_name.rfind('.');
  if (dot == npos) return "";
  std::string extension(file_name.substr(dot + 1));
  std::transform(extension.begin(), extension.end(), extension.begin(), lower);
  bool usable = !extension.empty() && extension.size() <= 8 && std::all_of(extension.begin(), extension.end(), [](char c) {
    return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
  });
  return usable ? extension : "";
}

std::string image_type(std::string_view contents) {
  for (const Signature& s : kSignatures) {
    if (contents.substr(0, s.start.size()) != s.start) continue;
    if (s.extension == "webp" && (contents.size() < 12 || contents.substr(8, 4) != "WEBP")) continue;
    return std::string(s.extension);
  }
  return "";
}

std::string refusal(const UploadedFile& file) {
  if (file.contents.empty()) return "The uploaded file is empty.";
  if (file.contents.size() > kMaxUploadBytes) return kTooLarge;
  std::string claimed = extension_of(file.name);
  if (claimed.empty()) return "The file has no usable extension.";
  if (!is_accepted(claimed)) return "Files of type \"." + claimed + "\" are not accepted.";
  std::string found = image_type(file.contents);
  if (found.empty()) return "The file does not appear to be an image.";
  if (format_of(claimed) != found) return "The file contents do not match its extension.";
  return "";
}
