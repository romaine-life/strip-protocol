// What the strip's words rest on, shared by the component's files (text.c): Go's strings and
// path.Base as the Rust's gostr module did them, and the lists the posts are built from.
#ifndef SPROTO_INTERNAL_H
#define SPROTO_INTERNAL_H

#include "../include/sproto.h"
#include <platform.h>
#include <stdio.h>
#include <string.h>

// How much of a PR's title a post shows.
#define SPROTO_PR_TITLE_WIDTH 60u

// Go's strings.Cut: before and after the first sep, and whether it was there (before is all of s
// and after empty when it wasn't).
bool sproto_cut(str s, str sep, str *before, str *after);
// Go's path.Base: the last element of a slash-separated path, trailing slashes dropped; "." for an
// empty path and "/" for one of slashes alone.
str sproto_path_base(str p);
// s in at most width characters, ending in ... (U+2026) where it was cut, spaces before it
// trimmed; appended to out.
void sproto_cut_width(str s, size_t width, struct buf *out);
// s with white space (Unicode's) trimmed from both ends.
str sproto_trim(str s);
// The first line of s, white space trimmed first.
str sproto_first_line(str s);
// s with its line breaks as spaces: every run of white space one space, none at the ends (Go's
// strings.Join(strings.Fields(...), " ")), carriage returns dropped first; appended to out.
void sproto_one_line(str s, struct buf *out);
// Escapes what would end a markdown link's text early; appended to out.
void sproto_link_text(str s, struct buf *out);
// Escapes what markdown would read as formatting in text that isn't markdown; appended to out.
void sproto_plain(str s, struct buf *out);
// The first n bytes of s, as Go's s[:n] gives them, or all of a shorter s; where the cut falls
// inside a character, each of its bytes kept is a U+FFFD. Appended to out.
void sproto_short(str s, size_t n, struct buf *out);
// Go's %q of a string: quoted, with Go's escapes; appended to out.
void sproto_go_quote(str s, struct buf *out);
// Whether s and the zero-terminated literal are the same.
bool sproto_is(str s, const char *literal);

// A struct buf's text, and a buf's text set to s (replacing it).
static inline str sproto_text(const struct buf *b) {
    return buf_str(b);
}
void sproto_set(struct buf *b, struct allocator *a, str s);

// Appends "| key | value |\n" (value one line, its | escaped) for each row of a table; the
// table's empty header first (ATC-159).
void sproto_table(struct buf *out, const struct sproto_row *rows, size_t count);
void sproto_table_row(struct buf *out, str key, str value);

// A growable list of rows whose text the list owns (sproto_rows in the header): add_row's
// rows, a key's row added unless its value is empty once trimmed.
void sproto_rows_add(struct sproto_rows *rows, str key, str value);
void sproto_rows_push(struct sproto_rows *rows, str key, str value);
// The rows' table, as sproto_table writes it.
void sproto_rows_table(struct buf *out, const struct sproto_rows *rows);

// The step a target waits for first (deliver.go's waiting): its doing, its step's verb, its
// subject and its stage; all empty when it waits for nothing.
struct sproto_waiting {
    struct buf doing;
    str step;
    struct buf subject;
    str stage;
};
void sproto_target_waiting(const struct sproto_target *t, struct allocator *a, struct sproto_waiting *out);
void sproto_waiting_drop(struct sproto_waiting *w);
// What applied its repo, as the delivered post names it; the Argo CD apps built from its repo,
// by name while there are two or fewer; appended to out.
str sproto_target_applier_name(const struct sproto_target *t);
void sproto_target_apps_name(const struct sproto_target *t, struct buf *out);
// The steps the target finished: its own, or read from what it reached for a delivery followed
// before steps were kept. Items are the list's own copies (drop with sproto_step_done_decl).
struct sproto_steps_done {
    struct allocator *a;
    struct sproto_step_done *items;
    size_t len;
    size_t cap;
};
void sproto_target_steps_done(const struct sproto_target *t, struct allocator *a, struct sproto_steps_done *out);
void sproto_steps_done_drop(struct sproto_steps_done *s);
// Names a stage of a PR's way on one repo: "<stage> <repo>", appended to out.
void sproto_step_key(str stage, str repo, struct buf *out);
// The usual seconds of repo's stage, 0 with no usual given.
int64_t sproto_usual_of(struct sproto_usual usual, str repo, str stage);

// The JSON text of a string, appended to out.
void sproto_json_string(str s, struct buf *out);

// Connects to strip-owner's socket at path; err in Go's words ("dial unix <path>: connect: ...").
STATUS enum status sproto_dial_socket(str path, struct platform_stream *out, struct error *err);
// Asks strip-owner method and gives its answer (r, the caller's to drop with sproto_response_decl)
// with the connection still open (out), redialling where a dropped call may be asked again.
STATUS enum status sproto_dial(uint64_t timeout_ms, str method, str params, bool after_drop,
                               struct sproto_response *r, struct platform_stream *out, struct error *err);
// How a caller below Medium integrity waits for the owner: through its own claude-harness host,
// which isn't ported (ORD-166), so it fails saying so.
STATUS enum status sproto_await_through_host(uint64_t within_ms, struct error *err);

#endif
