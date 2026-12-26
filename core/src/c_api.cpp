#include "medrec/c_api.h"

#include <cstdlib>
#include <cstring>
#include <exception>
#include <new>

#include "medrec/core.h"

struct medrec_core {
  std::unique_ptr<medrec::Core> core;
};
struct medrec_scan {
  medrec::Scan scan;
};
struct medrec_steps {
  std::unique_ptr<medrec::ScanInSteps> steps;
};
struct medrec_lookup {
  medrec::Scan scan;
  medrec::LabelLookup lookup;
};

namespace {

char* copy(const std::string& text) {
  auto* out = static_cast<char*>(std::malloc(text.size() + 1));
  if (out) std::memcpy(out, text.c_str(), text.size() + 1);
  return out;
}

// No exception may leave a C function.
template <typename F>
auto guarded(F&& f) noexcept -> decltype(f()) {
  try {
    return f();
  } catch (...) {
    return {};
  }
}

template <typename F>
medrec_core* opened(char** error, F&& make) noexcept {
  if (error) *error = nullptr;
  try {
    return new medrec_core{make()};
  } catch (const std::exception& e) {
    if (error) *error = copy(e.what());
  } catch (...) {
    if (error) *error = copy("unknown error");
  }
  return nullptr;
}

std::string_view view(const medrec_bytes& bytes) {
  return bytes.data ? std::string_view(static_cast<const char*>(bytes.data), bytes.size) : std::string_view();
}

}  // namespace

const char* medrec_version(void) { return medrec::version(); }
void medrec_free(char* text) { std::free(text); }

medrec_core* medrec_core_open(const char* folder, int threads, char** error) {
  return opened(error, [&] { return medrec::Core::from_folder(folder ? folder : "", threads); });
}

medrec_core* medrec_core_create(const medrec_files* f, int threads, char** error) {
  return medrec_core_create_mixed(f, nullptr, threads, error);
}

medrec_core* medrec_core_create_mixed(const medrec_files* f, const medrec_bytes* rest_model, int threads,
                                      char** error) {
  return opened(error, [&] {
    medrec_files files = f ? *f : medrec_files{};
    return std::make_unique<medrec::Core>(
        medrec::Files{view(files.det_model), view(files.cls_model), view(files.rec_model),
                      view(files.ingredients), view(files.ingredients_extra), view(files.brands),
                      rest_model ? view(*rest_model) : std::string_view()},
        threads);
  });
}

void medrec_core_close(medrec_core* core) { delete core; }

char* medrec_store_save(const medrec_core* core) {
  return guarded([&]() -> char* { return core ? copy(core->core->store().to_json()) : nullptr; });
}

int medrec_store_load(medrec_core* core, const char* text) {
  return guarded([&]() -> int { return core && text && core->core->store().from_json(text); });
}

medrec_scan* medrec_scan_encoded(const medrec_core* core, const void* bytes, size_t size) {
  return guarded([&]() -> medrec_scan* {
    if (!core) return nullptr;
    return new medrec_scan{core->core->scan_encoded(view({bytes, size}))};
  });
}

medrec_scan* medrec_scan_pixels(const medrec_core* core, const void* pixels, int width, int height,
                                size_t stride, medrec_pixels format) {
  return guarded([&]() -> medrec_scan* {
    if (!core || format < MEDREC_BGR || format > MEDREC_GRAY) return nullptr;
    return new medrec_scan{core->core->scan_pixels(static_cast<const uint8_t*>(pixels), width, height, stride,
                                                   static_cast<medrec::PixelFormat>(format))};
  });
}

void medrec_scan_free(medrec_scan* scan) { delete scan; }

char* medrec_scan_json(const medrec_scan* scan) {
  return guarded([&]() -> char* { return scan ? copy(medrec::scan_json(scan->scan)) : nullptr; });
}

static_assert(MEDREC_FIRST_LINES == medrec::kFirstLines);

medrec_steps* medrec_steps_encoded(const medrec_core* core, const void* bytes, size_t size, int first_lines) {
  return guarded([&]() -> medrec_steps* {
    if (!core) return nullptr;
    return new medrec_steps{core->core->steps_encoded(view({bytes, size}), first_lines)};
  });
}

medrec_steps* medrec_steps_pixels(const medrec_core* core, const void* pixels, int width, int height,
                                  size_t stride, medrec_pixels format, int first_lines) {
  return guarded([&]() -> medrec_steps* {
    if (!core || format < MEDREC_BGR || format > MEDREC_GRAY) return nullptr;
    return new medrec_steps{core->core->steps_pixels(static_cast<const uint8_t*>(pixels), width, height, stride,
                                                     static_cast<medrec::PixelFormat>(format), first_lines)};
  });
}

medrec_scan* medrec_steps_first(medrec_steps* steps) {
  return guarded([&]() -> medrec_scan* {
    auto scan = steps ? steps->steps->first() : std::nullopt;
    return scan ? new medrec_scan{std::move(*scan)} : nullptr;
  });
}

medrec_scan* medrec_steps_full(medrec_steps* steps) {
  return guarded([&]() -> medrec_scan* {
    auto scan = steps ? steps->steps->full() : std::nullopt;
    return scan ? new medrec_scan{std::move(*scan)} : nullptr;
  });
}

int medrec_steps_more(const medrec_steps* steps) { return steps && steps->steps->more(); }

void medrec_steps_stop(medrec_steps* steps) {
  if (steps) steps->steps->stop();
}

void medrec_steps_free(medrec_steps* steps) { delete steps; }

medrec_lookup* medrec_lookup_start(const medrec_core* core, const medrec_scan* scan) {
  return guarded([&]() -> medrec_lookup* {
    if (!core || !scan) return nullptr;
    return new medrec_lookup{scan->scan, core->core->look_up(scan->scan)};
  });
}

int medrec_lookup_next(const medrec_lookup* lookup, medrec_request* request) {
  const medrec::HttpRequest* next = lookup ? lookup->lookup.next() : nullptr;
  if (!next || !request) return 0;
  *request = {next->url.c_str(), next->timeout_ms, next->delay_ms};
  return 1;
}

void medrec_lookup_answer(medrec_lookup* lookup, medrec_outcome outcome, int http_status, const void* body,
                          size_t size) {
  guarded([&]() -> int {
    if (!lookup) return 0;
    using medrec::HttpAnswer;
    lookup->lookup.answer(outcome == MEDREC_RESPONSE
                              ? HttpAnswer::response(http_status, std::string(view({body, size})))
                          : outcome == MEDREC_TIMEOUT ? HttpAnswer::timeout()
                                                      : HttpAnswer::failed());
    return 1;
  });
}

char* medrec_lookup_json(const medrec_lookup* lookup) {
  return guarded([&]() -> char* {
    return lookup ? copy(medrec::response_json(lookup->scan, lookup->lookup.results())) : nullptr;
  });
}

void medrec_lookup_free(medrec_lookup* lookup) { delete lookup; }
