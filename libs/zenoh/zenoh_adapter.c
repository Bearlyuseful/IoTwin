// IoTwin - Zenoh adapter (ADR 0008): publishes a session snapshot under a keyexpr.
#include <string.h>

#include "zenoh_adapter.h"

#include <zenoh.h>

#include <time.h>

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

bool el_zenoh_pub(const char* keyexpr, const void* payload, size_t len)
{
	if (keyexpr == NULL || (payload == NULL && len > 0))
	{
		return false;
	}
	/* One-shot peer session; payload is copied to the stack because the
	 * zenoh-c API used here only offers static-buffer bytes. Cap 4 KiB. */
	unsigned char buf[4096];
	if (len > sizeof(buf))
	{
		return false;
	}
	memcpy(buf, payload, len);

	z_owned_config_t config;
	z_config_default(&config);

	z_owned_session_t session;
	if (z_open(&session, z_move(config), NULL) < 0)
	{
		return false;
	}

	z_view_keyexpr_t key;
	z_view_keyexpr_from_str(&key, keyexpr);

	z_owned_bytes_t bytes;
	z_bytes_from_static_buf(&bytes, buf, len);

	const int32_t put = z_put(z_loan(session), z_loan(key), z_move(bytes), NULL);
	z_close(z_loan(session), NULL);
	return put >= 0;
}

struct ZenohSubCtx
{
	ElZenohMsgCb cb;
	void* user;
};

static void zenoh_sub_call(struct z_loaned_sample_t* sample, void* context)
{
	struct ZenohSubCtx* c = (struct ZenohSubCtx*)context;
	char keybuf[256];
	keybuf[0] = '\0';
	z_view_string_t ks;
	z_keyexpr_as_view_string(z_sample_keyexpr(sample), &ks);
	strncpy(keybuf, z_string_data(z_view_string_loan(&ks)), sizeof(keybuf) - 1);

	const struct z_loaned_bytes_t* payload = z_sample_payload(sample);
	const size_t len = payload != NULL ? z_bytes_len(payload) : 0;
	char buf[512];
	const size_t n = len < sizeof(buf) - 1 ? len : sizeof(buf) - 1;
	if (n > 0)
	{
		struct z_owned_slice_t slice;
		if (z_bytes_to_slice(payload, &slice) >= 0)
		{
			memcpy(buf, z_slice_data(z_slice_loan(&slice)), n);
		}
	}
	buf[n] = '\0';
	c->cb(keybuf, buf, n, c->user);
}

bool el_zenoh_sub(const char* keyexpr, ElZenohMsgCb cb, void* user, volatile int* stop)
{
	if (keyexpr == NULL || cb == NULL || stop == NULL)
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

	struct ZenohSubCtx ctx;
	ctx.cb = cb;
	ctx.user = user;

	z_owned_closure_sample_t closure;
	closure._context = &ctx;
	closure._call = zenoh_sub_call;
	closure._drop = NULL;

	z_owned_subscriber_t subscriber;
	if (z_declare_subscriber(z_loan(session), &subscriber, z_loan(key), z_move(closure), NULL) < 0)
	{
		z_close(z_loan(session), NULL);
		return false;
	}

	while (*stop == 0)
	{
		struct timespec ts;
		ts.tv_sec = 0;
		ts.tv_nsec = 20 * 1000 * 1000;
		nanosleep(&ts, NULL);
	}

	z_undeclare_subscriber(z_move(subscriber));
	z_close(z_loan(session), NULL);
	return true;
}
