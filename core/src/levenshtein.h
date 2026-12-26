#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
/* Edit distance over code points. With max_distance >= 0 the answer may be
   max_distance + 1 for anything further away. Negative means out of memory. */
int32_t medrec_levenshtein(const uint32_t *a, int32_t la, const uint32_t *b, int32_t lb,
                           int32_t max_distance);
#ifdef __cplusplus
}
#endif
