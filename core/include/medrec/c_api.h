/*
 * The core for Kotlin (through JNI), Swift and anything else that can call C.
 *
 *   medrec_core *core = medrec_core_open(folder, 0, &error);   once
 *   medrec_scan *scan = medrec_scan_encoded(core, jpeg, size);
 *   char *names = medrec_scan_json(scan);                      show the names now
 *   medrec_lookup *lookup = medrec_lookup_start(core, scan);
 *   medrec_request request;
 *   while (medrec_lookup_next(lookup, &request)) {
 *     ... fetch request.url ...
 *     medrec_lookup_answer(lookup, MEDREC_RESPONSE, status, body, size);
 *   }
 *   char *answer = medrec_lookup_json(lookup);                 names and labels
 *
 * Or the names sooner, on a background thread:
 *
 *   medrec_steps *steps = medrec_steps_pixels(core, ..., MEDREC_FIRST_LINES);
 *   medrec_scan *early = medrec_steps_first(steps);
 *   if (early && medrec_steps_more(steps)) ... show it if its status is "found" ...
 *   medrec_scan *scan = medrec_steps_full(steps);          replaces the early one
 *   medrec_steps_free(steps);
 *
 * All text is UTF-8. For Java, make strings from the bytes: NewStringUTF expects
 * another encoding. Free text with medrec_free and the rest with its own function;
 * NULL is allowed. A scan or a lookup is for one thread at a time, the core for
 * any number. The core must outlive its lookups.
 */
#ifndef MEDREC_C_API_H
#define MEDREC_C_API_H

#include <stddef.h>
#include <stdint.h>

#if defined(MEDREC_SHARED) && defined(_WIN32)
#  ifdef MEDREC_BUILDING
#    define MEDREC_API __declspec(dllexport)
#  else
#    define MEDREC_API __declspec(dllimport)
#  endif
#elif defined(__GNUC__)
#  define MEDREC_API __attribute__((visibility("default")))
#else
#  define MEDREC_API
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef struct medrec_core medrec_core;
typedef struct medrec_scan medrec_scan;
typedef struct medrec_lookup medrec_lookup;
typedef struct medrec_steps medrec_steps;

typedef struct medrec_bytes {
  const void *data;
  size_t size;
} medrec_bytes;

/* The contents of the six files, for apps that keep them in an archive. */
typedef struct medrec_files {
  medrec_bytes det_model;         /* PP-OCRv6_det_small.onnx */
  medrec_bytes cls_model;         /* ch_ppocr_mobile_v2.0_cls_mobile.onnx */
  medrec_bytes rec_model;         /* PP-OCRv6_rec_small.onnx */
  medrec_bytes ingredients;       /* ingredients.txt */
  medrec_bytes ingredients_extra; /* ingredients_extra.txt */
  medrec_bytes brands;            /* brands_nepal.csv */
} medrec_files;

typedef enum medrec_pixels {
  MEDREC_BGR = 0,
  MEDREC_RGB = 1,
  MEDREC_RGBA = 2, /* Android's ARGB_8888 bitmaps */
  MEDREC_BGRA = 3, /* common on Apple */
  MEDREC_GRAY = 4
} medrec_pixels;

typedef enum medrec_outcome {
  MEDREC_RESPONSE = 0, /* any HTTP status, 404 and 500 included */
  MEDREC_TIMEOUT = 1,  /* took longer than timeout_ms, connecting included */
  MEDREC_FAILED = 2    /* no connection, or it broke off */
} medrec_outcome;

typedef struct medrec_request {
  const char *url; /* GET, "Accept: application/json"; valid until the answer */
  int timeout_ms;  /* for the whole request */
  int delay_ms;    /* wait this long first */
} medrec_request;

MEDREC_API const char *medrec_version(void);
MEDREC_API void medrec_free(char *text);

/* Loads everything; takes a moment. NULL on failure, and then *error says why
   (free it; error may be NULL). threads: 0 lets ONNX Runtime choose. */
