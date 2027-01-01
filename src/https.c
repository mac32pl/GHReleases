/* HTTPS na Winsock 1.1 i BearSSL. Nie korzysta z systemowego SSL. */
#include <winsock.h>
#include "https.h"
#include "bearssl.h"
#include "anchors.h"

#define IO_TIMEOUT 60
#define CONNECT_TIMEOUT 25
#define MAX_URL 8192

volatile LONG g_cancel;

typedef struct {
	br_ssl_client_context sc;
	br_x509_minimal_context xc;
	br_sslio_context io;
	unsigned char iobuf[BR_SSL_BUFSIZE_BIDI];
	SOCKET s;
	int ioerr;
	unsigned char rb[4096];
	size_t rpos, rlen;
	int eof;
} CONN;

/* ---------- losowosc ---------- */

static volatile DWORD ev_pool[16];
static volatile DWORD ev_pos;

void entropy_event(DWORD v)
{
	LARGE_INTEGER q;
	DWORD i = ev_pos++ & 15;
	q.LowPart = 0;
	QueryPerformanceCounter(&q);
	ev_pool[i] = (ev_pool[i] << 7 | ev_pool[i] >> 25) ^ v ^ q.LowPart ^ GetTickCount() << 16;
}

static void get_seed(unsigned char out[32])
{
	static unsigned char pool[32];
	static int seeded;
	typedef BOOL (WINAPI *ACQ)(ULONG_PTR *, LPCSTR, LPCSTR, DWORD, DWORD);
	typedef BOOL (WINAPI *GEN)(ULONG_PTR, DWORD, BYTE *);
	typedef BOOL (WINAPI *REL)(ULONG_PTR, DWORD);
	br_sha256_context h;
	LARGE_INTEGER q;
	SYSTEMTIME st;
	MEMORYSTATUS ms;
	POINT pt;
	FILETIME ft[4];
	DWORD d[8], t0;
	unsigned char sys[32];
	int i, good = 0;
	HMODULE adv;

	br_sha256_init(&h);
	br_sha256_update(&h, pool, sizeof pool);

	/* CryptoAPI jest od Win95 OSR2 / IE 3; starszy Win95 go nie ma. */
	adv = LoadLibraryA("advapi32.dll");
	if (adv) {
		ACQ acq = (ACQ)(void *)GetProcAddress(adv, "CryptAcquireContextA");
		GEN gen = (GEN)(void *)GetProcAddress(adv, "CryptGenRandom");
		REL rel = (REL)(void *)GetProcAddress(adv, "CryptReleaseContext");
		ULONG_PTR prov;
		if (acq && gen && rel && acq(&prov, NULL, NULL, 1, 0xF0000000)) {
			if (gen(prov, sizeof sys, sys)) {
				br_sha256_update(&h, sys, sizeof sys);
				good = 1;
			}
			rel(prov, 0);
		}
		FreeLibrary(adv);
	}

	/* Zawsze domieszane, a bez CryptoAPI jedyne zrodlo: stan systemu,
	   ruchy myszy i rozrzut czasu miedzy taktami zegara (raz na uruchomienie, na Win9x ok. 3,5 s). */
	GetSystemTime(&st);
	br_sha256_update(&h, &st, sizeof st);
	ms.dwLength = sizeof ms;
	GlobalMemoryStatus(&ms);
	br_sha256_update(&h, &ms, sizeof ms);
	GetCursorPos(&pt);
	br_sha256_update(&h, &pt, sizeof pt);
	memset(ft, 0, sizeof ft);
	GetThreadTimes(GetCurrentThread(), &ft[0], &ft[1], &ft[2], &ft[3]);
	br_sha256_update(&h, ft, sizeof ft);
	d[0] = GetCurrentProcessId();
	d[1] = GetCurrentThreadId();
	d[2] = GetTickCount();
	d[3] = (DWORD)GetActiveWindow();
	d[4] = (DWORD)&h;
	d[5] = GetMessageTime();
	d[6] = d[7] = 0;
	GetDiskFreeSpaceA(NULL, &d[5], &d[6], &d[7], &d[3]);
	br_sha256_update(&h, d, sizeof d);
	for (i = 0; i < 16; i++) { DWORD e = ev_pool[i]; br_sha256_update(&h, &e, 4); }
	for (i = good || seeded ? 4 : 64; i; i--) {
		DWORD spin = 0;
		t0 = GetTickCount();
		while (GetTickCount() == t0) spin++;
		q.QuadPart = 0;
		QueryPerformanceCounter(&q);
		br_sha256_update(&h, &spin, sizeof spin);
		br_sha256_update(&h, &q, sizeof q);
		if (i & 1) Sleep(1);
	}
	br_sha256_out(&h, pool);
	seeded = 1;

	br_sha256_init(&h);
	br_sha256_update(&h, "seed", 4);
	br_sha256_update(&h, pool, 32);
	br_sha256_out(&h, out);
	br_sha256_init(&h);
	br_sha256_update(&h, "next", 4);
	br_sha256_update(&h, pool, 32);
	br_sha256_out(&h, pool);
}

