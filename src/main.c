/* GHReleases - pobieranie plikow z GitHub Releases na Windows 95-XP. */
#include <windows.h>
#include <commctrl.h>
#include <commdlg.h>
#include "github.h"

enum { ID_READ = IDOK, ID_CANCEL = IDCANCEL, ID_URL = 100, ID_LBL, ID_RELS, ID_MORE, ID_FILES,
       ID_NOTES, ID_BAR, ID_STAT, ID_GET };
#define WM_JOBDONE (WM_USER + 100)

static HINSTANCE inst;
static HWND wnd, h_url, h_lbl, h_read, h_rels, h_more, h_files, h_notes, h_bar, h_stat, h_get, h_cancel;

static REPO repo;
static PAGE *pages;
static int npage;            /* ostatnio wczytana strona; 0 = tylko wskazany tag */

static struct {
	int kind;            /* 0 = wolny, 1 = lista, 2 = plik */
	int append, page;
	REPO repo;
	PAGE *result;
	ASSET asset;
	char path[MAX_PATH];
	PROGRESS pr;
	ERRMSG em;
	int ok;
} job;
static int closing;
static DWORD sp_tick, sp_kb, sp_rate;

static void status(const char *s) { SetWindowTextA(h_stat, s); }

static DWORD WINAPI worker(void *arg)
{
	(void)arg;
	if (job.kind == 1) {
		job.result = load_page(&job.repo, job.page, &job.em);
		job.ok = job.result != NULL;
	} else {
		job.ok = download_asset(&job.asset, job.path, &job.pr, &job.em);
	}
	PostMessageA(wnd, WM_JOBDONE, 0, 0);
	return 0;
}

static RELEASE *cur_release(void)
{
	int i = (int)SendMessageA(h_rels, LB_GETCURSEL, 0, 0);
	PAGE *p;
	if (i < 0) return NULL;
	for (p = pages; p; p = p->next) {
		if (i < p->nrel) return &p->rel[i];
		i -= p->nrel;
	}
	return NULL;
}

static ASSET *cur_asset(void)
{
	RELEASE *r = cur_release();
	int i = (int)SendMessageA(h_files, LVM_GETNEXTITEM, (WPARAM)-1, LVNI_SELECTED);
	return r && i >= 0 && i < r->nassets ? &r->assets[i] : NULL;
}

static void update_ui(void)
{
	int busy = job.kind != 0;
	PAGE *p = pages;
	HWND f = GetFocus();
	while (p && p->next) p = p->next;
	EnableWindow(h_url, !busy);
	EnableWindow(h_read, !busy);
	EnableWindow(h_rels, !busy);
	EnableWindow(h_files, !busy);
	EnableWindow(h_more, !busy && p && p->more);
	EnableWindow(h_get, !busy && cur_asset());
	EnableWindow(h_cancel, busy);
	SetWindowTextA(h_more, pages && !npage ? T("Wszystkie wydania", "All releases")
		: T("Starsze wydania", "Older releases"));
	if (busy && f && !IsWindowEnabled(f)) SetFocus(h_cancel);
}

static void start_job(int kind)
{
	DWORD tid;   /* Win9x wymaga wskaznika */
	HANDLE t;
	job.kind = kind;
	job.result = NULL;
	job.ok = 0;
	job.em.text[0] = 0;
	g_cancel = 0;
	sp_tick = GetTickCount();
	sp_kb = sp_rate = 0;
	job.pr.got_kb = job.pr.total_kb = 0;
	job.pr.retry = 0;
	SendMessageA(h_bar, PBM_SETPOS, 0, 0);
	update_ui();
	t = CreateThread(NULL, 0, worker, NULL, 0, &tid);
	if (!t) {
		job.kind = 0;
		update_ui();
		status(T("Za mało pamięci.", "Out of memory."));
		return;
	}
	CloseHandle(t);
	SetTimer(wnd, 1, 300, NULL);
}

