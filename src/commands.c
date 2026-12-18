/* The ':' command line: the command table, running a line, and Tab
 * completion of command names and file paths (vim-like wildmenu).
 *
 * To add a command, add a line to `commands` with its action and the
 * description shown on the help screen and in the completion list. */
#include <ctype.h>
#include <glob.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "nomadys.h"

typedef void (*CommandFn)(Window *w, View *v, const char *arg);

enum { ARG_NONE, ARG_FILE, ARG_NUMBER, ARG_PRINT, ARG_MD, ARG_IMAGE, ARG_THEME, ARG_WORDS, ARG_SAVE, ARG_PAGES };

typedef struct {
    const char *name;
    int arg;
    CommandFn fn;
    const char *help;
} Command;

/* A name typed after a command: "~" expanded, and next to this PDF unless absolute. */
static void beside(const char *pdf, const char *typed, char *out, size_t cap)
{
    char *p = expand_home(typed);
    const char *slash = strrchr(pdf, '/');
    if (p[0] == '/' || !slash)
        snprintf(out, cap, "%s", p);
    else
        snprintf(out, cap, "%.*s%s", (int)(slash - pdf) + 1, pdf, p);
    free(p);
}

/* :w saves the file; :w name.pdf writes a copy (next to this PDF unless the name has a folder);
 * :w! name.pdf replaces a file that is there. */
static void write_copy(Window *w, View *v, const char *a, bool overwrite)
{
    while (*a == ' ')
        a++;
    if (!*a) {
        save(w, v);
        return;
    }
    char path[4200], err[512];
    beside(v->doc->path, a, path, sizeof path);
    doc_kill_focus(v->doc);
    if (doc_save_copy(v->doc, path, overwrite, err, sizeof err))
        ui_message_long(w, 5000, "saved a copy: %s", path);
    else
        ui_message_long(w, 6000, "%s", err);
}

static void c_write(Window *w, View *v, const char *a) { write_copy(w, v, a, false); }
static void c_write_force(Window *w, View *v, const char *a) { write_copy(w, v, a, true); }

static void c_quit(Window *w, View *v, const char *a)
{
    (void)a;
    if (confirm_close(w, v))
        close_tab(w, w->cur);
}

static void c_quit_force(Window *w, View *v, const char *a) { (void)v, (void)a; close_tab(w, w->cur); }

static void c_write_quit(Window *w, View *v, const char *a)
{
    (void)a;
    save(w, v);
    close_tab(w, w->cur);
}

char *expand_home(const char *path)
{
    const char *home = getenv("HOME");
    char *out = xmalloc(strlen(path) + (home ? strlen(home) : 0) + 1);
    if (path[0] == '~' && home)
        sprintf(out, "%s%s", home, path + 1);
    else
        strcpy(out, path);
    return out;
}

static void c_edit(Window *w, View *v, const char *a)
{
    (void)v;
    if (!*a) {
        ui_message(w, "usage: :e file.pdf");
        return;
    }
    char *path = expand_home(a);
    open_tab(w, path);
    free(path);
}

/* :eg and :wg: the desktop's own file dialog. It answers from another thread
 * (or later), so the answer comes back as an event for the window that asked. */
static void dialog_answer(void *window, const char *const *files, int code)
{
    SDL_Event e = {0};
    e.type = ipc_event;
    e.user.code = code;
    if (!files) {
        size_t n = strlen(SDL_GetError()) + 128;
        char *msg = xmalloc(n);
        snprintf(msg, n, "!no file dialog (it needs xdg-desktop-portal or zenity): %s", SDL_GetError());
        e.user.data1 = msg;
    } else if (files[0]) {
        e.user.data1 = xstrdup(files[0]);
    }
    e.user.data2 = window;
    if (!SDL_PushEvent(&e))
        free(e.user.data1);
}

static void open_dialog_done(void *window, const char *const *files, int filter) { (void)filter, dialog_answer(window, files, IPC_OPEN_DIALOG); }
static void save_dialog_done(void *window, const char *const *files, int filter) { (void)filter, dialog_answer(window, files, IPC_SAVE_DIALOG); }

static const SDL_DialogFileFilter pdf_filter[] = {{"PDF", "pdf"}};