/* ---------- opcjonalny cacert.pem obok EXE ---------- */

static br_x509_trust_anchor *ta_list;
static size_t ta_num;

typedef struct { unsigned char *p; size_t n, cap; int bad; } BUF;

static void buf_add(void *ctx, const void *data, size_t len)
{
	BUF *b = ctx;
	if (b->bad) return;
	if (b->n + len > b->cap) {
		size_t c = (b->n + len) * 2 + 256;
		void *q = xrealloc(b->p, c);
		if (!q) { b->bad = 1; return; }
		b->p = q;
		b->cap = c;
	}
	memcpy(b->p + b->n, data, len);
	b->n += len;
}

static unsigned char *dup(const void *p, size_t n)
{
	unsigned char *q = xalloc(n ? n : 1);
	if (q) memcpy(q, p, n);
	return q;
}

static void add_cert(const BUF *der)
{
	br_x509_decoder_context *dc = xalloc(sizeof *dc);
	BUF dn = { 0 };
	br_x509_pkey *k;
	br_x509_trust_anchor ta, *q;

	if (!dc) return;
	br_x509_decoder_init(dc, buf_add, &dn);
	br_x509_decoder_push(dc, der->p, der->n);
	k = br_x509_decoder_get_pkey(dc);
	if (k && !dn.bad && br_x509_decoder_isCA(dc)) {
		memset(&ta, 0, sizeof ta);
		ta.dn.data = dn.p;
		ta.dn.len = dn.n;
		ta.flags = BR_X509_TA_CA;
		ta.pkey = *k;
		if (k->key_type == BR_KEYTYPE_RSA) {
			ta.pkey.key.rsa.n = dup(k->key.rsa.n, k->key.rsa.nlen);
			ta.pkey.key.rsa.e = dup(k->key.rsa.e, k->key.rsa.elen);
			if (!ta.pkey.key.rsa.n || !ta.pkey.key.rsa.e) goto out;
		} else {
			ta.pkey.key.ec.q = dup(k->key.ec.q, k->key.ec.qlen);
			if (!ta.pkey.key.ec.q) goto out;
		}
		q = xrealloc(ta_list, (ta_num + 1) * sizeof *q);
		if (q) {
			ta_list = q;
			ta_list[ta_num++] = ta;
			dn.p = NULL;
		}
	}
out:
	xfree(dn.p);
	xfree(dc);
}