static void show_release(void)
{
	RELEASE *r = cur_release();
	int i;
	char *b;
	SendMessageA(h_files, LVM_DELETEALLITEMS, 0, 0);
	if (!r) { SetWindowTextA(h_notes, ""); update_ui(); return; }
	for (i = 0; i < r->nassets; i++) {
		ASSET *a = &r->assets[i];
		LVITEMA it;
		char t[300];
		memset(&it, 0, sizeof it);
		u8_to_ansi(t, sizeof t, a->name, 0);
		it.mask = LVIF_TEXT;
		it.iItem = i;
		it.pszText = t;
		SendMessageA(h_files, LVM_INSERTITEMA, 0, (LPARAM)&it);
		it.iSubItem = 1;
		if (a->source) cpy(t, sizeof t, T("źródła", "source"));
		else fmt_size(t, sizeof t, a->size);
		SendMessageA(h_files, LVM_SETITEMTEXTA, i, (LPARAM)&it);
		if (!a->source) {
			it.iSubItem = 2;
			wsprintfA(t, "%lu", a->downloads);
			SendMessageA(h_files, LVM_SETITEMTEXTA, i, (LPARAM)&it);
		}
	}
	if (r->nassets) {
		/* Stary comctl32 nie zaznaczy pliku spacja, gdy zaden nie ma fokusu. */
		LVITEMA it;
		memset(&it, 0, sizeof it);
		it.stateMask = it.state = LVIS_SELECTED | LVIS_FOCUSED;
		SendMessageA(h_files, LVM_SETITEMSTATE, 0, (LPARAM)&it);
	}
	/* Pole EDIT na Win9x miesci najwyzej 64 KB. */
	b = xalloc(30000);
	if (b) {
		u8_to_ansi(b, 30000, r->body && *r->body ? r->body : "", 1);
		SetWindowTextA(h_notes, *b ? b : T("(brak opisu)", "(no description)"));
		xfree(b);
	}
	update_ui();
}

static void add_page(PAGE *pg)
{
	int i;
	PAGE **pp = &pages;
	for (i = 0; i < pg->nrel; i++) {
		RELEASE *r = &pg->rel[i];
		char t[300], u[260];
		u8_to_ansi(t, 120, r->tag, 0);
		if (r->date) {
			cat(t, sizeof t, "  (");
			cpy(u, 11, r->date);
			cat(t, sizeof t, u);
			cat(t, sizeof t, ")");
		}
		if (r->prerelease) cat(t, sizeof t, " beta");
		if (r->name && *r->name && !eq(r->name, r->tag)) {
			cat(t, sizeof t, "  ");
			u8_to_ansi(u, 120, r->name, 0);
			cat(t, sizeof t, u);
		}
		SendMessageA(h_rels, LB_ADDSTRING, 0, (LPARAM)t);
	}
	SendMessageA(h_rels, LB_SETHORIZONTALEXTENT, 420, 0);
	while (*pp) pp = &(*pp)->next;
	*pp = pg;
}

static void clear_list(void)
{
	while (pages) { PAGE *n = pages->next; free_page(pages); pages = n; }
	SendMessageA(h_rels, LB_RESETCONTENT, 0, 0);
	show_release();
}

static void on_read(void)
{
	char u[1024];
	GetWindowTextA(h_url, u, sizeof u);
	if (!parse_repo(u, &job.repo)) {
		MessageBoxA(wnd, T("Wklej link do repozytorium, np. https://github.com/uzytkownik/projekt",
			"Paste a repository link, e.g. https://github.com/user/project"), "GHReleases", MB_ICONINFORMATION);
		SetFocus(h_url);
		return;
	}
	job.append = 0;
	job.page = job.repo.tag[0] ? 0 : 1;
	status(T("Łączenie z GitHubem...", "Connecting to GitHub..."));
	start_job(1);
}

static void on_more(void)
{
	job.repo = repo;
	job.append = npage > 0;
	job.page = npage + 1;
	status(T("Wczytywanie wydań...", "Loading releases..."));
	start_job(1);
}