static void c_edit_gui(Window *w, View *v, const char *a)
{
    (void)a;
    const char *pdf = v->doc->path, *slash = strrchr(pdf, '/');
    char dir[4200] = "";
    if (slash)
        snprintf(dir, sizeof dir, "%.*s", (int)(slash - pdf) + 1, pdf);
    SDL_ShowOpenFileDialog(open_dialog_done, (void *)(uintptr_t)SDL_GetWindowID(w->win), w->win, pdf_filter, 1,
                           dir[0] ? dir : NULL, false);
}

static void c_write_gui(Window *w, View *v, const char *a)
{
    (void)a;
    SDL_ShowSaveFileDialog(save_dialog_done, (void *)(uintptr_t)SDL_GetWindowID(w->win), w->win, pdf_filter, 1,
                           v->doc->path);
}

void dialog_result(Window *w, bool save, const char *path)
{
    if (!w || !path)
        return; /* the window went away, or Cancel */
    if (path[0] == '!') {
        ui_message_long(w, 7000, "%s", path + 1);
    } else if (save) {
        write_copy(w, cur_view(w), path, true); /* the dialog asked about replacing already */
    } else {
        open_tab(w, path);
    }
}

static void c_panel(Window *w, View *v, const char *a) { (void)v, (void)a; panel_open(w); }
static void c_nohl(Window *w, View *v, const char *a) { (void)w, (void)a; v->match_page = -1; v->highlight_all = false; }

static void c_reload(Window *w, View *v, const char *a)
{
    (void)a;
    v->doc->saved_mtime_ns = -2; /* differs from any real mtime: reload for sure */
    v->doc->reload_at = SDL_GetTicks();
    ui_message(w, "reloading");
}

static void c_zoom(Window *w, View *v, const char *a)
{
    double pct = atof(a);
    if (pct < 5 || pct > 4000) {
        ui_message(w, "usage: :zoom 150  (percent)");
        return;
    }
    v->fit_width = false;
    v->zoom = pct / 100.0 * 96.0 / 72.0 * w->density;
    view_layout(v, w->W, w->H, top_of(w));
    view_clamp(v, w->W, w->H, top_of(w));
}

static void c_dark(Window *w, View *v, const char *a) { (void)w, (void)a; v->dark = true; }
static void c_light(Window *w, View *v, const char *a) { (void)w, (void)a; v->dark = false; }

static void c_help(Window *w, View *v, const char *a)
{
    (void)v, (void)a;
    help_open(w);
}

/* :rotate 90, :rotate -90, :rotate 180 ... relative to the current view. */
static void c_rotate(Window *w, View *v, const char *a)
{
    int deg = atoi(a);
    if (!*a || deg % 90) {
        ui_message(w, "usage: :rotate 90  (multiples of 90, negative = counter-clockwise)");
        return;
    }
    view_rotate(v, deg / 90);
    ui_message(w, "rotation: %d°", v->rotation * 90);
}

static void c_print(Window *w, View *v, const char *a) { print_document(w, v, a); }

static void c_export(Window *w, View *v, const char *a) { export_notes(w, v, a, false, NULL); }
static void c_export_all(Window *w, View *v, const char *a) { export_all(w, v, a, false); }
static void c_export_all_force(Window *w, View *v, const char *a) { export_all(w, v, a, true); }
static void c_export_force(Window *w, View *v, const char *a) { export_notes(w, v, a, true, NULL); }
static void c_response(Window *w, View *v, const char *a) { response_letter(w, v, a, false); }
static void c_response_force(Window *w, View *v, const char *a) { response_letter(w, v, a, true); }

static void c_image(Window *w, View *v, const char *a)
{
    (void)v;
    if (!*a) {
        ui_message(w, "usage: :image picture.png  (in the free cursor: inside the rectangle or at the cross)");
        return;
    }
    char *path = expand_home(a);
    image_insert_file(w, path);
    free(path);
}

static void c_recent(Window *w, View *v, const char *a) { (void)v, (void)a; picker_open(w, false); }
static void c_find(Window *w, View *v, const char *a) { (void)v, (void)a; picker_open(w, true); }

static void c_library(Window *w, View *v, const char *a, bool notes)
{
    (void)v;
    library_open(w, notes);
    if (*a)
        library_text(w, a);
}

