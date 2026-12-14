#include "outbuf.h"

#include <string.h>

void outbuf_init(OutBuf* out) {
  out->head = 0;
  out->count = 0;
  out->drops = 0;
}

/* Drops the oldest complete line of the buffer ("..." up to and including '\n'). */
static void outbuf_drop_oldest(OutBuf* out) {
  size_t i = 0;
  while (i < out->count && out->buf[(out->head + i) % BUS_CLIENT_OUTBUF_BYTES] != '\n') {
    i++;
  }
  if (i < out->count) {
    i++; /* include the '\n' */
  }
  out->head = (out->head + i) % BUS_CLIENT_OUTBUF_BYTES;
  out->count -= i;
  out->drops++;
}


void outbuf_push(OutBuf* out, const char* text, size_t length) {
  if (length > BUS_CLIENT_OUTBUF_BYTES) {
    out->head = 0;
    out->count = 0;
    out->drops++;
    return;
  }
  /* Make room by dropping the oldest frames until the new one fits. */
  while (out->count > 0 && BUS_CLIENT_OUTBUF_BYTES - out->count < length) {
    outbuf_drop_oldest(out);
  }
  if (BUS_CLIENT_OUTBUF_BYTES - out->count < length) {
    return; /* buffer empty but the frame does not fit - cannot happen */
  }
  const size_t pos = (out->head + out->count) % BUS_CLIENT_OUTBUF_BYTES;
  const size_t first = length < BUS_CLIENT_OUTBUF_BYTES - pos ? length : BUS_CLIENT_OUTBUF_BYTES - pos;
  memcpy(out->buf + pos, text, first);
  if (length > first) {
    memcpy(out->buf, text + first, length - first);
  }
  out->count += length;
}


size_t outbuf_count(const OutBuf* out) { return out->count; }

uint64_t outbuf_drops(const OutBuf* out) { return out->drops; }
