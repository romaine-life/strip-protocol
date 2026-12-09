// A notice is a problem strip-owner tells a session of, which Nelson reads in the window as the
// system's report (ATC-155): a bold heading, then a table of facts, with no prose and no
// instruction; what only the session needs follows the for-claude comment (ATC-178). The post is
// in strip-owner's own words (SO-12): another program's words are said in the Claude rows, as are
// identifiers only programs use and commands.
#include "internal.h"

void sproto_notice_init(struct sproto_notice *n, struct allocator *a, str head) {
    n->a = a;
    buf_init(&n->head, a);
    buf_init(&n->rows, a);
    buf_init(&n->claude, a);
    buf_put(&n->head, head);
}

void sproto_notice_new(struct sproto_notice *n, struct allocator *a, str head, str title, str url) {
    sproto_notice_init(n, a, head);
    struct sproto_note note = {0};
    note.title = (struct buf){.ptr = (char *)title.ptr, .len = title.len};
    note.url = (struct buf){.ptr = (char *)url.ptr, .len = url.len};
    struct buf cell;
    buf_init(&cell, alloc_heap());
    sproto_note_cell(&note, &cell);
    sproto_notice_row(n, STR("PR"), buf_str(&cell));
    buf_drop(&cell);
}

void sproto_notice_drop(struct sproto_notice *n) {
    buf_drop(&n->head);
    buf_drop(&n->rows);
    buf_drop(&n->claude);
}

// Go's addRow: key's row, unless value is empty once trimmed.
static void add_row(struct buf *rows, str key, str value) {
    value = sproto_trim(value);
    if (value.len > 0) {
        sproto_table_row(rows, key, value);
    }
}

void sproto_notice_row(struct sproto_notice *n, str key, str value) {
    add_row(&n->rows, key, value);
}

void sproto_notice_claude(struct sproto_notice *n, str key, str value) {
    add_row(&n->claude, key, value);
}

void sproto_notice_text(struct sproto_notice *n, str key, str value) {
    struct buf p;
    buf_init(&p, alloc_heap());
    sproto_plain(value, &p);
    sproto_notice_row(n, key, buf_str(&p));
    buf_drop(&p);
}

void sproto_notice_said(struct sproto_notice *n, str source, str text) {
    struct buf key;
    struct buf p;
    buf_init(&key, alloc_heap());
    buf_init(&p, alloc_heap());
    buf_format(&key, "%.*s said", (int)source.len, source.ptr);
    sproto_plain(text, &p);
    sproto_notice_claude(n, buf_str(&key), buf_str(&p));
    buf_drop(&p);
    buf_drop(&key);
}

// s without the line breaks at its end, as Rust's trim_end_matches('\n').
static str trim_newlines(str s) {
    while (s.len > 0 && s.ptr[s.len - 1] == '\n') {
        s.len--;
    }
    return s;
}

void sproto_notice_write(const struct sproto_notice *n, struct buf *out) {
    struct buf b;
    buf_init(&b, alloc_heap());
    buf_put(&b, STR("**"));
    buf_put(&b, buf_str(&n->head));
    buf_put(&b, STR("**\n"));
    if (n->rows.len > 0) {
        buf_put(&b, STR("\n| | |\n|---|---|\n"));
        buf_put(&b, buf_str(&n->rows));
    }
    if (n->claude.len > 0) {
        buf_put(&b, STR("\n" SPROTO_FOR_CLAUDE "\n\n| | |\n|---|---|\n"));
        buf_put(&b, buf_str(&n->claude));
    }
    buf_put(out, trim_newlines(buf_str(&b)));
    buf_drop(&b);
}

void sproto_with_claude(str text, const struct sproto_row *rows, size_t count, struct buf *out) {
    struct buf add;
    buf_init(&add, alloc_heap());
    for (size_t i = 0; i < count; i++) {
        struct buf p;
        buf_init(&p, alloc_heap());
        sproto_plain(rows[i].value, &p);
        add_row(&add, rows[i].key, buf_str(&p));
        buf_drop(&p);
    }
    if (add.len == 0) {
        buf_put(out, text);
        buf_drop(&add);
        return;
    }
    struct buf b;
    buf_init(&b, alloc_heap());
    buf_put(&b, trim_newlines(text));
    if (str_find(text, STR(SPROTO_FOR_CLAUDE)) < text.len) {
        buf_put_byte(&b, '\n');
    } else {
        buf_put(&b, STR("\n\n" SPROTO_FOR_CLAUDE "\n\n| | |\n|---|---|\n"));
    }
    buf_put(&b, buf_str(&add));
    buf_put(out, trim_newlines(buf_str(&b)));
    buf_drop(&b);
    buf_drop(&add);
}

void sproto_link(str text, str url, struct buf *out) {
    if (url.len == 0 || text.len == 0) {
        if (text.len == 0) {
            buf_put(out, url);
            return;
        }
        sproto_plain(text, out);
        return;
    }
    buf_put_byte(out, '[');
    sproto_link_text(text, out);
    buf_put(out, STR("]("));
    buf_put(out, url);
    buf_put_byte(out, ')');
}

void sproto_code(str s, struct buf *out) {
    buf_put_byte(out, '`');
    for (size_t i = 0; i < s.len; i++) {
        buf_put_byte(out, s.ptr[i] == '`' ? '\'' : s.ptr[i]);
    }
    buf_put_byte(out, '`');
}