static void load_anchors(void)
{
	char path[MAX_PATH + 16];
	char *slash, *p;
	HANDLE f;
	DWORD size, got = 0;
	char *pem;
	br_pem_decoder_context pc;
	BUF der = { 0 };
	int in_cert = 0;
	size_t left;

	if (ta_list) return;
	ta_list = xalloc(sizeof TAs);
	if (!ta_list) return;
	memcpy(ta_list, TAs, sizeof TAs);
	ta_num = TAs_NUM;

	path[0] = 0;
	GetModuleFileNameA(NULL, path, MAX_PATH);
	for (slash = p = path; *p; p++) if (*p == '\\') slash = p + 1;
	*slash = 0;
	cat(path, sizeof path, "cacert.pem");
	f = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
	if (f == INVALID_HANDLE_VALUE) return;
	size = GetFileSize(f, NULL);
	pem = size < 4 * 1024 * 1024 ? xalloc(size + 2) : NULL;
	if (pem && ReadFile(f, pem, size, &got, NULL)) {
		pem[got++] = '\n';
		br_pem_decoder_init(&pc);
		for (p = pem, left = got; left;) {
			size_t n = br_pem_decoder_push(&pc, p, left);
			p += n;
			left -= n;
			switch (br_pem_decoder_event(&pc)) {
			case BR_PEM_BEGIN_OBJ:
				in_cert = eq(br_pem_decoder_name(&pc), "CERTIFICATE");
				der.n = 0;
				der.bad = 0;
				br_pem_decoder_setdest(&pc, in_cert ? buf_add : 0, &der);
				break;
			case BR_PEM_END_OBJ:
				if (in_cert && !der.bad) add_cert(&der);
				in_cert = 0;
				break;
			case BR_PEM_ERROR:
				left = 0;
				break;
			}
		}
	}
	xfree(der.p);
	xfree(pem);
	CloseHandle(f);
}

/* ---------- gniazdo ---------- */

/* Czeka na gniazdo krotkimi porcjami, zeby Anuluj dzialalo od razu. */
static int sock_wait(SOCKET s, int wr, int secs)
{
	DWORD t0 = GetTickCount();
	for (;;) {
		fd_set a, x;
		struct timeval tv = { 0, 200000 };
		int n;
		if (g_cancel) return E_CANCEL;
		FD_ZERO(&a);
		FD_SET(s, &a);
		FD_ZERO(&x);
		FD_SET(s, &x);
		n = select(0, wr ? NULL : &a, wr ? &a : NULL, wr ? &x : NULL, &tv);
		if (n < 0) return E_IO;
		if (n > 0) return FD_ISSET(s, &a) ? E_OK : E_CONNECT;
		if (GetTickCount() - t0 > (DWORD)secs * 1000) return E_TIMEOUT;
	}
}

static int cb_read(void *ctx, unsigned char *data, size_t len)
{
	CONN *c = ctx;
	for (;;) {
		int n;
		if ((c->ioerr = sock_wait(c->s, 0, IO_TIMEOUT)) != 0) return -1;
		n = recv(c->s, (char *)data, (int)len, 0);
		if (n > 0) return n;
		if (n < 0 && WSAGetLastError() == WSAEWOULDBLOCK) continue;
		c->ioerr = E_IO;
		return -1;
	}
}

static int cb_write(void *ctx, const unsigned char *data, size_t len)
{
	CONN *c = ctx;
	for (;;) {
		int n;
		if ((c->ioerr = sock_wait(c->s, 1, IO_TIMEOUT)) != 0) return -1;
		n = send(c->s, (const char *)data, (int)len, 0);
		if (n > 0) return n;
		if (n < 0 && WSAGetLastError() == WSAEWOULDBLOCK) continue;
		c->ioerr = E_IO;
		return -1;
	}
}