static void c_search_all(Window *w, View *v, const char *a) { c_library(w, v, a, false); }
static void c_search_notes(Window *w, View *v, const char *a) { c_library(w, v, a, true); }
static void c_tasks(Window *w, View *v, const char *a)
{
    (void)v;
    library_tasks(w);
    if (*a)
        library_text(w, a);
}
static void c_session(Window *w, View *v, const char *a) { (void)v, (void)a; session_restore(w); }

static void c_about(Window *w, View *v, const char *a) { (void)v, (void)a; about_open(w); }
static void c_theme(Window *w, View *v, const char *a) { (void)v; theme_command(w, a); }
static void c_hits(Window *w, View *v, const char *a) { hits_open(w, v, a); }
static void c_update(Window *w, View *v, const char *a) { (void)v, (void)a; ui_message(w, "asking GitHub…"); update_check(true); }
static void c_set(Window *w, View *v, const char *a)
{
    (void)v;
    char msg[600];
    config_set(a, msg, sizeof msg);
    ui_message_long(w, 5000, "%s", msg);
    for (int i = 0; i < nwindows; i++)
        windows[i]->redraw = true;
}
static void c_form(Window *w, View *v, const char *a) { (void)v; fills_command(w, a); }

static void c_diff(Window *w, View *v, const char *a)
{
    if (!*a) {
        ui_message(w, "usage: :diff older-version.pdf  (:nodiff hides the changes)");
        return;
    }
    char *path = expand_home(a);
    diff_start(w, v, path);
    free(path);
}

static void c_merge(Window *w, View *v, const char *a)
{
    if (!*a) {
        ui_message(w, "usage: :merge co-author-copy.pdf  (their highlights and comments come in; u undoes it)");
        return;
    }
    char *path = expand_home(a), err[600];
    MergeResult r;
    if (!doc_merge(v->doc, path, &r, err, sizeof err)) {
        ui_message_long(w, 5000, "%s", err);
    } else {
        char extra[128] = "";
        if (r.already)
            snprintf(extra, sizeof extra, ", %d already here", r.already);
        if (r.skipped)
            snprintf(extra + strlen(extra), sizeof extra - strlen(extra), ", %d left out (text boxes, missing pages)",
                     r.skipped);
        if (r.added) {
            jump_to(w, v, (Pos){r.first_page, 0});
            ui_message_long(w, 7000, "merged %d annotation%s%s   u undoes it%s", r.added, r.added == 1 ? "" : "s",
                            extra, r.pages_differ ? "   (the page counts differ)" : "");
        } else {
            ui_message_long(w, 5000, "nothing new to merge%s", extra);
        }
        w->redraw = true;
    }
    free(path);
}

static void c_split(Window *w, View *v, const char *a, bool side)
{
    (void)v;
    char *path = *a ? expand_home(a) : NULL;
    split_open(w, side, path);
    free(path);
}

static void c_vsplit(Window *w, View *v, const char *a) { c_split(w, v, a, true); }
static void c_hsplit(Window *w, View *v, const char *a) { c_split(w, v, a, false); }
static void c_close(Window *w, View *v, const char *a) { (void)v, (void)a; split_close(w, true); }
static void c_only(Window *w, View *v, const char *a) { (void)v, (void)a; split_close(w, false); }

/* The page an insertion follows: the one chosen in the grid, or the one read. */
static int here(Window *w, View *v) { return w->prompt_return == MODE_GRID ? w->grid_sel : view_top_page(v); }

static void c_insert(Window *w, View *v, const char *a)
{
    if (!*a) {
        ui_message(w, "usage: :insert other.pdf  (after this page; in the grid \\g: after the one selected)");
        return;
    }
    char *path = expand_home(a);
    pages_insert(w, v->doc, path, here(w, v));
    free(path);
}

static void c_append(Window *w, View *v, const char *a)
{
    if (!*a) {
        ui_message(w, "usage: :append other.pdf  (its pages at the end)");
        return;
    }
    char *path = expand_home(a);
    pages_insert(w, v->doc, path, v->doc->npages - 1);
    free(path);
}

