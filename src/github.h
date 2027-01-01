#ifndef GITHUB_H
#define GITHUB_H
#include "https.h"

/* Napisy w ASSET/RELEASE sa w UTF-8 i wskazuja w bufor strony (PAGE.buf). */
typedef struct {
	char *name, *url, *digest;   /* digest: "sha256:..." albo NULL */
	u64 size;                    /* 0 = nieznany (archiwum zrodel) */
	DWORD downloads;
	int source;
} ASSET;

typedef struct {
	char *tag, *name, *date, *body;
	int prerelease;
	ASSET *assets;
	int nassets;
} RELEASE;

typedef struct PAGE {
	struct PAGE *next;
	char *buf;
	RELEASE *rel;
	int nrel;
	int more;            /* sa starsze wydania */
} PAGE;

typedef struct { char owner[64], repo[128], tag[256]; } REPO;

/* Blad do pokazania uzytkownikowi (strona kodowa systemu). */
typedef struct { char text[512]; } ERRMSG;

int parse_repo(const char *link, REPO *r);

/* page od 1; page 0 = tylko wydanie r->tag. NULL = blad opisany w em
   (pusty tekst przy anulowaniu). */
PAGE *load_page(const REPO *r, int page, ERRMSG *em);
void free_page(PAGE *p);

typedef struct {
	volatile DWORD got_kb, total_kb;  /* total 0 = nieznany */
	volatile LONG retry;              /* >0: trwa ponawianie */
	int verified;                     /* suma SHA-256 sprawdzona */
} PROGRESS;

/* 1 = gotowe. Zrywane polaczenia sa wznawiane. */
int download_asset(const ASSET *a, const char *path, PROGRESS *pr, ERRMSG *em);

#endif