static int tcp_connect(const char *host, int port, SOCKET *out)
{
	static int started;
	struct hostent *he;
	int i, n, err = E_CONNECT;
	struct in_addr addr[8];

	if (!started) {
		WSADATA wd;
		if (WSAStartup(0x0101, &wd)) return E_WINSOCK;
		started = 1;
	}
	he = gethostbyname(host);
	if (g_cancel) return E_CANCEL;
	if (!he || he->h_addrtype != AF_INET) return E_DNS;
	for (n = 0; n < 8 && he->h_addr_list[n]; n++)
		memcpy(&addr[n], he->h_addr_list[n], sizeof addr[n]);
	for (i = 0; i < n; i++) {
		struct sockaddr_in sa;
		u_long nb = 1;
		SOCKET s = socket(AF_INET, SOCK_STREAM, 0);
		if (s == INVALID_SOCKET) return E_WINSOCK;
		ioctlsocket(s, FIONBIO, &nb);
		memset(&sa, 0, sizeof sa);
		sa.sin_family = AF_INET;
		sa.sin_port = htons((u_short)port);
		sa.sin_addr = addr[i];
		if (connect(s, (struct sockaddr *)&sa, sizeof sa) == 0) err = E_OK;
		else if (WSAGetLastError() == WSAEWOULDBLOCK) err = sock_wait(s, 1, CONNECT_TIMEOUT);
		else err = E_CONNECT;
		if (err == E_OK) { *out = s; return E_OK; }
		closesocket(s);
		if (err == E_CANCEL) return err;
	}
	return err;
}

/* ---------- TLS ---------- */

static void set_time(br_x509_minimal_context *xc)
{
	SYSTEMTIME st;
	FILETIME ft;
	u64 t;
	GetSystemTime(&st);
	SystemTimeToFileTime(&st, &ft);
	t = ((u64)ft.dwHighDateTime << 32 | ft.dwLowDateTime) / 10000000;
	/* FILETIME liczy od 1601-01-01, BearSSL dni od roku 0. */
	br_x509_minimal_set_time(xc, (uint32_t)(t / 86400) + 584754, (uint32_t)(t % 86400));
}

static void tls_close(CONN *c)
{
	if (!c) return;
	closesocket(c->s);
	xfree(c);
}

static int tls_open(const char *host, int port, CONN **out, int *tls_err)
{
	/* ChaCha20 i certyfikaty RSA sa wielokrotnie szybsze na 486/Pentium
	   niz AES i ECDSA P-384, wiec najpierw proponujemy tylko je. */
	static const uint16_t fast[] = { BR_TLS_ECDHE_RSA_WITH_CHACHA20_POLY1305_SHA256 };
	static const uint16_t full[] = {
		BR_TLS_ECDHE_RSA_WITH_CHACHA20_POLY1305_SHA256,
		BR_TLS_ECDHE_ECDSA_WITH_CHACHA20_POLY1305_SHA256,
		BR_TLS_ECDHE_RSA_WITH_AES_128_GCM_SHA256,
		BR_TLS_ECDHE_ECDSA_WITH_AES_128_GCM_SHA256,
		BR_TLS_ECDHE_RSA_WITH_AES_256_GCM_SHA384,
		BR_TLS_ECDHE_ECDSA_WITH_AES_256_GCM_SHA384
	};
	int attempt, err;

	load_anchors();
	if (!ta_list) return E_MEM;
	for (attempt = 0; attempt < 2; attempt++) {
		unsigned char seed[32];
		CONN *c = xalloc(sizeof *c);
		if (!c) return E_MEM;
		err = tcp_connect(host, port, &c->s);
		if (err) { xfree(c); return err; }
		br_ssl_client_init_full(&c->sc, &c->xc, ta_list, ta_num);
		br_ssl_engine_set_versions(&c->sc.eng, BR_TLS12, BR_TLS12);
		if (attempt == 0) br_ssl_engine_set_suites(&c->sc.eng, fast, 1);
		else br_ssl_engine_set_suites(&c->sc.eng, full, sizeof full / sizeof *full);
		set_time(&c->xc);
		br_ssl_engine_set_buffer(&c->sc.eng, c->iobuf, sizeof c->iobuf, 1);
		get_seed(seed);
		br_ssl_engine_inject_entropy(&c->sc.eng, seed, sizeof seed);
		err = E_TLS;
		if (br_ssl_client_reset(&c->sc, host, 0)) {
			br_sslio_init(&c->io, &c->sc.eng, cb_read, c, cb_write, c);
			if (br_sslio_flush(&c->io) == 0) { *out = c; return E_OK; }
		}
		*tls_err = br_ssl_engine_last_error(&c->sc.eng);
		if (*tls_err == BR_ERR_IO || *tls_err == BR_ERR_OK) err = c->ioerr ? c->ioerr : E_IO;
		tls_close(c);
		/* Druga proba tylko wtedy, gdy serwer odrzucil liste szyfrow. */
		if (err != E_TLS || *tls_err < BR_ERR_RECV_FATAL_ALERT) return err;
	}
	return err;
}