/* :extract 3-7 [file.pdf] */
static void c_extract(Window *w, View *v, const char *a)
{
    int first, last, used = 0;
    char range[64] = "";
    sscanf(a, "%63s %n", range, &used);
    if (!pages_parse_range(range, v->doc->npages, &first, &last)) {
        ui_message(w, "usage: :extract 3-7 [file.pdf]  (pages 3 to 7 as a new PDF)");
        return;
    }
    char name[4200];
    bool *pick = pages_pick(v->doc->npages, first, last);
    if (used && a[used]) {
        char *p = expand_home(a + used);
        snprintf(name, sizeof name, "%s", p);
        free(p);
    } else {
        pages_default_name(v->doc, pick, name, sizeof name);
    }
    pages_extract(w, v->doc, pick, name);
    free(pick);
}

/* The optional "3-7" that starts an argument; all pages without it. Returns the rest, NULL if wrong. */
static const char *page_range(View *v, const char *a, int *first, int *last)
{
    *first = 0, *last = v->doc->npages - 1;
    size_t n = strcspn(a, " ");
    char word[64];
    snprintf(word, sizeof word, "%.*s", (int)n, a);
    if (!n || strspn(a, "0123456789-") != n) /* a name; but "1,3" is a wrong range, not a file */
        return isdigit((unsigned char)*a) && !memchr(a, '.', n) ? NULL : a;
    if (!pages_parse_range(word, v->doc->npages, first, last))
        return NULL;
    return a + n + strspn(a + n, " ");
}

/* "paper.pdf" + tail -> "paper<tail>" */
static void derived_name(const char *pdf, const char *tail, char *out, size_t cap)
{
    size_t n = strlen(pdf);
    if (n > 4 && !strcasecmp(pdf + n - 4, ".pdf"))
        n -= 4;
    snprintf(out, cap, "%.*s%s", (int)n, pdf, tail);
}

static void c_text(Window *w, View *v, const char *a)
{
    int first, last;
    const char *rest = page_range(v, a, &first, &last);
    if (!rest) {
        ui_message(w, "usage: :text [3-7] [file.txt]");
        return;
    }
    char path[4200];
    if (*rest)
        beside(v->doc->path, rest, path, sizeof path);
    else
        derived_name(v->doc->path, ".txt", path, sizeof path);
    export_text(w, v, first, last, path);
}

static void c_images(Window *w, View *v, const char *a)
{
    int first, last;
    const char *rest = page_range(v, a, &first, &last);
    bool jpg = rest && !strcasecmp(rest, "jpg");
    if (!rest || (*rest && !jpg && strcasecmp(rest, "png"))) {
        ui_message(w, "usage: :images [3-7] [png|jpg]");
        return;
    }
    image_export_pages(w, v, first, last, jpg);
}

static void c_unlock(Window *w, View *v, const char *a)
{
    char path[4200], err[4300];
    if (*a)
        beside(v->doc->path, a, path, sizeof path);
    else
        derived_name(v->doc->path, "-unlocked.pdf", path, sizeof path);
    doc_kill_focus(v->doc);
    if (doc_save_unlocked(v->doc, path, err, sizeof err))
        ui_message_long(w, 6000, "saved without password: %s", path);
    else
        ui_message_long(w, 6000, "%s", err);
}

/* :delete 3-7 */
static void c_delete_pages(Window *w, View *v, const char *a)
{
    int first, last;
    if (!pages_parse_range(a, v->doc->npages, &first, &last)) {
        ui_message(w, "usage: :delete 3-7  (u undoes it)");
        return;
    }
    bool *pick = pages_pick(v->doc->npages, first, last);
    pages_delete(w, v->doc, pick);
    free(pick);
}

static void c_bibtex(Window *w, View *v, const char *a) { (void)a; cite_bibtex(w, v); }

static void c_nodiff(Window *w, View *v, const char *a) { (void)a; diff_stop(w, v); }
static void c_present(Window *w, View *v, const char *a) { (void)a; present_start(w, v); }
static void c_pages(Window *w, View *v, const char *a) { (void)a; grid_open(w, v); }

static void c_page(Window *w, View *v, const char *a) { goto_page(w, v, atoi(a) - 1); }

