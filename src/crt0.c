/* Minimalne srodowisko zamiast CRT: program nie potrzebuje msvcrt.dll,
   ktorej nie ma w pierwszych wydaniach Windows 95. */
#include <windows.h>

int app_main(HINSTANCE inst, const char *args, int show);

void *memcpy(void *d, const void *s, size_t n)
{
	void *r = d;
	size_t dw = n >> 2;
	__asm__ volatile ("cld; rep movsl; movl %3, %%ecx; rep movsb"
		: "+D"(d), "+S"(s), "+c"(dw) : "r"(n & 3) : "memory", "cc");
	return r;
}

void *memmove(void *d, const void *s, size_t n)
{
	unsigned char *a = d;
	const unsigned char *b = s;
	if (a <= b || a >= b + n) return memcpy(d, s, n);
	while (n--) a[n] = b[n];
	return d;
}

void *memset(void *d, int c, size_t n)
{
	void *r = d;
	__asm__ volatile ("cld; rep stosb" : "+D"(d), "+c"(n) : "a"(c) : "memory", "cc");
	return r;
}

int memcmp(const void *a, const void *b, size_t n)
{
	const unsigned char *x = a, *y = b;
	for (; n; n--, x++, y++) if (*x != *y) return *x - *y;
	return 0;
}

size_t strlen(const char *s)
{
	const char *p = s;
	while (*p) p++;
	return p - s;
}

void WINAPI start(void)
{
	STARTUPINFOA si;
	const char *c = GetCommandLineA();
	if (*c == '"') { for (c++; *c && *c != '"'; c++); if (*c) c++; }
	else while (*c > ' ') c++;
	while (*c && *c <= ' ') c++;
	si.dwFlags = 0;
	GetStartupInfoA(&si);
	ExitProcess(app_main(GetModuleHandleA(NULL), c,
		(si.dwFlags & STARTF_USESHOWWINDOW) ? si.wShowWindow : SW_SHOWDEFAULT));
}
