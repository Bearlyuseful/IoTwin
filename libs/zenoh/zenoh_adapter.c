// IoTwin - Zenoh adapter (ADR 0008): publishes a session snapshot under a keyexpr.
#include <string.h>

#include "zenoh_adapter.h"

#include <zenoh.h>

bool el_zenoh_hello(const char* mode, const char* keyexpr, const char* hello)
{
	if (mode == NULL || keyexpr == NULL || hello == NULL)
	{
		return false;
	}

	z_owned_config_t config;
	z_config_default(&config);

	z_owned_session_t session;
	if (z_open(&session, z_move(config), NULL) < 0)
	{
		return false;
	}

	z_view_keyexpr_t key;
	z_view_keyexpr_from_str(&key, keyexpr);

	z_owned_bytes_t payload;
	z_bytes_from_static_str(&payload, (char*)hello);

	const int32_t put = z_put(z_loan(session), z_loan(key), z_move(payload), NULL);
	z_close(z_loan(session), NULL);
	return put >= 0;
}
