/*
 * dtext.h - read one day out of the "Examining the Scriptures Daily" EPUB.
 * Plain C with the storage and the inflater passed in, so it runs on a PC too.
 */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint32_t offset;     /* of the zip local header */
    uint32_t csize, usize;
} dt_entry_t;

/* [month 0-11][day 0-30]; usize 0 = no such day */
typedef struct { dt_entry_t day[12][31]; } dt_index_t;

typedef struct {
    void *ctx;
    bool (*read)(void *ctx, uint32_t off, void *buf, size_t n);
    /* raw deflate; true only if exactly out_len bytes came out */
    bool (*inflate)(void *ctx, const uint8_t *in, size_t in_len, uint8_t *out, size_t out_len);
    void *(*alloc)(size_t n);
    void (*free)(void *p);
} dt_io_t;

#define DT_QUOTE_MAX 700
#define DT_REF_MAX   120
#define DT_BODY_MAX  4000

typedef struct {
    char quote[DT_QUOTE_MAX];   /* the day's scripture */
    char ref[DT_REF_MAX];       /* where it's from */
    char body[DT_BODY_MAX];     /* the comment, paragraphs split by blank lines,
                                 * without the two lines below */
    char cite[DT_REF_MAX];      /* "\u2014Acts 20:28" closing the comment, or "" */
    char source[DT_REF_MAX];    /* the publication it's from, or "" */
} dt_day_t;

/* Find every day in the EPUB (size bytes long). Returns how many were found. */
int dt_build_index(const dt_io_t *io, uint32_t size, dt_index_t *ix);
/* month 1-12, day 1-31 */
bool dt_load_day(const dt_io_t *io, const dt_index_t *ix, int month, int day, dt_day_t *out);
