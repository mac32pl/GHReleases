#ifndef UTIL_H
#define UTIL_H
#include <windows.h>

typedef unsigned __int64 u64;

void *xalloc(size_t n);                 /* wyzerowana pamiec albo NULL */
void *xrealloc(void *p, size_t n);
void xfree(void *p);

int starts_i(const char *s, const char *prefix);   /* bez wielkosci liter */
int eq(const char *a, const char *b);
void cpy(char *d, size_t cap, const char *s);      /* zawsze konczy zerem */
void cat(char *d, size_t cap, const char *s);
u64 parse_u64(const char *s);
void fmt_size(char *d, size_t cap, u64 n);

/* UTF-8 -> strona kodowa systemu. Wlasny dekoder, bo Win95 nie zna CP_UTF8.
   crlf: zamienia \n na \r\n. */
void u8_to_ansi(char *d, size_t cap, const char *s, int crlf);

/* Tekst interfejsu: polski na polskim Windows, inaczej angielski. */
const char *T(const char *pl, const char *en);

#endif
