#include "zenoh_adapter.h"

#include <zenoh.h>

#include <string.h>

bool el_zenoh_hello(const char* mode, const char* keyexpr, const char* hello) {
  zenoh_t* z = zenoh_open(mode);
  if (z == NULL) {
    return false;
  }
  const zclose_t key = zc_keyexpr(z, keyexpr);
  const bool ok = key >= 0 && zenoh_put(z, key, hello, (int32_t)strlen(hello)) >= 0;
  zc_free(z, key);
  zenoh_close(z);
  return ok;
}