/* ---------- HTTP ---------- */

static int fill(CONN *c, HTTP_RESP *r)
{
	int n, e;
	if (c->eof) return E_IO;
	n = br_sslio_read(&c->io, c->rb, sizeof c->rb);
	if (n > 0) { c->rpos = 0; c->rlen = n; return E_OK; }
	c->rpos = c->rlen = 0;
	e = br_ssl_engine_last_error(&c->sc.eng);
	if (e == BR_ERR_OK) { c->eof = 1; return E_IO; }
	if (e == BR_ERR_IO) return c->ioerr ? c->ioerr : E_IO;
	r->tls_err = e;
	return E_TLS;
}

/* Za dlugie linie sa obcinane (GitHub wysyla kilkukilobajtowe CSP). */
static int read_line(CONN *c, HTTP_RESP *r, char *b, size_t cap, int *cut)
{
	size_t n = 0;
	*cut = 0;
	for (;;) {
		char ch;
		if (c->rpos == c->rlen) { int e = fill(c, r); if (e) return e; }
		ch = (char)c->rb[c->rpos++];
		if (ch == '\n') break;
		if (ch == '\r') continue;
		if (n + 1 < cap) b[n++] = ch; else *cut = 1;
	}
	b[n] = 0;
	return E_OK;
}

static int pump(CONN *c, HTTP_RESP *r, u64 left, int until_eof, http_sink sink, void *ctx)
{
	while (until_eof || left) {
		size_t n;
		if (g_cancel) return E_CANCEL;
		if (c->rpos == c->rlen) {
			int e = fill(c, r);
			if (e) return until_eof && c->eof ? E_OK : e;
		}
		n = c->rlen - c->rpos;
		if (!until_eof && n > left) n = (size_t)left;
		if (sink(ctx, c->rb + c->rpos, n)) return E_SINK;
		c->rpos += n;
		left -= n;
	}
	return E_OK;
}

static int body(CONN *c, HTTP_RESP *r, int chunked, http_sink sink, void *ctx)
{
	char ln[64];
	int cut, e;
	if (!chunked) return pump(c, r, r->len, !r->has_len, sink, ctx);
	for (;;) {
		u64 n = 0;
		int i;
		if ((e = read_line(c, r, ln, sizeof ln, &cut)) != 0) return e;
		for (i = 0; i < 15; i++) {
			int ch = ln[i] | 32;
			if (ch >= '0' && ch <= '9') n = n << 4 | (ch - '0');
			else if (ch >= 'a' && ch <= 'f') n = n << 4 | (ch - 'a' + 10);
			else break;
		}
		if (!i) return E_PROTO;
		if (!n) return E_OK;
		if ((e = pump(c, r, n, 0, sink, ctx)) != 0) return e;
		if ((e = read_line(c, r, ln, sizeof ln, &cut)) != 0) return e;
		if (ln[0]) return E_PROTO;
	}
}

static int split_url(const char *url, char *host, size_t hcap, int *port, const char **path)
{
	size_t n = 0;
	const char *p;
	if (!starts_i(url, "https://")) return E_URL;
	for (p = url + 8; *p && *p != '/' && *p != ':' && *p != '?' && *p != '#'; p++) {
		if (*p <= ' ' || *p == '@' || n + 1 >= hcap) return E_URL;
		host[n++] = *p;
	}
	host[n] = 0;
	if (!n) return E_URL;
	*port = 443;
	if (*p == ':') {
		*port = (int)parse_u64(++p);
		while (*p >= '0' && *p <= '9') p++;
	}
	if (*p && *p != '/') return E_URL;
	*path = *p ? p : "/";
	for (; *p; p++) if ((unsigned char)*p <= ' ') return E_URL;
	return E_OK;
}

