#ifndef IOTWIN_ZENOH_ADAPTER_H
#define IOTWIN_ZENOH_ADAPTER_H

/**
 * @file zenoh_adapter.h
 * @brief Zenoh adapter for the simulation session (ADR 0008), skeleton.
 *
 * Publishes session snapshots under a key expression so a remote viewer
 * (Unreal, a PREEMPT_RT board) can subscribe. Built only with
 * -DIOTWIN_ZENOH=ON; zenoh-c must be installed (pkg-config zenoh-c).
 */

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Opens a Zenoh session at @p mode ("p"/"c") and publishes @p hello
 *  under @p keyexpr. Returns false when the session cannot be opened. */
bool el_zenoh_hello(const char* mode, const char* keyexpr, const char* hello);

#ifdef __cplusplus
}
#endif

#endif /* IOTWIN_ZENOH_ADAPTER_H */
