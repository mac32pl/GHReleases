#include "github.h"
#include "bearssl.h"

#define PER_PAGE 10
#define MAX_JSON (32 * 1024 * 1024)

/* ---------- adres repozytorium ---------- */

static int word(const char **pp, char *d, size_t cap)
{
	const char *p = *pp;
	size_t n = 0;
	for (; (*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9')
		|| *p == '-' || *p == '_' || *p == '.'; p++) {
		if (n + 1 >= cap) return 0;
		d[n++] = *p;
	}
	d[n] = 0;
	*pp = p;
	return n > 0;
}

int parse_repo(const char *s, REPO *r)
{
	size_t n;
	char *t;
	memset(r, 0, sizeof *r);
	while (*s && (unsigned char)*s <= ' ') s++;
	if (starts_i(s, "https://")) s += 8;
	else if (starts_i(s, "http://")) s += 7;
	else if (starts_i(s, "git@github.com:")) s += 15;
	if (starts_i(s, "www.")) s += 4;
	if (starts_i(s, "github.com/")) s += 11;
	if (!word(&s, r->owner, sizeof r->owner) || *s++ != '/') return 0;
	if (!word(&s, r->repo, sizeof r->repo)) return 0;
	if (*s && *s != '/' && *s != '?' && *s != '#' && (unsigned char)*s > ' ') return 0;
	n = strlen(r->repo);
	if (n > 4 && starts_i(r->repo + n - 4, ".git")) r->repo[n - 4] = 0;
	if (eq(r->repo, ".") || eq(r->repo, "..")) return 0;
	/* Inna strona, np. gitlab.com/a/b: nazwa uzytkownika nie ma kropek. */
	for (t = r->owner; *t; t++) if (*t == '.') return 0;
	if (starts_i(s, "/releases/tag/")) s += 14;
	else if (starts_i(s, "/releases/download/")) s += 19;
	else return 1;
	for (n = 0; (unsigned char)*s > ' ' && *s != '/' && *s != '?' && *s != '#'
		&& n + 1 < sizeof r->tag; s++) r->tag[n++] = *s;
	return 1;
}

/* ---------- JSON: jeden przebieg, napisy rozkodowane w miejscu ---------- */

typedef struct { char *p; int bad; } JS;

static void ws(JS *j) { while (*j->p == ' ' || *j->p == '\n' || *j->p == '\r' || *j->p == '\t') j->p++; }

static int js_open(JS *j, char c)
{
	ws(j);
	if (j->bad || *j->p != c) return 0;
	j->p++;
	return 1;
}

/* Czy jest kolejny element; zjada przecinek albo nawias zamykajacy. */
static int js_more(JS *j, char close, int *first)
{
	if (j->bad) return 0;
	ws(j);
	if (*j->p == close) { j->p++; return 0; }
	if (!*first) {
		if (*j->p != ',') { j->bad = 1; return 0; }
		j->p++;
		ws(j);
	}
	*first = 0;
	return 1;
}

static int hex4(const char *p)
{
	int v = 0, i;
	for (i = 0; i < 4; i++) {
		int c = p[i] | 32;
		if (c >= '0' && c <= '9') v = v << 4 | (c - '0');
		else if (c >= 'a' && c <= 'f') v = v << 4 | (c - 'a' + 10);
		else return -1;
	}
	return v;
}

static char *js_raw_str(JS *j)
{
	char *d, *s, *start;
	if (*j->p != '"') { j->bad = 1; return NULL; }
	start = d = s = j->p + 1;
	while (*s != '"') {
		long c;
		if (!*s) { j->bad = 1; return NULL; }
		if (*s != '\\') { *d++ = *s++; continue; }
		s++;
		switch (*s++) {
		case 'n': *d++ = '\n'; break;
		case 't': *d++ = '\t'; break;
		case 'r': *d++ = '\r'; break;
		case 'b': case 'f': *d++ = ' '; break;
		case '"': *d++ = '"'; break;
		case '\\': *d++ = '\\'; break;
		case '/': *d++ = '/'; break;
		case 'u':
			c = hex4(s);
			if (c < 0) { j->bad = 1; return NULL; }
			s += 4;
			if (c >= 0xD800 && c < 0xDC00 && s[0] == '\\' && s[1] == 'u') {
				int lo = hex4(s + 2);
				if (lo >= 0xDC00 && lo < 0xE000) {
					c = 0x10000 + ((c - 0xD800) << 10) + (lo - 0xDC00);
					s += 6;
				}
			}
			if (!c) c = ' ';
			if (c < 0x80) *d++ = (char)c;
			else {
				if (c < 0x800) *d++ = (char)(0xC0 | c >> 6);
				else {
					if (c < 0x10000) *d++ = (char)(0xE0 | c >> 12);
					else {
						*d++ = (char)(0xF0 | c >> 18);
						*d++ = (char)(0x80 | (c >> 12 & 63));
					}
					*d++ = (char)(0x80 | (c >> 6 & 63));
				}
				*d++ = (char)(0x80 | (c & 63));
			}
			break;
		default: j->bad = 1; return NULL;
		}
	}
	*d = 0;
	j->p = s + 1;
	return start;
}

static char *js_key(JS *j)
{
	char *k = js_raw_str(j);
	ws(j);
	if (!k || *j->p != ':') { j->bad = 1; return ""; }
	j->p++;
	ws(j);
	return k;
}

static void js_skip(JS *j)
{
	int depth = 0;
	ws(j);
	do {
		char c = *j->p;
		if (!c) { j->bad = 1; return; }
		if (c == '"') {
			for (j->p++; *j->p != '"'; j->p++) {
				if (*j->p == '\\') j->p++;
				if (!*j->p) { j->bad = 1; return; }
			}
			j->p++;
		} else if (c == '{' || c == '[') { depth++; j->p++; }
		else if (c == '}' || c == ']') { depth--; j->p++; }
		else if (c == ',' || c == ':' || c == ' ' || c == '\n' || c == '\r' || c == '\t') j->p++;
		else while (*j->p && *j->p != ',' && *j->p != '}' && *j->p != ']'
			&& (unsigned char)*j->p > ' ') j->p++;
	} while (depth > 0);
}

/* Napis albo NULL, gdy wartosc nie jest napisem. */
static char *js_str(JS *j)
{
	ws(j);
	if (*j->p == '"') return js_raw_str(j);
	js_skip(j);
	return NULL;
}

static u64 js_num(JS *j)
{
	u64 v;
	ws(j);
	v = parse_u64(j->p);
	js_skip(j);
	return v;
}

static int js_bool(JS *j)
{
	int v;
	ws(j);
	v = *j->p == 't';
	js_skip(j);
	return v;
}

static ASSET *new_asset(RELEASE *r)
{
	if (!(r->nassets & 15)) {
		ASSET *q = xrealloc(r->assets, (r->nassets + 16) * sizeof *q);
		if (!q) return NULL;
		r->assets = q;
	}
	return memset(&r->assets[r->nassets++], 0, sizeof(ASSET));
}

static int parse_asset(JS *j, RELEASE *r)
{
	int first = 1;
	ASSET *a = new_asset(r);
	if (!a || !js_open(j, '{')) return 0;
	while (js_more(j, '}', &first)) {
		char *k = js_key(j);
		if (eq(k, "name")) a->name = js_str(j);
		else if (eq(k, "browser_download_url")) a->url = js_str(j);
		else if (eq(k, "digest")) a->digest = js_str(j);
		else if (eq(k, "size")) a->size = js_num(j);
		else if (eq(k, "download_count")) a->downloads = (DWORD)js_num(j);
		else js_skip(j);
	}
	if (!a->name || !a->url) r->nassets--;
	return !j->bad;
}

static int parse_release(JS *j, PAGE *pg)
{
	int first = 1;
	RELEASE *r, *q = xrealloc(pg->rel, (pg->nrel + 1) * sizeof *q);
	if (!q) return 0;
	pg->rel = q;
	r = memset(&q[pg->nrel++], 0, sizeof *q);
	if (!js_open(j, '{')) return 0;
	while (js_more(j, '}', &first)) {
		char *k = js_key(j);
		if (eq(k, "tag_name")) r->tag = js_str(j);
		else if (eq(k, "name")) r->name = js_str(j);
		else if (eq(k, "published_at")) r->date = js_str(j);
		else if (eq(k, "body")) r->body = js_str(j);
		else if (eq(k, "prerelease")) r->prerelease = js_bool(j);
		else if (eq(k, "assets") && *j->p == '[') {
			int f2 = 1;
			j->p++;
			while (js_more(j, ']', &f2)) if (!parse_asset(j, r)) return 0;
		} else js_skip(j);
	}
	if (!r->tag) r->tag = "";
	return !j->bad;
}

/* GitHub dokleja archiwa zrodel tylko na stronie, w API ich nie ma na liscie. */
static int add_sources(RELEASE *r, const REPO *rp)
{
	static const char hx[] = "0123456789ABCDEF";
	int i;
	size_t cap = 256 + strlen(rp->owner) + strlen(rp->repo) + 3 * strlen(r->tag);
	for (i = 0; i < 2; i++) {
		const char *ext = i ? ".tar.gz" : ".zip", *t;
		char *u, *d, *n;
		ASSET *a = new_asset(r);
		if (!a) return 0;
		a->source = 1;
		u = a->url = xalloc(cap);
		n = a->name = xalloc(cap);
		if (!u || !n) return 0;
		cpy(u, cap, "https://github.com/");
		cat(u, cap, rp->owner);
		cat(u, cap, "/");
		cat(u, cap, rp->repo);
		cat(u, cap, "/archive/refs/tags/");
		for (d = u + strlen(u), t = r->tag; *t; t++) {
			unsigned char c = (unsigned char)*t;
			if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')
				|| c == '-' || c == '_' || c == '.' || c == '~' || c == '/') *d++ = c;
			else { *d++ = '%'; *d++ = hx[c >> 4]; *d++ = hx[c & 15]; }
		}
		*d = 0;
		cat(u, cap, ext);
		cpy(n, cap, rp->repo);
		cat(n, cap, "-");
		cat(n, cap, r->tag);
		cat(n, cap, ext);
	}
	return 1;
}