static void on_get(void)
{
	static char dir[MAX_PATH];
	ASSET *a = cur_asset();
	OPENFILENAMEA of;
	char *p, *b = job.path;
	if (!a) return;
	u8_to_ansi(job.path, 200, a->name, 0);
	for (p = b; *p; p++)
		if ((unsigned char)*p < 32 || *p == '/' || *p == '\\' || *p == ':' || *p == '*' || *p == '?'
			|| *p == '"' || *p == '<' || *p == '>' || *p == '|') *p = '_';
	memset(&of, 0, sizeof of);
	of.lStructSize = 76;     /* rozmiar z Win95; wieksze struktury Win9x odrzuca */
	of.hwndOwner = wnd;
	of.hInstance = inst;
	of.lpstrFilter = "*.*\0*.*\0";
	of.lpstrFile = job.path;
	of.nMaxFile = MAX_PATH - 10;
	of.lpstrInitialDir = dir[0] ? dir : NULL;
	of.Flags = OFN_OVERWRITEPROMPT | OFN_HIDEREADONLY | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_EXPLORER;
	if (!GetSaveFileNameA(&of)) return;
	cpy(dir, sizeof dir, job.path);
	for (b = p = dir; *p; p++) if (*p == '\\') b = p + 1;
	*b = 0;
	job.asset = *a;
	status(T("Łączenie...", "Connecting..."));
	start_job(2);
}

static void on_timer(void)
{
	char a[32], b[32], c[32], t[200];
	DWORD got = job.pr.got_kb, tot = job.pr.total_kb, now = GetTickCount();
	if (job.kind != 2 || g_cancel) return;
	if (job.pr.retry) {
		status(T("Połączenie przerwane, ponawiam...", "Connection lost, retrying..."));
		return;
	}
	if (!got) return;
	if (now - sp_tick >= 2000) {
		sp_rate = got > sp_kb ? (DWORD)((u64)(got - sp_kb) * 1000 / (now - sp_tick)) : 0;
		sp_kb = got;
		sp_tick = now;
	}
	fmt_size(a, sizeof a, (u64)got << 10);
	fmt_size(b, sizeof b, (u64)tot << 10);
	fmt_size(c, sizeof c, (u64)sp_rate << 10);
	if (tot) {
		SendMessageA(h_bar, PBM_SETPOS, (WPARAM)((u64)got * 1000 / tot), 0);
		wsprintfA(t, T("Pobrano %s z %s", "Downloaded %s of %s"), a, b);
	} else wsprintfA(t, T("Pobrano %s", "Downloaded %s"), a);
	if (sp_rate) { cat(t, sizeof t, "  -  "); cat(t, sizeof t, c); cat(t, sizeof t, "/s"); }
	status(t);
}

static void on_done(void)
{
	int kind = job.kind;
	KillTimer(wnd, 1);
	job.kind = 0;
	if (closing) { DestroyWindow(wnd); return; }
	if (!job.ok) {
		SendMessageA(h_bar, PBM_SETPOS, 0, 0);
		update_ui();
		if (!job.em.text[0]) { status(T("Anulowano.", "Cancelled.")); return; }
		status(T("Nie udało się.", "Failed."));
		MessageBoxA(wnd, job.em.text, "GHReleases", MB_ICONWARNING);
		return;
	}
	if (kind == 1) {
		int old;
		if (!job.append) clear_list();
		old = (int)SendMessageA(h_rels, LB_GETCOUNT, 0, 0);
		repo = job.repo;
		npage = job.page;
		add_page(job.result);
		if (job.result->nrel) SendMessageA(h_rels, LB_SETCURSEL, old, 0);
		show_release();
		if (!pages->nrel) status(T("To repozytorium nie ma żadnych wydań.", "This repository has no releases."));
		else status(T("Wybierz wydanie i plik, potem kliknij Pobierz.", "Select a release and a file, then click Download."));
		if (pages->nrel) SetFocus(h_rels);
	} else {
		char t[MAX_PATH + 100];
		SendMessageA(h_bar, PBM_SETPOS, 1000, 0);
		update_ui();
		cpy(t, sizeof t, job.pr.verified ? T("Gotowe, SHA-256 zgodne: ", "Done, SHA-256 verified: ")
			: T("Gotowe: ", "Done: "));
		cat(t, sizeof t, job.path);
		status(t);
		SetFocus(h_files);
		MessageBeep(MB_OK);
	}
}

