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

/** @brief Message callback of el_zenoh_sub: key and payload (not NUL-terminated). */
typedef void (*ElZenohMsgCb)(const char* key, const char* payload, size_t len, void* user);

/**
 * Subscribes to @p keyexpr in peer mode and calls @p cb for every sample until
 * *stop != 0 (checked every 20 ms), then closes the session. Returns false if
 * the session or the subscriber could not be declared.
 */
bool el_zenoh_sub(const char* keyexpr, ElZenohMsgCb cb, void* user, volatile int* stop);

/** @brief Publishes @p len bytes under @p keyexpr (peer mode, one-shot session).
 *  Used by the MQTT->Zenoh bridge direction. Returns false on session/put error. */
bool el_zenoh_pub(const char* keyexpr, const void* payload, size_t len);

#ifdef __cplusplus
}
#endif

#endif /* IOTWIN_ZENOH_ADAPTER_H */
