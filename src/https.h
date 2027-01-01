#ifndef HTTPS_H
#define HTTPS_H
#include "util.h"

enum { E_OK, E_CANCEL, E_MEM, E_URL, E_WINSOCK, E_DNS, E_CONNECT, E_TIMEOUT, E_IO,
       E_TLS, E_PROTO, E_REDIRECT, E_SINK };

typedef struct {
	int status;
	int has_len;
	u64 len;             /* Content-Length */
	int has_range;
	u64 range_start;     /* z Content-Range */
	int rate_limited;
	int tls_err;         /* kod bledu BearSSL przy E_TLS */
} HTTP_RESP;

/* Zwraca 0, aby kontynuowac; inna wartosc przerywa z E_SINK. */
typedef int (*http_sink)(void *ctx, const void *data, size_t len);

/* GET po HTTPS, z przekierowaniami. HTTP_RESP jest wypelnione, zanim sink
   dostanie pierwsze dane. range > 0 wysyla naglowek Range. */
int https_get(const char *url, u64 range, HTTP_RESP *r, http_sink sink, void *ctx);

extern volatile LONG g_cancel;

/* Dorzuca zdarzenia uzytkownika (ruch myszy) do puli losowosci. */
void entropy_event(DWORD v);

#endif
