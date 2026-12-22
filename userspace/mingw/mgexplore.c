/* mgexplore.exe — Phase 9.11: a small file browser built with mingw-w64
 * against the real <commctrl.h>, using NovaOS's comctl32.dll:
 *   toolbar (bitmap strip from a resource, text labels, a check button),
 *   tree view of folders (filled lazily on TVN_ITEMEXPANDING),
 *   list view in report view (Name / Size / Type, image list, sorting by
 *   a column click, LVN_ITEMCHANGED), status bar with parts and a
 *   progress bar inside it.
 * At start it checks the controls through their messages; then every
 * user action is logged (tools/test-comctl.sh drives it). */
#include <windows.h>
#include <commctrl.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "mgexplore.h"

static HINSTANCE inst;
static HWND main_wnd, toolbar, tree, list, status, progress;
static HIMAGELIST icons;
static int checks, failed, itemchanged_count;
static int sort_col = -1, sort_dir = 1;
static BOOL details = TRUE;

static void log_line(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    fputs("mgexplore: ", stdout);
    vprintf(fmt, ap);
    putchar('\n');
    fflush(stdout);
    va_end(ap);
}

static void check(int ok, const char *what)
{
    checks++;
    if (!ok)
        failed++;
    log_line("%s: %s", ok ? "ok" : "FAILED", what);
}

/* ---------------------------------------------------------------- folders */

struct node { char path[MAX_PATH]; int loaded; };

struct entry { char name[MAX_PATH]; DWORD size; int dir; };
static struct entry *entries;
static int nentries;

static int is_dot(const char *n)
{
    return !strcmp(n, ".") || !strcmp(n, "..");
}

static void join(char *out, const char *dir, const char *name)
{
    size_t n = strlen(dir);
    snprintf(out, MAX_PATH, "%s%s%s", dir, n && dir[n - 1] == '\\' ? "" : "\\", name);
}

/* Inserts the subfolders of a tree item (on its first expansion). */
static int fill_folders(HTREEITEM item, struct node *nd)
{
    char pattern[MAX_PATH];
    WIN32_FIND_DATAA fd;
    int n = 0;
    join(pattern, nd->path, "*");
    HANDLE h = FindFirstFileA(pattern, &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || is_dot(fd.cFileName))
                continue;
            struct node *c = calloc(1, sizeof(*c));
            join(c->path, nd->path, fd.cFileName);
            TVINSERTSTRUCTA is;
            memset(&is, 0, sizeof(is));
            is.hParent = item;
            is.hInsertAfter = TVI_SORT;
            is.item.mask = TVIF_TEXT | TVIF_PARAM | TVIF_CHILDREN | TVIF_IMAGE | TVIF_SELECTEDIMAGE;
            is.item.pszText = fd.cFileName;
            is.item.lParam = (LPARAM)c;
            is.item.cChildren = 1;               /* not known yet: show a [+] */
            is.item.iImage = is.item.iSelectedImage = 0;
            TreeView_InsertItem(tree, &is);
            n++;
        } while (FindNextFileA(h, &fd));
        FindClose(h);
    }
    nd->loaded = 1;
    if (!n) {                                    /* no subfolders after all: drop the [+] */
        TVITEMA it;
        memset(&it, 0, sizeof(it));
        it.mask = TVIF_HANDLE | TVIF_CHILDREN;
        it.hItem = item;
        it.cChildren = 0;
        TreeView_SetItem(tree, &it);
    }
    return n;
}

static struct node *node_of(HTREEITEM item)
{
    TVITEMA it;
    memset(&it, 0, sizeof(it));
    it.mask = TVIF_HANDLE | TVIF_PARAM;
    it.hItem = item;
    return item && TreeView_GetItem(tree, &it) ? (struct node *)it.lParam : NULL;
}

static int CALLBACK compare(LPARAM a, LPARAM b, LPARAM col)
{
    const struct entry *x = &entries[a], *y = &entries[b];
    int r;
    if (x->dir != y->dir)
        return y->dir - x->dir;                  /* folders first */
    if (col == 1)
        r = x->size < y->size ? -1 : x->size > y->size;
    else
        r = _stricmp(x->name, y->name);
    return r * sort_dir;
}