static const Command commands[] = {
    {"w", ARG_SAVE, c_write, "save; :w name.pdf saves a copy under that name (next to this PDF)"},
    {"w!", ARG_SAVE, c_write_force, "save a copy, replacing a file of that name"},
    {"q", ARG_NONE, c_quit, "close the tab"},
    {"q!", ARG_NONE, c_quit_force, "close the tab, discarding changes"},
    {"wg", ARG_NONE, c_write_gui, "save a copy where the file dialog says (write gui)"},
    {"wq", ARG_NONE, c_write_quit, "save and close the tab"},
    {"x", ARG_NONE, c_write_quit, "save and close the tab"},
    {"e", ARG_FILE, c_edit, "open a PDF in a new tab"},
    {"eg", ARG_NONE, c_edit_gui, "open a PDF: the file dialog (edit gui)"},
    {"page", ARG_NUMBER, c_page, "go to a page (also :42)"},
    {"zoom", ARG_NUMBER, c_zoom, "zoom in percent, e.g. :zoom 150"},
    {"rotate", ARG_NUMBER, c_rotate, "rotate the view: :rotate 90, -90, 180"},
    {"dark", ARG_NONE, c_dark, "dark mode"},
    {"light", ARG_NONE, c_light, "light mode"},
    {"export", ARG_MD, c_export, "highlights and comments to Markdown (paper-notes.md); :export red green commented tasks"},
    {"export!", ARG_MD, c_export_force, "the same, overwriting any file"},
    {"exportall", ARG_WORDS, c_export_all, "the notes of every PDF in this folder (or :exportall dir) to all-notes.md; same colour words as :export"},
    {"exportall!", ARG_WORDS, c_export_all_force, "the same, overwriting any file"},
    {"response", ARG_MD, c_response, "the reply to the reviewers: their comments and your replies (r), to Markdown"},
    {"response!", ARG_MD, c_response_force, "the same, overwriting any file"},
    {"image", ARG_IMAGE, c_image, "put a PNG / JPEG on the page (then move and resize it)"},
    {"about", ARG_NONE, c_about, "version, author, contact (also \\a)"},
    {"hits", ARG_WORDS, c_hits, "the matches of a search as a list with their words: :hits words (or after /, \\s)"},
    {"update", ARG_NONE, c_update, "ask GitHub if a newer version is out (needs curl; nothing is installed)"},
    {"set", ARG_WORDS, c_set, "change a setting now and keep it in the config: :set smooth_scroll true"},
    {"form", ARG_WORDS, c_form, "saved forms: :form (the menu), :form save P80, :form P80 fills (P80 empty: only empty fields), :form delete P80"},
    {"theme", ARG_THEME, c_theme, "colour theme: :theme gruvbox, :theme (the list), :theme new NAME (yours)"},
    {"diff", ARG_FILE, c_diff, "compare with an older version: new text green, changed amber, deleted red"},
    {"vsplit", ARG_FILE, c_vsplit, "split side by side: this PDF, or another (also Ctrl-w v)"},
    {"split", ARG_FILE, c_hsplit, "split one above the other (also Ctrl-w s)"},
    {"close", ARG_NONE, c_close, "close this pane (also Ctrl-w q)"},
    {"only", ARG_NONE, c_only, "keep only this pane (also Ctrl-w o)"},
    {"insert", ARG_FILE, c_insert, "insert another PDF after this page (in the grid: after the one selected)"},
    {"append", ARG_FILE, c_append, "add another PDF's pages at the end"},
    {"extract", ARG_WORDS, c_extract, "save pages as a new PDF: :extract 3-7 [file.pdf]"},
    {"text", ARG_PAGES, c_text, "the text to a file (paper.txt): :text [3-7] [file.txt]"},
    {"images", ARG_PAGES, c_images, "pages as images (paper-p3.png): :images [3-7] [png|jpg]"},
    {"unlock", ARG_SAVE, c_unlock, "save a copy without the password (paper-unlocked.pdf)"},
    {"delete", ARG_WORDS, c_delete_pages, "delete pages: :delete 3-7 (u undoes it)"},
    {"bibtex", ARG_NONE, c_bibtex, "copy the paper's BibTeX entry (by its DOI or arXiv number, from the internet)"},
    {"merge", ARG_FILE, c_merge, "bring in a co-author's highlights and comments (without duplicates)"},
    {"nodiff", ARG_NONE, c_nodiff, "hide the comparison"},
    {"present", ARG_NONE, c_present, "presentation: fullscreen, one page at a time (also F5)"},
    {"pages", ARG_NONE, c_pages, "all pages as thumbnails (also \\g)"},
    {"library", ARG_WORDS, c_search_all, "search the text of all your PDFs: :library snap-through (also \\/)"},
    {"comments", ARG_WORDS, c_search_notes, "search the comments and highlights of all your PDFs (also \\n)"},
    {"tasks", ARG_WORDS, c_tasks, "the tasks still to do in all your PDFs (t on a highlight makes one); :tasks words"},
    {"find", ARG_NONE, c_find, "find any PDF in your folders (also \\f; pdf_dirs in the config)"},
    {"recent", ARG_NONE, c_recent, "open a recent file (also \\o)"},
    {"session", ARG_NONE, c_session, "reopen the tabs of the last session"},
    {"marks", ARG_NONE, c_panel, "panel: tabs, summary, marks, highlights"},
    {"notes", ARG_NONE, c_panel, "panel: tabs, summary, marks, highlights"},
    {"noh", ARG_NONE, c_nohl, "clear the search highlight"},
    {"reload", ARG_NONE, c_reload, "reload the PDF from disk"},
    {"print", ARG_PRINT, c_print, "print: :print 3-7 x2 @printer duplex (all optional)"},
    {"help", ARG_NONE, c_help, "every key"},
};

