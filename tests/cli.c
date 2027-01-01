/* Konsolowe testy warstwy sieciowej (tez bez CRT, zeby dzialaly na 486).
   cli get URL | cli list LINK [strona] | cli dl LINK nr_pliku SCIEZKA | cli parse LINK |
   cli dlurl URL SCIEZKA ROZMIAR sha256:SUMA */
#include <stdarg.h>
#include "github.h"

static int count(void *ctx, const void *d, size_t n) { (void)d; *(u64 *)ctx += n; return 0; }

static void out(const char *f, ...)
{
	char b[1100];
	DWORD n;
	va_list ap;
	va_start(ap, f);
	n = wvsprintfA(b, f, ap);
	va_end(ap);
	WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), b, n, &n, NULL);
}

static int run(int argc, char **argv)
{
	REPO r;
	ERRMSG em = { "" };
	PAGE *p;
	int i, k;
	if (argc < 3) return 2;
	if (eq(argv[1], "get")) {
		HTTP_RESP h;
		u64 n = 0;
		DWORD t = GetTickCount();
		int e = https_get(argv[2], 0, &h, count, &n);
		out("err=%d tls=%d status=%d bytes=%lu ms=%lu\n", e, h.tls_err, h.status, (unsigned long)n,
			GetTickCount() - t);
		return e;
	}
	if (eq(argv[1], "dlurl") && argc > 5) {
		PROGRESS pr;
		ASSET a = { "x", argv[2], argv[5], parse_u64(argv[4]) };
		i = download_asset(&a, argv[3], &pr, &em);
		out("ok=%d verified=%d %s\n", i, pr.verified, em.text);
		return !i;
	}
	if (!parse_repo(argv[2], &r)) { out("parse: INVALID\n"); return 1; }
	if (eq(argv[1], "parse")) { out("%s|%s|%s\n", r.owner, r.repo, r.tag); return 0; }
	p = load_page(&r, r.tag[0] ? 0 : argc > 3 && eq(argv[1], "list") ? (int)parse_u64(argv[3]) : 1, &em);
	if (!p) { out("ERR %s\n", em.text); return 1; }
	if (eq(argv[1], "list")) {
		for (i = 0; i < p->nrel; i++) {
			out("[%s] %s %s body=%d\n", p->rel[i].tag, p->rel[i].date,
				p->rel[i].prerelease ? "pre" : "", p->rel[i].body ? (int)strlen(p->rel[i].body) : -1);
			for (k = 0; k < p->rel[i].nassets; k++) if (k < 2 || k >= p->rel[i].nassets - 2)
				out("   %d %s %lu %.20s\n", k, p->rel[i].assets[k].name,
					(unsigned long)p->rel[i].assets[k].size,
					p->rel[i].assets[k].digest ? p->rel[i].assets[k].digest : "-");
		}
		out("releases=%d more=%d\n", p->nrel, p->more);
	} else {
		PROGRESS pr;
		ASSET *a = &p->rel[0].assets[(int)parse_u64(argv[3])];
		i = download_asset(a, argv[4], &pr, &em);
		out("ok=%d verified=%d %s -> %s %s\n", i, pr.verified, a->name, argv[4], em.text);
	}
	free_page(p);
	return 0;
}

int app_main(HINSTANCE inst, const char *args, int show)
{
	static char b[2048];
	char *v[8] = { "cli" }, *p = b;
	int n = 1;
	(void)inst; (void)show;
	cpy(b, sizeof b, args);
	while (n < 8) {
		while (*p == 0x20) p++;
		if (!*p) break;
		v[n++] = p;
		while (*p && *p != 0x20) p++;
		if (*p) *p++ = 0;
	}
	return run(n, v);
}