/* Lists a folder in the list view; the progress bar follows the work. */
static int fill_list(const char *path)
{
    char pattern[MAX_PATH];
    WIN32_FIND_DATAA fd;
    SendMessageA(list, LVM_DELETEALLITEMS, 0, 0);
    free(entries);
    entries = NULL;
    nentries = 0;
    join(pattern, path, "*");
    HANDLE h = FindFirstFileA(pattern, &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (is_dot(fd.cFileName))
                continue;
            entries = realloc(entries, (size_t)(nentries + 1) * sizeof(*entries));
            struct entry *e = &entries[nentries++];
            snprintf(e->name, sizeof(e->name), "%s", fd.cFileName);
            e->size = fd.nFileSizeLow;
            e->dir = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        } while (FindNextFileA(h, &fd));
        FindClose(h);
    }
    SendMessageA(progress, PBM_SETRANGE32, 0, nentries ? nentries : 1);
    SendMessageA(progress, PBM_SETPOS, 0, 0);
    SendMessageA(progress, PBM_SETSTEP, 1, 0);
    for (int i = 0; i < nentries; i++) {
        LVITEMA it;
        memset(&it, 0, sizeof(it));
        it.mask = LVIF_TEXT | LVIF_PARAM | LVIF_IMAGE;
        it.iItem = i;
        it.pszText = entries[i].name;
        it.lParam = i;
        it.iImage = entries[i].dir ? 0 : 1;
        int at = ListView_InsertItem(list, &it);
        char size[32];
        if (entries[i].dir)
            size[0] = 0;
        else
            snprintf(size, sizeof(size), "%lu", (unsigned long)entries[i].size);
        ListView_SetItemText(list, at, 1, size);
        if (details)
            ListView_SetItemText(list, at, 2, entries[i].dir ? "Folder" : "File");
        SendMessageA(progress, PBM_STEPIT, 0, 0);
    }
    sort_col = -1;
    ListView_SortItems(list, compare, 0);
    char s[64];
    snprintf(s, sizeof(s), "%d objects", nentries);
    SendMessageA(status, SB_SETTEXTA, 0, (LPARAM)s);
    SendMessageA(status, SB_SETTEXTA, 1, (LPARAM)path);
    return nentries;
}

/* ---------------------------------------------------------------- layout */

static void layout(void)
{
    RECT c, tr;
    GetClientRect(main_wnd, &c);
    SendMessageA(toolbar, TB_AUTOSIZE, 0, 0);
    SendMessageA(status, WM_SIZE, 0, 0);
    GetWindowRect(toolbar, &tr);
    int top = tr.bottom - tr.top, bottom = c.bottom - 22;
    MoveWindow(tree, 0, top, 200, bottom - top, TRUE);
    MoveWindow(list, 202, top, c.right - 202, bottom - top, TRUE);
    int parts[3] = { 160, c.right - 170, -1 };
    SendMessageA(status, SB_SETPARTS, 3, (LPARAM)parts);
    RECT pr;
    SendMessageA(status, SB_GETRECT, 2, (LPARAM)&pr);
    MoveWindow(progress, pr.left + 4, pr.top + 4, pr.right - pr.left - 8, pr.bottom - pr.top - 7, TRUE);
}

static void set_details(BOOL on)
{
    details = on;
    if (on) {
        LVCOLUMNA col;
        memset(&col, 0, sizeof(col));
        col.mask = LVCF_TEXT | LVCF_WIDTH;
        col.cx = 100;
        col.pszText = "Type";
        ListView_InsertColumn(list, 2, &col);
        for (int i = 0; i < ListView_GetItemCount(list); i++) {
            LVITEMA it;
            memset(&it, 0, sizeof(it));
            it.mask = LVIF_PARAM;
            it.iItem = i;
            ListView_GetItem(list, &it);
            ListView_SetItemText(list, i, 2, entries[it.lParam].dir ? "Folder" : "File");
        }
    } else {
        ListView_DeleteColumn(list, 2);
    }
}