int command_count(void) { return (int)SDL_arraysize(commands); }

void command_describe(int i, char *keys, size_t cap, const char **text)
{
    const Command *c = &commands[i];
    snprintf(keys, cap, ":%s%s", c->name,
             c->arg == ARG_FILE ? " file" : c->arg == ARG_SAVE ? " [file.pdf]" : c->arg == ARG_MD ? " [file.md]" : c->arg == ARG_IMAGE ? " file.png" : c->arg == ARG_THEME ? " [name]" : c->arg == ARG_NUMBER ? " N" : c->arg == ARG_PRINT ? " [options]" : c->arg == ARG_WORDS ? " [words]" : c->arg == ARG_PAGES ? " [pages]" : "");
    *text = c->help;
}

void command_run(Window *w, const char *line)
{
    View *v = cur_view(w);
    while (*line == ' ')
        line++;
    size_t n = strcspn(line, " ");
    const char *arg = line + n + strspn(line + n, " ");
    if (!n)
        return;
    if (line[0] >= '0' && line[0] <= '9') {
        goto_page(w, v, atoi(line) - 1);
        return;
    }
    for (size_t i = 0; i < SDL_arraysize(commands); i++) {
        if (strlen(commands[i].name) == n && !strncmp(commands[i].name, line, n)) {
            commands[i].fn(w, v, arg);
            return;
        }
    }
    ui_message(w, "unknown command: %.*s  (Tab lists the commands)", (int)n, line);
}

/* ---------- completion ---------- */
void command_complete_reset(Window *w)
{
    for (int i = 0; i < w->ncomp; i++)
        free(w->comp[i]);
    free(w->comp);
    w->comp = NULL;
    w->ncomp = 0;
}

static void add_candidate(Window *w, const char *s)
{
    for (int i = 0; i < w->ncomp; i++)
        if (!strcmp(w->comp[i], s))
            return;
    w->comp = xrealloc(w->comp, (w->ncomp + 1) * sizeof *w->comp);
    w->comp[w->ncomp++] = xstrdup(s);
}

/* A folder, or a file with one of the extensions ("pdf" or "png jpg ..."). */
static bool is_pdf_or_dir(const char *p, const char *exts)
{
    size_t n = strlen(p);
    if (n && p[n - 1] == '/')
        return true;
    const char *dot = strrchr(p, '.');
    if (!dot || strchr(dot, '/'))
        return false;
    char list[64];
    snprintf(list, sizeof list, "%s", exts);
    for (char *save = NULL, *e = strtok_r(list, " ", &save); e; e = strtok_r(NULL, " ", &save))
        if (!strcasecmp(dot + 1, e))
            return true;
    return false;
}