int https_get(const char *url0, u64 range, HTTP_RESP *r, http_sink sink, void *ctx)
{
	char *url = xalloc(MAX_URL * 2);
	char *line = url + MAX_URL;
	char host[256], tmp[64];
	const char *path;
	int hop, err = E_REDIRECT, port, cut;

	if (!url) return E_MEM;
	cpy(url, MAX_URL, url0);
	for (hop = 0; hop < 6; hop++) {
		CONN *c = NULL;
		char *p;
		int chunked = 0, have_loc = 0;

		memset(r, 0, sizeof *r);
		if ((err = split_url(url, host, sizeof host, &port, &path)) != 0) break;
		if ((err = tls_open(host, port, &c, &r->tls_err)) != 0) break;

		br_sslio_write_all(&c->io, "GET ", 4);
		br_sslio_write_all(&c->io, path, strlen(path));
		br_sslio_write_all(&c->io, " HTTP/1.1\r\nHost: ", 17);
		br_sslio_write_all(&c->io, host, strlen(host));
#define HDRS "\r\nUser-Agent: GHReleases/1.0\r\nAccept: */*\r\nConnection: close\r\n"
		br_sslio_write_all(&c->io, HDRS, sizeof HDRS - 1);
		if (range) {
			/* wsprintf nie zna liczb 64-bitowych */
			char num[24];
			u64 v = range;
			int i = sizeof num;
			num[--i] = 0;
			do { num[--i] = (char)('0' + v % 10); v /= 10; } while (v);
			wsprintfA(tmp, "Range: bytes=%s-\r\n", num + i);
			br_sslio_write_all(&c->io, tmp, strlen(tmp));
		}
		br_sslio_write_all(&c->io, "\r\n", 2);
		br_sslio_flush(&c->io);

		err = read_line(c, r, line, MAX_URL, &cut);
		if (!err && (!starts_i(line, "HTTP/1.") || strlen(line) < 12)) err = E_PROTO;
		if (err) { tls_close(c); break; }
		r->status = (int)parse_u64(line + 9);
		while ((err = read_line(c, r, line, MAX_URL, &cut)) == 0 && line[0]) {
			if (starts_i(line, "content-length:")) {
				r->has_len = 1;
				r->len = parse_u64(line + 15);
			} else if (starts_i(line, "transfer-encoding:")) {
				for (p = line + 18; *p; p++) if (starts_i(p, "chunked")) chunked = 1;
			} else if (starts_i(line, "content-range:")) {
				for (p = line + 14; *p == ' '; p++);
				if (starts_i(p, "bytes ")) {
					r->has_range = 1;
					r->range_start = parse_u64(p + 6);
				}
			} else if (starts_i(line, "x-ratelimit-remaining:")) {
				for (p = line + 22; *p == ' '; p++);
				if (p[0] == '0' && !p[1]) r->rate_limited = 1;
			} else if (starts_i(line, "location:") && r->status >= 301 && r->status <= 308
				&& r->status != 304 && !have_loc) {
				for (p = line + 9; *p == ' '; p++);
				if (cut) { err = E_PROTO; break; }
				if (*p == '/' && p[1] != '/') {
					cpy(url, MAX_URL, "https://");
					cat(url, MAX_URL, host);
					if (port != 443) { wsprintfA(tmp, ":%d", port); cat(url, MAX_URL, tmp); }
					cat(url, MAX_URL, p);
				} else cpy(url, MAX_URL, p);
				for (p = url; *p && *p != '#'; p++);
				*p = 0;
				have_loc = 1;
			}
		}
		r->rate_limited = r->rate_limited && (r->status == 403 || r->status == 429);
		if (!err && !have_loc) {
			if (chunked) r->has_len = 0;
			err = body(c, r, chunked, sink, ctx);
			tls_close(c);
			break;
		}
		tls_close(c);
		if (err) break;
		err = E_REDIRECT;
	}
	xfree(url);
	return err;
}