static void layout(int w, int h)
{
	int m = 8, bh = 23, bw = 110, lw = (w - 3 * m) * 2 / 5;
	int top = m + 16 + bh + m, bot = h - m - bh - m, rx = m + lw + m, rw = w - rx - m;
	int fh = (bot - top - m) / 2;
	MoveWindow(h_lbl, m, m, w - 2 * m, 15, TRUE);
	MoveWindow(h_url, m, m + 16, w - 3 * m - bw, bh, TRUE);
	MoveWindow(h_read, w - m - bw, m + 16, bw, bh, TRUE);
	MoveWindow(h_rels, m, top, lw, bot - top - bh - 4, TRUE);
	MoveWindow(h_more, m, bot - bh, lw, bh, TRUE);
	MoveWindow(h_files, rx, top, rw, fh, TRUE);
	MoveWindow(h_notes, rx, top + fh + m, rw, bot - top - fh - m, TRUE);
	MoveWindow(h_stat, m, bot + m - 1, w - 4 * m - 2 * bw, 13, TRUE);
	MoveWindow(h_bar, m, bot + m + 13, w - 4 * m - 2 * bw, 11, TRUE);
	MoveWindow(h_get, w - 2 * m - 2 * bw, bot + m, bw, bh, TRUE);
	MoveWindow(h_cancel, w - m - bw, bot + m, bw, bh, TRUE);
	rw -= GetSystemMetrics(SM_CXVSCROLL) + 6;
	SendMessageA(h_files, LVM_SETCOLUMNWIDTH, 0, rw - 130);
	SendMessageA(h_files, LVM_SETCOLUMNWIDTH, 1, 65);
	SendMessageA(h_files, LVM_SETCOLUMNWIDTH, 2, 65);
}

static HWND mk(const char *cls, const char *text, DWORD style, DWORD ex, int id)
{
	HWND h = CreateWindowExA(ex, cls, text, WS_CHILD | WS_VISIBLE | style, 0, 0, 10, 10, wnd,
		(HMENU)(INT_PTR)id, inst, NULL);
	SendMessageA(h, WM_SETFONT, (WPARAM)GetStockObject(DEFAULT_GUI_FONT), 0);
	return h;
}

static void create(void)
{
	static const char *const pl[] = { "Plik", "Rozmiar", "Pobrań" };
	static const char *const en[] = { "File", "Size", "Downloads" };
	int i;
	h_lbl = mk("STATIC", T("Link do repozytorium GitHub:", "GitHub repository link:"), SS_NOPREFIX, 0, ID_LBL);
	h_url = mk("EDIT", "", WS_TABSTOP | ES_AUTOHSCROLL, WS_EX_CLIENTEDGE, ID_URL);
	h_read = mk("BUTTON", T("Wczytaj", "Load"), WS_TABSTOP | BS_DEFPUSHBUTTON, 0, ID_READ);
	h_rels = mk("LISTBOX", "", WS_TABSTOP | WS_VSCROLL | WS_HSCROLL | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT,
		WS_EX_CLIENTEDGE, ID_RELS);
	h_more = mk("BUTTON", "", WS_TABSTOP, 0, ID_MORE);
	h_files = mk(WC_LISTVIEWA, "", WS_TABSTOP | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS
		| LVS_NOSORTHEADER, WS_EX_CLIENTEDGE, ID_FILES);
	SendMessageA(h_files, LVM_SETEXTENDEDLISTVIEWSTYLE, LVS_EX_FULLROWSELECT, LVS_EX_FULLROWSELECT);
	for (i = 0; i < 3; i++) {
		LVCOLUMNA c;
		memset(&c, 0, sizeof c);
		c.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_FMT | LVCF_SUBITEM;
		c.fmt = i ? LVCFMT_RIGHT : LVCFMT_LEFT;
		c.cx = 65;
		c.iSubItem = i;
		c.pszText = (char *)T(pl[i], en[i]);
		SendMessageA(h_files, LVM_INSERTCOLUMNA, i, (LPARAM)&c);
	}
	h_notes = mk("EDIT", "", WS_TABSTOP | WS_VSCROLL | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL,
		WS_EX_CLIENTEDGE, ID_NOTES);
	h_stat = mk("STATIC", "", SS_NOPREFIX | SS_LEFTNOWORDWRAP, 0, ID_STAT);
	h_bar = mk(PROGRESS_CLASSA, "", 0, 0, ID_BAR);
	SendMessageA(h_bar, PBM_SETRANGE, 0, MAKELPARAM(0, 1000));
	h_get = mk("BUTTON", T("Pobierz...", "Download..."), WS_TABSTOP, 0, ID_GET);
	h_cancel = mk("BUTTON", T("Anuluj", "Cancel"), WS_TABSTOP, 0, ID_CANCEL);
	update_ui();
	status(T("Wklej link i kliknij Wczytaj.", "Paste a link and click Load."));
}