void free_page(PAGE *p)
{
	int i, k;
	if (!p) return;
	for (i = 0; i < p->nrel; i++) {
		RELEASE *r = &p->rel[i];
		for (k = 0; k < r->nassets; k++)
			if (r->assets[k].source) { xfree(r->assets[k].name); xfree(r->assets[k].url); }
		xfree(r->assets);
	}
	xfree(p->rel);
	xfree(p->buf);
	xfree(p);
}

/* ---------- komunikaty ---------- */

static void explain(ERRMSG *em, int err, const HTTP_RESP *r)
{
	SYSTEMTIME st;
	const char *m = "";
	char tmp[512];
	switch (err) {
	case E_CANCEL: em->text[0] = 0; return;
	case E_MEM: m = T("Za mało pamięci.", "Out of memory."); break;
	case E_URL: m = T("Nieprawidłowy adres.", "Invalid address."); break;
	case E_WINSOCK: m = T("Brak obsługi sieci TCP/IP w systemie.", "TCP/IP networking is not available."); break;
	case E_DNS: m = T("Nie znaleziono serwera. Sprawdź połączenie z internetem i DNS.",
		"Server not found. Check your internet connection and DNS."); break;
	case E_CONNECT: m = T("Nie można połączyć się z serwerem.", "Cannot connect to the server."); break;
	case E_TIMEOUT: m = T("Serwer nie odpowiada.", "The server is not responding."); break;
	case E_IO: m = T("Połączenie zostało przerwane.", "The connection was lost."); break;
	case E_PROTO: m = T("Niezrozumiała odpowiedź serwera.", "Unexpected server response."); break;
	case E_REDIRECT: m = T("Zbyt wiele przekierowań.", "Too many redirects."); break;
	case E_TLS:
		if (r->tls_err == BR_ERR_X509_EXPIRED) {
			GetLocalTime(&st);
			wsprintfA(tmp, T("Certyfikat serwera jest nieważny dla daty ustawionej w tym komputerze: "
				"%04d-%02d-%02d %02d:%02d. Ustaw poprawną datę i godzinę, a potem spróbuj ponownie.",
				"The server certificate is not valid for this computer's date: "
				"%04d-%02d-%02d %02d:%02d. Set the correct date and time, then try again."),
				st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute);
		} else if (r->tls_err == BR_ERR_X509_NOT_TRUSTED) {
			cpy(tmp, sizeof tmp, T("Nieznany wystawca certyfikatu serwera. Jeśli GitHub zmienił urząd "
				"certyfikacji, umieść aktualny plik cacert.pem obok programu i uruchom go ponownie.",
				"Unknown server certificate issuer. If GitHub has changed its certificate authority, "
				"put an up-to-date cacert.pem next to this program and restart it."));
		} else if (r->tls_err == BR_ERR_X509_BAD_SERVER_NAME) {
			cpy(tmp, sizeof tmp, T("Certyfikat został wystawiony dla innego serwera.",
				"The certificate was issued for a different server."));
		} else {
			wsprintfA(tmp, T("Błąd szyfrowanego połączenia (TLS, kod %d).",
				"Secure connection error (TLS, code %d)."), r->tls_err);
		}
		m = tmp;
		break;
	}
	cpy(em->text, sizeof em->text, m);
}

