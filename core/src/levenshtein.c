/*
 * The edit distance of v2's src/clevenshtein/levenshtein.c, unchanged apart from
 * its name. v2's file also holds the slower teaching versions and v1's name
 * index, which nothing here uses.
 */
#include "levenshtein.h"

#include <stdlib.h>
#include <string.h>

#define MRS_ERR_ALLOC (-1)

static int32_t mrs_min3(int32_t a, int32_t b, int32_t c)
{
    int32_t m = a < b ? a : b;
    return m < c ? m : c;
}

static void mrs_trim_affixes(const uint32_t **a, int32_t *la,
                             const uint32_t **b, int32_t *lb)
{
    int32_t start = 0;
    int32_t end = 0;
    int32_t limit;

    if (*la == 0 || *lb == 0) {
        return;
    }

    limit = (*la < *lb) ? *la : *lb;

    while (start < limit && (*a)[start] == (*b)[start]) {
        start++;
    }

    /* The suffix scan must never cross back over the prefix already consumed. */
    limit -= start;
    while (end < limit &&
           (*a)[*la - 1 - end] == (*b)[*lb - 1 - end]) {
        end++;
    }

    *a += start;
    *b += start;
    *la -= (start + end);
    *lb -= (start + end);
}

/*
 * Same O(la * lb) time as the memoised version, but O(min(la, lb)) space and no
 * recursion at all: computing row j only ever needs row j - 1.
 *
 * `max_distance` is an optional cutoff. Pass a negative value for none. When
 * supplied, the function may return `max_distance + 1` instead of the exact
 * distance -- a lower bound, not an answer, so callers must not turn it into a
 * score. 
 */
int32_t medrec_levenshtein(const uint32_t *a, int32_t la,
                                const uint32_t *b, int32_t lb,
                                int32_t max_distance)
{
    int32_t *base;      /* the allocation itself -- the only pointer we free */
    int32_t *previous;
    int32_t *current;
    int32_t *swap_ptr;
    const uint32_t *tmp;
    int32_t i, j, swap, result, row_min;
    int has_cutoff = (max_distance >= 0);

    if (la == lb && (la == 0 || memcmp(a, b, (size_t)la * sizeof(uint32_t)) == 0)) {
        return 0;
    }

    mrs_trim_affixes(&a, &la, &b, &lb);

    /* Keep the shorter string on the inner axis, so the rows stay small. */
    if (la > lb) {
        tmp = a; a = b; b = tmp;
        swap = la; la = lb; lb = swap;
    }

    if (la == 0) {
        /* Nothing left to align: only insertions remain. */
        if (has_cutoff && lb > max_distance) return max_distance + 1;
        return lb;
    }

    /* The distance is at least the length difference, so bail out cheaply. */
    if (has_cutoff && (lb - la) > max_distance) {
        return max_distance + 1;
    }

    base = (int32_t *)malloc((size_t)(la + 1) * 2 * sizeof(int32_t));
    if (base == NULL) {
        return MRS_ERR_ALLOC;
    }
    previous = base;
    current  = base + (la + 1);

    /* previous[i] = distance between a[:i] and the b-prefix seen so far. */
    for (i = 0; i <= la; i++) {
        previous[i] = i;
    }

    for (j = 1; j <= lb; j++) {
        uint32_t char_b = b[j - 1];
        current[0] = j;
        row_min = j;

        for (i = 1; i <= la; i++) {
            int32_t substitution_cost = (a[i - 1] == char_b) ? 0 : 1;
            int32_t value = mrs_min3(
                previous[i] + 1,                       /* deletion */
                current[i - 1] + 1,                    /* insertion */
                previous[i - 1] + substitution_cost);  /* substitution / match */
            current[i] = value;
            if (value < row_min) row_min = value;
        }

        /*
         * Every distance still reachable is at least the row minimum, so once
         * the whole row is past the cutoff the answer cannot come back under it.
         */
        if (has_cutoff && row_min > max_distance) {
            free(base);
            return max_distance + 1;
        }

        swap_ptr = previous; previous = current; current = swap_ptr;
    }

    result = previous[la];
    free(base);
    return result;
}

