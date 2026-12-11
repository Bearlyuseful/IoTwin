/*
 * Per-client send buffer with drop-oldest backpressure.
 *
 * A node that stops reading (or simply cannot keep up) must not stall the
 * whole bus: frames are queued here and the oldest ones are dropped once the
 * buffer is full. CAN state messages are idempotent - the latest state
 * matters, not every intermediate one - so drop-oldest keeps fast consumers
 * unaffected by slow ones.
 *
 * The ring lives in its own translation unit so the drop policy can be unit
 * tested without sockets (see tests/test_outbuf.cpp).
 */
#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define BUS_CLIENT_OUTBUF_BYTES (64 * 1024) /**< Per-client send buffer cap (backpressure). */

typedef struct {
  char buf[BUS_CLIENT_OUTBUF_BYTES];
  size_t head;    /* next byte to send */
  size_t count;   /* queued bytes */
  uint64_t drops; /* frames dropped because the buffer was full */
} OutBuf;

/* Zero-equivalent init; clients are memset, this makes the contract explicit. */
void outbuf_init(OutBuf* out);

/*
 * Queue one line (text[0..length), no NUL required). Makes room by dropping
 * whole oldest lines ("..." up to and including '\n') until the new one fits.
 * A frame larger than the whole buffer empties it (and counts one drop).
 */
void outbuf_push(OutBuf* out, const char* text, size_t length);

/* Queued bytes and drop counter (read-only access for tests/monitoring). */
size_t outbuf_count(const OutBuf* out);
uint64_t outbuf_drops(const OutBuf* out);

#ifdef __cplusplus
}
#endif