static void create_controls(HWND w)
{
    toolbar = CreateWindowExA(0, TOOLBARCLASSNAMEA, NULL, WS_CHILD | WS_VISIBLE | TBSTYLE_FLAT, 0, 0, 0, 0,
                              w, (HMENU)IDC_TOOLBAR, inst, NULL);
    SendMessageA(toolbar, TB_BUTTONSTRUCTSIZE, sizeof(TBBUTTON), 0);
    TBADDBITMAP ab = { inst, IDB_TOOLBAR };
    int first = (int)SendMessageA(toolbar, TB_ADDBITMAP, 4, (LPARAM)&ab);
    TBBUTTON b[6] = {
        { first + 0, ID_UP, TBSTATE_ENABLED, BTNS_BUTTON, {0}, 0, (INT_PTR)"Up" },
        { first + 1, ID_REFRESH, TBSTATE_ENABLED, BTNS_BUTTON, {0}, 0, (INT_PTR)"Refresh" },
        { 0, 0, TBSTATE_ENABLED, BTNS_SEP, {0}, 0, -1 },
        { first + 2, ID_DETAILS, TBSTATE_ENABLED | TBSTATE_CHECKED, BTNS_CHECK, {0}, 0, (INT_PTR)"Details" },
        { 0, 0, TBSTATE_ENABLED, BTNS_SEP, {0}, 0, -1 },
        { first + 3, ID_ABOUT, TBSTATE_ENABLED, BTNS_BUTTON, {0}, 0, (INT_PTR)"About" },
    };
    SendMessageA(toolbar, TB_ADDBUTTONSA, 6, (LPARAM)b);

    tree = CreateWindowExA(0, WC_TREEVIEWA, NULL, WS_CHILD | WS_VISIBLE | WS_TABSTOP | TVS_HASBUTTONS |
                           TVS_HASLINES | TVS_LINESATROOT | TVS_SHOWSELALWAYS, 0, 0, 10, 10, w,
                           (HMENU)IDC_TREE, inst, NULL);
    list = CreateWindowExA(0, WC_LISTVIEWA, NULL, WS_CHILD | WS_VISIBLE | WS_TABSTOP | LVS_REPORT |
                           LVS_SHOWSELALWAYS, 0, 0, 10, 10, w, (HMENU)IDC_LIST, inst, NULL);
    status = CreateStatusWindowA(WS_CHILD | WS_VISIBLE, "starting", w, IDC_STATUS);
    progress = CreateWindowExA(0, PROGRESS_CLASSA, NULL, WS_CHILD | WS_VISIBLE, 0, 0, 10, 10, status,
                               (HMENU)IDC_PROGRESS, inst, NULL);

    icons = ImageList_Create(16, 16, ILC_COLOR24 | ILC_MASK, 2, 2);
    HBITMAP bm = LoadBitmapA(inst, MAKEINTRESOURCEA(IDB_ICONS));
    ImageList_AddMasked(icons, bm, RGB(255, 0, 255));
    DeleteObject(bm);
    TreeView_SetImageList(tree, icons, TVSIL_NORMAL);
    ListView_SetImageList(list, icons, LVSIL_SMALL);

    static const char *const names[] = { "Name", "Size", "Type" };
    static const int widths[] = { 220, 90, 100 };
    for (int i = 0; i < 3; i++) {
        LVCOLUMNA col;
        memset(&col, 0, sizeof(col));
        col.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_FMT;
        col.fmt = i == 1 ? LVCFMT_RIGHT : LVCFMT_LEFT;
        col.cx = widths[i];
        col.pszText = (char *)names[i];
        ListView_InsertColumn(list, i, &col);
    }
}

/* ---------------------------------------------------------------- self test */

static HTREEITEM root_item;

static HTREEITEM find_child(HTREEITEM parent, const char *name)
{
    for (HTREEITEM c = TreeView_GetChild(tree, parent); c; c = TreeView_GetNextSibling(tree, c)) {
        char buf[MAX_PATH];
        TVITEMA it;
        memset(&it, 0, sizeof(it));
        it.mask = TVIF_HANDLE | TVIF_TEXT;
        it.hItem = c;
        it.pszText = buf;
        it.cchTextMax = sizeof(buf);
        if (TreeView_GetItem(tree, &it) && !_stricmp(buf, name))
            return c;
    }
    return NULL;
}