MEDREC_API medrec_core *medrec_core_open(const char *folder, int threads, char **error);
MEDREC_API medrec_core *medrec_core_create(const medrec_files *files, int threads, char **error);
/* For the phone apps, see "A mix of models" in README.md. The same, with a faster recognition model
   for the lines that medrec_steps_first leaves. It is used only if that first result was
   "found"; otherwise rec_model reads them too. NULL or empty: as medrec_core_create. */
MEDREC_API medrec_core *medrec_core_create_mixed(const medrec_files *files, const medrec_bytes *rest_model,
                                                 int threads, char **error);
MEDREC_API void medrec_core_close(medrec_core *core);

/* Labels and US names already looked up, as text to keep in a file. */
MEDREC_API char *medrec_store_save(const medrec_core *core);
MEDREC_API int medrec_store_load(medrec_core *core, const char *text); /* 1 if it could be read */

/* NULL only if reading failed for a reason other than the picture itself. */
MEDREC_API medrec_scan *medrec_scan_encoded(const medrec_core *core, const void *bytes, size_t size);
MEDREC_API medrec_scan *medrec_scan_pixels(const medrec_core *core, const void *pixels, int width,
                                           int height, size_t stride, medrec_pixels format);
MEDREC_API void medrec_scan_free(medrec_scan *scan);
/* {"status": "found" | "uncertain" | "nothing" | "bad_image", ...}; see README.md */
MEDREC_API char *medrec_scan_json(const medrec_scan *scan);

/* One photo in two steps: the tallest lines first, then the rest. No line is found or
   read twice. These two only open the picture and copy it, so the handle for
   medrec_steps_stop is there before the slow part. first_lines: MEDREC_FIRST_LINES,
   or 0 to read all lines in the first step. */
#define MEDREC_FIRST_LINES 12
MEDREC_API medrec_steps *medrec_steps_encoded(const medrec_core *core, const void *bytes, size_t size,
                                              int first_lines);
MEDREC_API medrec_steps *medrec_steps_pixels(const medrec_core *core, const void *pixels, int width,
                                             int height, size_t stride, medrec_pixels format, int first_lines);
/* The result of the tallest lines. While medrec_steps_more says 1, it is an early one:
   show its medicines if the status is "found", and nothing otherwise. "uncertain",
   "nothing" and the list "uncertain" mean nothing yet. The full result can still add a
   medicine, and replace a name with "matchedBy": "brand".
   When medrec_steps_more says 0, this is the final result, whatever its status.
   Free it with medrec_scan_free. NULL if stopped or if reading failed. */
MEDREC_API medrec_scan *medrec_steps_first(medrec_steps *steps);
/* 1 if lines are left to read, once medrec_steps_first is back. */
MEDREC_API int medrec_steps_more(const medrec_steps *steps);
/* The result of all lines. NULL if stopped or if reading failed. */
MEDREC_API medrec_scan *medrec_steps_full(medrec_steps *steps);
/* The only function for another thread: ends the reading before the next group of six
   lines, for good. Finding the lines, the first part, cannot be interrupted. */
MEDREC_API void medrec_steps_stop(medrec_steps *steps);
/* Not while another function still uses it. The scans stay valid. */
MEDREC_API void medrec_steps_free(medrec_steps *steps);

/* The scan may be freed once this returns. */
MEDREC_API medrec_lookup *medrec_lookup_start(const medrec_core *core, const medrec_scan *scan);
/* 1 and the request to make next, or 0 when there is none left. */
MEDREC_API int medrec_lookup_next(const medrec_lookup *lookup, medrec_request *request);
MEDREC_API void medrec_lookup_answer(medrec_lookup *lookup, medrec_outcome outcome, int http_status,
                                     const void *body, size_t size);
/* What v2's server answers. May be asked early: labels not there yet are "unreachable". */
MEDREC_API char *medrec_lookup_json(const medrec_lookup *lookup);
MEDREC_API void medrec_lookup_free(medrec_lookup *lookup);

#ifdef __cplusplus
}
#endif
#endif