static void explain_status(ERRMSG *em, const HTTP_RESP *r, int listing)
{
	char tmp[128];
	const char *m;
	if (r->rate_limited || r->status == 429)
		m = T("GitHub chwilowo ogranicza liczbę zapytań z Twojego adresu (60 na godzinę). Spróbuj później.",
			"GitHub is rate-limiting your address (60 requests per hour). Try again later.");
	else if (r->status == 404 && listing)
		m = T("Nie znaleziono repozytorium lub wydania. Repozytoria prywatne nie są obsługiwane.",
			"Repository or release not found. Private repositories are not supported.");
	else {
		wsprintfA(tmp, T("Serwer zwrócił błąd HTTP %d.", "The server returned HTTP error %d."), r->status);
		m = tmp;
	}
	cpy(em->text, sizeof em->text, m);
}

/* ---------- lista wydan ---------- */

typedef struct { char *p; size_t n, cap; } MEMBUF;

static int mem_sink(void *ctx, const void *data, size_t len)
{
	MEMBUF *m = ctx;
	if (m->n + len + 1 > m->cap) {
		size_t c = (m->n + len) * 2 + 65536;
		char *q;
		if (c > MAX_JSON || !(q = xrealloc(m->p, c))) return 1;
		m->p = q;
		m->cap = c;
	}
	memcpy(m->p + m->n, data, len);
	m->n += len;
	m->p[m->n] = 0;
	return 0;
}