static int count_dir(const char *path)
{
    char pattern[MAX_PATH];
    WIN32_FIND_DATAA fd;
    int n = 0;
    join(pattern, path, "*");
    HANDLE h = FindFirstFileA(pattern, &fd);
    if (h == INVALID_HANDLE_VALUE)
        return 0;
    do
        n += !is_dot(fd.cFileName);
    while (FindNextFileA(h, &fd));
    FindClose(h);
    return n;
}

static void self_test(void)
{
    BITMAP bmi;
    HBITMAP bm = LoadBitmapA(inst, MAKEINTRESOURCEA(IDB_TOOLBAR));
    check(bm && GetObjectA(bm, sizeof(bmi), &bmi) && bmi.bmWidth == 64 && bmi.bmHeight == 16,
          "LoadBitmap: toolbar strip 64x16");
    DeleteObject(bm);
    int cx = 0, cy = 0;
    check(ImageList_GetImageCount(icons) == 2 && ImageList_GetIconSize(icons, &cx, &cy) && cx == 16,
          "image list: 2 icons of 16x16 (masked)");

    check(SendMessageA(toolbar, TB_BUTTONCOUNT, 0, 0) == 6, "toolbar: 6 buttons (2 separators)");
    check(SendMessageA(toolbar, TB_ISBUTTONCHECKED, ID_DETAILS, 0) == 1, "toolbar: Details starts checked");
    SendMessageA(toolbar, TB_ENABLEBUTTON, ID_ABOUT, FALSE);
    int off = (int)SendMessageA(toolbar, TB_ISBUTTONENABLED, ID_ABOUT, 0);
    SendMessageA(toolbar, TB_ENABLEBUTTON, ID_ABOUT, TRUE);
    check(off == 0 && SendMessageA(toolbar, TB_ISBUTTONENABLED, ID_ABOUT, 0) == 1,
          "toolbar: TB_ENABLEBUTTON off / on");
    RECT tr;
    GetWindowRect(toolbar, &tr);
    check(tr.bottom - tr.top >= 40, "toolbar: high enough for images and texts");

    int parts[3] = { 0 };
    char sb[64] = "";
    SendMessageA(status, SB_SETTEXTA, 2, (LPARAM)"x");
    LRESULT len = SendMessageA(status, SB_GETTEXTA, 0, (LPARAM)sb);
    check(SendMessageA(status, SB_GETPARTS, 3, (LPARAM)parts) == 3 && parts[2] == -1 &&
              LOWORD(len) == strlen("starting") && !strcmp(sb, "starting"),
          "status bar: 3 parts, SB_GETTEXT");

    SendMessageA(progress, PBM_SETRANGE32, 0, 50);
    SendMessageA(progress, PBM_SETPOS, 20, 0);
    SendMessageA(progress, PBM_DELTAPOS, 5, 0);
    SendMessageA(progress, PBM_SETSTEP, 10, 0);
    SendMessageA(progress, PBM_STEPIT, 0, 0);
    check(SendMessageA(progress, PBM_GETPOS, 0, 0) == 35, "progress bar: 20 + 5 + step 10 = 35");

    /* Tree: C:\ with its folders, filled on expansion. */
    struct node *r = calloc(1, sizeof(*r));
    strcpy(r->path, "C:\\");
    TVINSERTSTRUCTA is;
    memset(&is, 0, sizeof(is));
    is.hParent = TVI_ROOT;
    is.hInsertAfter = TVI_LAST;
    is.item.mask = TVIF_TEXT | TVIF_PARAM | TVIF_CHILDREN;
    is.item.pszText = "C:\\";
    is.item.lParam = (LPARAM)r;
    is.item.cChildren = 1;
    root_item = TreeView_InsertItem(tree, &is);
    TreeView_Expand(tree, root_item, TVE_EXPAND);
    HTREEITEM apps = find_child(root_item, "apps"), disk = find_child(root_item, "disk0");
    check(root_item && apps && disk && TreeView_GetCount(tree) >= 3,
          "tree view: C:\\ expanded on TVN_ITEMEXPANDING: apps, disk0");
    check(TreeView_GetNextSibling(tree, apps) == disk && TreeView_GetParent(tree, disk) == root_item,
          "tree view: TVI_SORT order and TVM_GETNEXTITEM");

    TreeView_SelectItem(tree, disk);
    int want = count_dir("C:\\disk0");
    check(TreeView_GetSelection(tree) == disk && ListView_GetItemCount(list) == want && want > 0,
          "list view: TVN_SELCHANGED filled C:\\disk0 (same count as FindFirstFile)");
    check(SendMessageA(progress, PBM_GETPOS, 0, 0) == want, "progress bar followed the listing");

    char first[MAX_PATH] = "", second[MAX_PATH] = "";
    ListView_GetItemText(list, 0, 2, first, sizeof(first));
    ListView_GetItemText(list, ListView_GetItemCount(list) - 1, 2, second, sizeof(second));
    check(!strcmp(first, "Folder") && !strcmp(second, "File"), "list view: LVM_SORTITEMS, folders first");

    itemchanged_count = 0;
    ListView_SetItemState(list, 1, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
    check(ListView_GetNextItem(list, -1, LVNI_SELECTED) == 1 && itemchanged_count >= 1,
          "list view: LVM_SETITEMSTATE -> LVN_ITEMCHANGED, LVM_GETNEXTITEM");

    if (failed)
        log_line("%d of %d checks FAILED", failed, checks);
    else
        log_line("all %d checks passed", checks);
}

/* ---------------------------------------------------------------- messages */

static void open_entry(int i)
{
    if (i < 0)
        return;
    LVITEMA it;
    memset(&it, 0, sizeof(it));
    it.mask = LVIF_PARAM;
    it.iItem = i;
    ListView_GetItem(list, &it);
    struct entry *e = &entries[it.lParam];
    if (!e->dir) {
        log_line("open file %s (%lu bytes)", e->name, (unsigned long)e->size);
        return;
    }
    HTREEITEM cur = TreeView_GetSelection(tree);
    TreeView_Expand(tree, cur, TVE_EXPAND);
    HTREEITEM c = find_child(cur, e->name);
    log_line("open folder %s", e->name);
    if (c)
        TreeView_SelectItem(tree, c);
}

static LRESULT on_notify(NMHDR *h)
{
    if (h->hwndFrom == tree) {
        switch (h->code) {
        case TVN_ITEMEXPANDINGA: {
            NMTREEVIEWA *nm = (NMTREEVIEWA *)h;
            struct node *nd = node_of(nm->itemNew.hItem);
            if (nm->action == TVE_EXPAND && nd && !nd->loaded) {
                int n = fill_folders(nm->itemNew.hItem, nd);
                log_line("expanded %s: %d subfolder(s)", nd->path, n);
            }
            return FALSE;
        }
        case TVN_SELCHANGEDA: {
            NMTREEVIEWA *nm = (NMTREEVIEWA *)h;
            struct node *nd = node_of(nm->itemNew.hItem);
            if (nd) {
                int n = fill_list(nd->path);
                log_line("folder %s, %d item(s) (%s)", nd->path, n,
                         nm->action == TVC_BYKEYBOARD ? "keyboard" : nm->action == TVC_BYMOUSE ? "mouse" : "program");
            }
            return 0;
        }
        }
    } else if (h->hwndFrom == list) {
        switch (h->code) {
        case LVN_ITEMCHANGED: {
            NMLISTVIEW *nm = (NMLISTVIEW *)h;
            itemchanged_count++;
            if ((nm->uChanged & LVIF_STATE) && (nm->uNewState & LVIS_SELECTED) &&
                !(nm->uOldState & LVIS_SELECTED)) {
                char s[MAX_PATH + 16];
                snprintf(s, sizeof(s), "selected: %s", entries[nm->lParam].name);
                SendMessageA(status, SB_SETTEXTA, 0, (LPARAM)s);
                log_line("%s", s);
            }
            return 0;
        }
        case LVN_COLUMNCLICK: {
            NMLISTVIEW *nm = (NMLISTVIEW *)h;
            sort_dir = sort_col == nm->iSubItem ? -sort_dir : 1;
            sort_col = nm->iSubItem;
            ListView_SortItems(list, compare, nm->iSubItem);
            char a[MAX_PATH] = "", b[MAX_PATH] = "";
            ListView_GetItemText(list, 0, 0, a, sizeof(a));
            ListView_GetItemText(list, ListView_GetItemCount(list) - 1, 0, b, sizeof(b));
            log_line("sorted by column %d (%s): first %s, last %s", nm->iSubItem,
                     sort_dir > 0 ? "up" : "down", a, b);
            return 0;
        }
        case NM_DBLCLK:
            log_line("double click on item %d", ((NMITEMACTIVATE *)h)->iItem);
            open_entry(((NMITEMACTIVATE *)h)->iItem);
            return 0;
        case NM_RETURN:
            open_entry(ListView_GetNextItem(list, -1, LVNI_FOCUSED));
            return 0;
        }
    }
    return 0;
}

static LRESULT CALLBACK wnd_proc(HWND w, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_CREATE:
        main_wnd = w;
        create_controls(w);
        layout();
        return 0;
    case WM_SIZE:
        if (toolbar)
            layout();
        return 0;
    case WM_NOTIFY:
        return on_notify((NMHDR *)lp);
    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case ID_UP: {
            HTREEITEM p = TreeView_GetParent(tree, TreeView_GetSelection(tree));
            log_line("toolbar: Up%s", p ? "" : " (already at the top)");
            if (p)
                TreeView_SelectItem(tree, p);
            return 0;
        }
        case ID_REFRESH: {
            struct node *nd = node_of(TreeView_GetSelection(tree));
            log_line("toolbar: Refresh, %d item(s)", nd ? fill_list(nd->path) : 0);
            return 0;
        }
        case ID_DETAILS: {
            BOOL on = SendMessageA(toolbar, TB_ISBUTTONCHECKED, ID_DETAILS, 0) == 1;
            set_details(on);
            log_line("toolbar: Details %s", on ? "on" : "off");
            return 0;
        }
        case ID_ABOUT:
            log_line("toolbar: About");
            return 0;
        }
        return 0;
    case WM_CLOSE:
        log_line("done");
        DestroyWindow(w);
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcA(w, msg, wp, lp);
}