static LRESULT CALLBACK wndproc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
	switch (msg) {
	case WM_CREATE:
		wnd = h;
		create();
		return 0;
	case WM_SIZE:
		if (wp != SIZE_MINIMIZED) layout(LOWORD(lp), HIWORD(lp));
		return 0;
	case WM_GETMINMAXINFO:
		((MINMAXINFO *)lp)->ptMinTrackSize.x = 520;
		((MINMAXINFO *)lp)->ptMinTrackSize.y = 340;
		return 0;
	case WM_TIMER:
		on_timer();
		return 0;
	case WM_JOBDONE:
		on_done();
		return 0;
	case WM_COMMAND:
		switch (LOWORD(wp)) {
		case ID_READ:
			if (job.kind) break;
			if (GetFocus() == h_files) on_get(); else on_read();
			break;
		case ID_MORE: if (!job.kind && pages) on_more(); break;
		case ID_GET: if (!job.kind) on_get(); break;
		case ID_CANCEL:
			if (job.kind) { g_cancel = 1; status(T("Anulowanie...", "Cancelling...")); }
			break;
		case ID_RELS: if (HIWORD(wp) == LBN_SELCHANGE) show_release(); break;
		}
		return 0;
	case WM_NOTIFY: {
		NMHDR *n = (NMHDR *)lp;
		if (n->idFrom == ID_FILES) {
			if (n->code == LVN_ITEMCHANGED) EnableWindow(h_get, !job.kind && cur_asset());
			else if (n->code == NM_DBLCLK && !job.kind) on_get();
		}
		return 0;
	}
	case WM_CLOSE:
		/* Pierwsze zamkniecie czeka na posprzatanie pliku, drugie konczy od razu. */
		if (job.kind && !closing) {
			closing = 1;
			g_cancel = 1;
			status(T("Zamykanie...", "Closing..."));
			return 0;
		}
		DestroyWindow(h);
		return 0;
	case WM_DESTROY:
		PostQuitMessage(0);
		return 0;
	}
	return DefWindowProcA(h, msg, wp, lp);
}

int app_main(HINSTANCE hi, const char *args, int show)
{
	WNDCLASSA wc;
	MSG m;
	HWND h;
	inst = hi;
	InitCommonControls();
	memset(&wc, 0, sizeof wc);
	wc.lpfnWndProc = wndproc;
	wc.hInstance = hi;
	wc.hIcon = LoadIconA(hi, MAKEINTRESOURCEA(1));
	wc.hCursor = LoadCursorA(NULL, (LPCSTR)IDC_ARROW);
	wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
	wc.lpszClassName = "GHReleases";
	if (!RegisterClassA(&wc)) return 1;
	h = CreateWindowExA(0, "GHReleases", "GHReleases", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
		CW_USEDEFAULT, CW_USEDEFAULT, 630, 430, NULL, NULL, hi, NULL);
	if (!h) return 1;
	ShowWindow(h, show);
	UpdateWindow(h);
	SetFocus(h_url);
	if (*args) {
		char u[1024], *p;
		cpy(u, sizeof u, *args == '"' ? args + 1 : args);
		for (p = u; *p; p++) if (*p == '"') *p = 0;
		SetWindowTextA(h_url, u);
		on_read();
	}
	while (GetMessageA(&m, NULL, 0, 0) > 0) {
		if (m.message == WM_MOUSEMOVE || m.message == WM_KEYDOWN) entropy_event((DWORD)m.lParam ^ m.time);
		if (IsDialogMessageA(h, &m)) continue;
		TranslateMessage(&m);
		DispatchMessageA(&m);
	}
	return 0;
}