static void build_candidates(Window *w)
{
    const char *line = w->cmd;
    const char *space = strchr(line, ' ');
    if (!space) {
        w->comp_start = 0;
        for (size_t i = 0; i < SDL_arraysize(commands); i++)
            if (!strncmp(commands[i].name, line, strlen(line)))
                add_candidate(w, commands[i].name);
        return;
    }
    size_t n = (size_t)(space - line);
    const Command *c = NULL;
    for (size_t i = 0; i < SDL_arraysize(commands); i++)
        if (strlen(commands[i].name) == n && !strncmp(commands[i].name, line, n))
            c = &commands[i];
    if (c && c->arg == ARG_PRINT) { /* "@" + a printer name, in the word being typed */
        const char *word = strrchr(line, ' ') + 1;
        if (*word != '@')
            return;
        w->comp_start = (int)(word - line);
        char *list = print_printers();
        for (char *p = strtok(list, "\n"); p; p = strtok(NULL, "\n"))
            if (!strncmp(p, word + 1, strlen(word + 1))) {
                char cand[300];
                snprintf(cand, sizeof cand, "@%s", p);
                add_candidate(w, cand);
            }
        free(list);
        return;
    }
    if (c && c->arg == ARG_THEME) { /* theme names, and "new" */
        const char *word = space + strspn(space, " ");
        w->comp_start = (int)(word - line);
        char **names;
        bool *yours;
        int n = theme_list(&names, &yours);
        if (!strncmp("new", word, strlen(word)))
            add_candidate(w, "new ");
        for (int i = 0; i < n; i++) {
            if (!strncmp(names[i], word, strlen(word)))
                add_candidate(w, names[i]);
            free(names[i]);
        }
        free(names);
        free(yours);
        return;
    }
    if (!c || (c->arg != ARG_FILE && c->arg != ARG_MD && c->arg != ARG_IMAGE && c->arg != ARG_SAVE))
        return;
    const char *arg = space + strspn(space, " ");
    w->comp_start = (int)(arg - line);
    char *prefix = expand_home(arg);
    /* :export names are relative to the PDF's folder, not to where we started */
    const char *pdf = cur_view(w)->doc->path, *slash = strrchr(pdf, '/');
    int dirlen = (c->arg == ARG_MD || c->arg == ARG_SAVE) && prefix[0] != '/' && slash ? (int)(slash - pdf) + 1 : 0;
    char *pattern = xmalloc(strlen(prefix) + (size_t)dirlen + 2);
    sprintf(pattern, "%.*s%s*", dirlen, pdf, prefix);
    glob_t g;
    if (glob(pattern, GLOB_MARK, NULL, &g) == 0)
        for (size_t i = 0; i < g.gl_pathc; i++)
            if (is_pdf_or_dir(g.gl_pathv[i], c->arg == ARG_MD ? "md" : c->arg == ARG_IMAGE ? "png jpg jpeg bmp" : "pdf"))
                add_candidate(w, g.gl_pathv[i] + dirlen);
    globfree(&g);
    free(pattern);
    free(prefix);
}

static void put_candidate(Window *w, const char *s)
{
    snprintf(w->cmd + w->comp_start, CMD_MAX - (size_t)w->comp_start, "%s", s);
    w->cmdlen = (int)strlen(w->cmd);
}

/* Tab / Shift-Tab: complete the word being typed, then cycle through the options. */
void command_complete(Window *w, int dir)
{
    if (!w->ncomp) {
        build_candidates(w);
        if (!w->ncomp) {
            ui_message(w, "no options");
            return;
        }
        if (w->ncomp == 1) {
            put_candidate(w, w->comp[0]);
            bool wants_arg = false;
            for (size_t i = 0; i < SDL_arraysize(commands) && w->comp_start == 0; i++)
                if (!strcmp(commands[i].name, w->comp[0]))
                    wants_arg = commands[i].arg != ARG_NONE;
            if (wants_arg && w->cmdlen + 1 < CMD_MAX)
                strcat(w->cmd, " "), w->cmdlen++;
            command_complete_reset(w); /* a directory: the next Tab looks inside */
            return;
        }
        w->comp_at = dir > 0 ? -1 : 0;
    }
    w->comp_at = (w->comp_at + dir + w->ncomp) % w->ncomp;
    put_candidate(w, w->comp[w->comp_at]);
}

/* Description of a candidate, for the completion list. */
const char *command_help_for(const char *name)
{
    for (size_t i = 0; i < SDL_arraysize(commands); i++)
        if (!strcmp(commands[i].name, name))
            return commands[i].help;
    return NULL;
}