PAGE *load_page(const REPO *rp, int page, ERRMSG *em)
{
	char url[640], tail[64];
	MEMBUF m = { 0 };
	HTTP_RESP r;
	PAGE *pg;
	JS j;
	int i, err, ok = 1, first = 1;

	cpy(url, sizeof url, "https://api.github.com/repos/");
	cat(url, sizeof url, rp->owner);
	cat(url, sizeof url, "/");
	cat(url, sizeof url, rp->repo);
	cat(url, sizeof url, "/releases");
	if (page) {
		wsprintfA(tail, "?per_page=%d&page=%d", PER_PAGE, page);
		cat(url, sizeof url, tail);
	} else {
		cat(url, sizeof url, "/tags/");
		cat(url, sizeof url, rp->tag);
	}
	err = https_get(url, 0, &r, mem_sink, &m);
	if (err == E_SINK) err = E_MEM;
	if (err || r.status != 200 || !m.p) {
		if (err) explain(em, err, &r);
		else explain_status(em, &r, 1);
		xfree(m.p);
		return NULL;
	}
	pg = xalloc(sizeof *pg);
	if (!pg) { xfree(m.p); explain(em, E_MEM, &r); return NULL; }
	pg->buf = m.p;
	j.p = m.p;
	j.bad = 0;
	if (!page) ok = parse_release(&j, pg);
	else {
		ok = js_open(&j, '[');
		while (ok && js_more(&j, ']', &first)) ok = parse_release(&j, pg);
	}
	if (!ok || j.bad) {
		free_page(pg);
		explain(em, E_PROTO, &r);
		return NULL;
	}
	for (i = 0; ok && i < pg->nrel; i++) ok = add_sources(&pg->rel[i], rp);
	if (!ok) { free_page(pg); explain(em, E_MEM, &r); return NULL; }
	pg->more = !page || pg->nrel == PER_PAGE;
	return pg;
}

/* ---------- pobieranie ---------- */

typedef struct {
	HANDLE f;
	HTTP_RESP r;
	PROGRESS *pr;
	u64 got, size;
	br_sha256_context h;
	int started;         /* ta odpowiedz zostala juz sprawdzona */
	int disk_error, bad_range;
} DL;

static int dl_sink(void *ctx, const void *data, size_t len)
{
	DL *d = ctx;
	DWORD w = 0;
	if (d->r.status != 200 && d->r.status != 206) return 0;   /* tresc strony bledu */
	if (!d->started) {
		d->started = 1;
		if (d->r.status == 200 && d->got) {
			/* Serwer nie umie wznawiac: od poczatku. */
			SetFilePointer(d->f, 0, NULL, FILE_BEGIN);
			SetEndOfFile(d->f);
			d->got = 0;
			br_sha256_init(&d->h);
		} else if (d->r.status == 206 && (!d->r.has_range || d->r.range_start != d->got)) {
			d->bad_range = 1;
			return 1;
		}
		if (d->r.has_len) d->pr->total_kb = (DWORD)((d->got + d->r.len + 1023) >> 10);
		d->pr->retry = 0;
	}
	if (!WriteFile(d->f, data, (DWORD)len, &w, NULL) || w != len) { d->disk_error = 1; return 1; }
	br_sha256_update(&d->h, data, len);
	d->got += len;
	d->pr->got_kb = (DWORD)(d->got >> 10);
	return 0;
}