int WINAPI WinMain(HINSTANCE hi, HINSTANCE prev, LPSTR cmd, int show)
{
    (void)prev; (void)cmd;
    inst = hi;
    setvbuf(stdout, NULL, _IOFBF, 4096);
    INITCOMMONCONTROLSEX icc = { sizeof(icc), ICC_BAR_CLASSES | ICC_LISTVIEW_CLASSES | ICC_TREEVIEW_CLASSES |
                                              ICC_PROGRESS_CLASS };
    check(InitCommonControlsEx(&icc), "InitCommonControlsEx");

    WNDCLASSA wc;
    memset(&wc, 0, sizeof(wc));
    wc.lpfnWndProc = wnd_proc;
    wc.hInstance = hi;
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    wc.lpszClassName = "MgExplore";
    RegisterClassA(&wc);
    HWND w = CreateWindowExA(0, "MgExplore", "NovaOS Explorer (comctl32)", WS_OVERLAPPEDWINDOW,
                             CW_USEDEFAULT, CW_USEDEFAULT, 760, 480, NULL, NULL, hi, NULL);
    ShowWindow(w, show);
    self_test();
    SetFocus(tree);
    log_line("ready");

    MSG m;
    while (GetMessageA(&m, NULL, 0, 0) > 0) {
        if (m.message == WM_KEYDOWN && m.wParam == VK_TAB) {   /* tree <-> list */
            SetFocus(GetFocus() == tree ? list : tree);
            log_line("focus: %s", GetFocus() == tree ? "tree" : "list");
            continue;
        }
        TranslateMessage(&m);
        DispatchMessageA(&m);
    }
    return failed != 0;
}
