#include "util.h"

void *xalloc(size_t n) { return HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, n); }
void *xrealloc(void *p, size_t n)
{
	return p ? HeapReAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, p, n) : xalloc(n);
}
void xfree(void *p) { if (p) HeapFree(GetProcessHeap(), 0, p); }

static int low(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }

int starts_i(const char *s, const char *p)
{
	for (; *p; s++, p++) if (low(*s) != low(*p)) return 0;
	return 1;
}

int eq(const char *a, const char *b)
{
	while (*a && *a == *b) a++, b++;
	return *a == *b;
}

void cpy(char *d, size_t cap, const char *s)
{
	if (!cap) return;
	while (--cap && *s) *d++ = *s++;
	*d = 0;
}

void cat(char *d, size_t cap, const char *s)
{
	while (cap && *d) d++, cap--;
	cpy(d, cap, s);
}

u64 parse_u64(const char *s)
{
	u64 v = 0;
	while (*s == ' ') s++;
	while (*s >= '0' && *s <= '9') v = v * 10 + (*s++ - '0');
	return v;
}

void fmt_size(char *d, size_t cap, u64 n)
{
	static const char *const unit[] = { "KB", "MB", "GB" };
	char b[40];
	DWORD t;
	int u = 0;
	if (n < 1024) {
		wsprintfA(b, "%lu B", (DWORD)n);
	} else {
		while (n >= 1024 * 1024 && u < 2) n >>= 10, u++;
		t = (DWORD)(n * 10 / 1024);
		wsprintfA(b, "%lu.%lu %s", t / 10, t % 10, unit[u]);
	}
	cpy(d, cap, b);
}

static unsigned long u8_next(const unsigned char **pp)
{
	const unsigned char *p = *pp;
	unsigned long c = *p++;
	int n = 0;
	if (c >= 0xF0 && c < 0xF8) { c &= 7; n = 3; }
	else if (c >= 0xE0 && c < 0xF0) { c &= 15; n = 2; }
	else if (c >= 0xC0 && c < 0xE0) { c &= 31; n = 1; }
	else if (c >= 0x80) c = '?';
	for (; n; n--) {
		if ((*p & 0xC0) != 0x80) { c = '?'; break; }
		c = c << 6 | (*p++ & 0x3F);
	}
	*pp = p;
	return c;
}

void u8_to_ansi(char *d, size_t cap, const char *s, int crlf)
{
	const unsigned char *p = (const unsigned char *)s;
	size_t o = 0;
	while (*p) {
		unsigned long c = u8_next(&p);
		char b[8];
		int n, i;
		if (c == '\r' && crlf) continue;
		if (c == '\n' && crlf) { b[0] = '\r'; b[1] = '\n'; n = 2; }
		else if (c < 0x80) { b[0] = (char)c; n = 1; }
		else {
			WCHAR w = c > 0xFFFF ? '?' : (WCHAR)c;
			if (c == 0xFE0F || c == 0x200D || c == 0xFEFF) continue;
			n = WideCharToMultiByte(CP_ACP, 0, &w, 1, b, sizeof b, NULL, NULL);
			if (n <= 0) { b[0] = '?'; n = 1; }
		}
		if (o + n >= cap) break;
		for (i = 0; i < n; i++) d[o++] = b[i];
	}
	d[o] = 0;
}

const char *T(const char *pl, const char *en)
{
	static char buf[16][512];
	static LONG next;
	static int polish = -1;
	char *b;
	if (polish < 0) polish = PRIMARYLANGID(GetUserDefaultLangID()) == LANG_POLISH;
	if (!polish) return en;
	b = buf[InterlockedIncrement(&next) & 15];
	u8_to_ansi(b, sizeof buf[0], pl, 0);
	return b;
}