int download_asset(const ASSET *a, const char *path, PROGRESS *pr, ERRMSG *em)
{
	char part[MAX_PATH + 16];
	DL *d = xalloc(sizeof *d);
	int fails = 0, err, ok = 0;

	em->text[0] = 0;
	pr->got_kb = 0;
	pr->total_kb = (DWORD)((a->size + 1023) >> 10);
	pr->retry = 0;
	pr->verified = 0;
	if (!d) { cpy(em->text, sizeof em->text, T("Za mało pamięci.", "Out of memory.")); return 0; }
	cpy(part, sizeof part, path);
	cat(part, sizeof part, ".ghpart");
	d->pr = pr;
	d->f = CreateFileA(part, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
	if (d->f == INVALID_HANDLE_VALUE) {
		cpy(em->text, sizeof em->text, T("Nie można utworzyć pliku w wybranym folderze.",
			"Cannot create a file in the selected folder."));
		xfree(d);
		return 0;
	}
	br_sha256_init(&d->h);
	for (;;) {
		u64 before = d->got;
		int i, retry;
		d->started = 0;
		err = https_get(a->url, d->got, &d->r, dl_sink, d);
		if (!err && (d->r.status == 200 || d->r.status == 206)) {
			/* pusty plik: sink nie byl wolany */
			if (!a->size || d->got == a->size) { ok = 1; break; }
			err = E_IO;
		}
		if (d->disk_error) {
			cpy(em->text, sizeof em->text, T("Błąd zapisu. Sprawdź, czy na dysku jest wolne miejsce "
				"(FAT32 mieści pliki do 4 GB, FAT16 do 2 GB).",
				"Write error. Check free disk space (FAT32 holds files up to 4 GB, FAT16 up to 2 GB)."));
			break;
		}
		if (err) retry = err == E_IO || err == E_TIMEOUT || err == E_CONNECT || err == E_DNS
			|| d->bad_range || (err == E_TLS && d->r.tls_err < BR_ERR_X509_OK);
		else retry = d->r.status >= 500 || d->r.status == 416;
		if (d->bad_range || (!err && d->r.status == 416)) {
			SetFilePointer(d->f, 0, NULL, FILE_BEGIN);
			SetEndOfFile(d->f);
			d->got = before = 0;
			br_sha256_init(&d->h);
			d->bad_range = 0;
			if (err) err = E_PROTO;
			fails++;
		} else if (d->got > before) fails = 0;
		else fails++;
		if (!retry || fails > 5 || g_cancel) {
			if (g_cancel) err = E_CANCEL;
			if (err) explain(em, err, &d->r);
			else explain_status(em, &d->r, 0);
			break;
		}
		pr->retry = fails + 1;
		for (i = 0; i < 15 && !g_cancel; i++) Sleep(200);
	}
	if (ok && a->digest && starts_i(a->digest, "sha256:") && strlen(a->digest) == 71) {
		unsigned char out[32];
		char hx[65];
		int i;
		br_sha256_out(&d->h, out);
		for (i = 0; i < 32; i++) wsprintfA(hx + 2 * i, "%02x", out[i]);
		if (starts_i(a->digest + 7, hx)) pr->verified = 1;
		else {
			ok = 0;
			cpy(em->text, sizeof em->text, T("Suma kontrolna SHA-256 się nie zgadza. Plik jest uszkodzony "
				"i został usunięty.", "SHA-256 checksum mismatch. The damaged file has been deleted."));
		}
	}
	if (!CloseHandle(d->f)) ok = 0;
	xfree(d);
	if (ok) {
		DeleteFileA(path);   /* zgoda na nadpisanie padla w oknie zapisu */
		if (!MoveFileA(part, path)) {
			ok = 0;
			wsprintfA(em->text, T("Nie można zastąpić pliku docelowego. Pobrane dane są w pliku:\n%.300s",
				"Cannot replace the target file. The downloaded data is in:\n%.300s"), part);
			return 0;
		}
	}
	if (!ok) DeleteFileA(part);
	return ok;
}
