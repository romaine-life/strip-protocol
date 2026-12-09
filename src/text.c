// What Go's strings and path packages do that the strip's words rest on, as Go does it (the
// Rust's gostr.rs), and the tables the notices and posts are made of (notice.rs's add_row and
// table).
#include "internal.h"

bool sproto_is(str s, const char *literal) {
    return str_eq(s, str_from(literal));
}

void sproto_set(struct buf *b, struct allocator *a, str s) {
    if (b->a == nullptr) {
        buf_init(b, a);
    }
    buf_clear(b);
    buf_put(b, s);
}

bool sproto_cut(str s, str sep, str *before, str *after) {
    size_t at = str_find(s, sep);
    if (at >= s.len) {
        *before = s;
        *after = str_slice(s, s.len, 0);
        return false;
    }
    *before = str_slice(s, 0, at);
    *after = str_slice(s, at + sep.len, s.len - at - sep.len);
    return true;
}

str sproto_path_base(str p) {
    if (p.len == 0) {
        return STR(".");
    }
    while (p.len > 0 && p.ptr[p.len - 1] == '/') {
        p.len--;
    }
    if (p.len == 0) {
        return STR("/");
    }
    size_t i = p.len;
    while (i > 0 && p.ptr[i - 1] != '/') {
        i--;
    }
    return str_slice(p, i, p.len - i);
}

// The character at s[*i] (UTF-8), *i moved past it; U+FFFD for a byte that starts none, which
// moves one byte.
static uint32_t next_rune(str s, size_t *i) {
    unsigned char c = (unsigned char)s.ptr[*i];
    size_t need = 0;
    uint32_t r = 0;
    if (c < 0x80) {
        *i += 1;
        return c;
    }
    if ((c & 0xE0) == 0xC0) {
        need = 1;
        r = c & 0x1Fu;
    } else if ((c & 0xF0) == 0xE0) {
        need = 2;
        r = c & 0x0Fu;
    } else if ((c & 0xF8) == 0xF0) {
        need = 3;
        r = c & 0x07u;
    } else {
        *i += 1;
        return 0xFFFD;
    }
    if (*i + need >= s.len) {
        *i += 1;
        return 0xFFFD;
    }
    for (size_t k = 1; k <= need; k++) {
        unsigned char d = (unsigned char)s.ptr[*i + k];
        if ((d & 0xC0) != 0x80) {
            *i += 1;
            return 0xFFFD;
        }
        r = (r << 6) | (d & 0x3Fu);
    }
    *i += need + 1;
    return r;
}

// Rust's char::is_whitespace: Unicode's White_Space.
static bool is_space(uint32_t r) {
    return (r >= 0x09 && r <= 0x0D) || r == 0x20 || r == 0x85 || r == 0xA0 || r == 0x1680 ||
           (r >= 0x2000 && r <= 0x200A) || r == 0x2028 || r == 0x2029 || r == 0x202F || r == 0x205F || r == 0x3000;
}

str sproto_trim(str s) {
    size_t start = 0;
    while (start < s.len) {
        size_t i = start;
        if (!is_space(next_rune(s, &i))) {
            break;
        }
        start = i;
    }
    size_t end = s.len;
    while (end > start) {
        // The last character's start: back over continuation bytes.
        size_t from = end - 1;
        while (from > start && ((unsigned char)s.ptr[from] & 0xC0) == 0x80) {
            from--;
        }
        size_t i = from;
        if (!is_space(next_rune(s, &i)) || i != end) {
            break;
        }
        end = from;
    }
    return str_slice(s, start, end - start);
}

str sproto_first_line(str s) {
    str before;
    str after;
    (void)sproto_cut(sproto_trim(s), STR("\n"), &before, &after);
    return before;
}

void sproto_one_line(str s, struct buf *out) {
    bool word = false;
    bool any = false;
    size_t i = 0;
    while (i < s.len) {
        size_t from = i;
        uint32_t r = next_rune(s, &i);
        if (r == '\r') {
            continue;
        }
        if (is_space(r)) {
            word = false;
            continue;
        }
        if (!word && any) {
            buf_put_byte(out, ' ');
        }
        word = true;
        any = true;
        buf_put(out, str_slice(s, from, i - from));
    }
}

void sproto_cut_width(str s, size_t width, struct buf *out) {
    size_t count = 0;
    for (size_t i = 0; i < s.len;) {
        (void)next_rune(s, &i);
        count++;
    }
    if (count <= width) {
        buf_put(out, s);
        return;
    }
    size_t keep = width > 0 ? width - 1 : 0;
    size_t i = 0;
    for (size_t n = 0; n < keep && i < s.len; n++) {
        (void)next_rune(s, &i);
    }
    str head = str_slice(s, 0, i);
    while (head.len > 0 && head.ptr[head.len - 1] == ' ') {
        head.len--;
    }
    buf_put(out, head);
    buf_put(out, STR("\xE2\x80\xA6"));
}

// Each byte of s, or what pairs maps it to: a Go strings.NewReplacer of single ASCII characters.
static void replace_bytes(str s, const char *from, const char *const *to, struct buf *out) {
    for (size_t i = 0; i < s.len; i++) {
        size_t k = 0;
        while (from[k] != 0 && from[k] != s.ptr[i]) {
            k++;
        }
        if (from[k] != 0) {
            buf_put(out, str_from(to[k]));
        } else {
            buf_put_byte(out, s.ptr[i]);
        }
    }
}

void sproto_table_cell(str s, struct buf *out) {
    static const char *const to[] = {"\\|"};
    replace_bytes(s, "|", to, out);
}

void sproto_link_text(str s, struct buf *out) {
    static const char *const to[] = {"\\\\", "\\[", "\\]"};
    replace_bytes(s, "\\[]", to, out);
}

void sproto_plain(str s, struct buf *out) {
    static const char *const to[] = {"\\\\", "\\`", "\\*", "\\_", "\\[", "\\]", "\\<"};
    replace_bytes(s, "\\`*_[]<", to, out);
}

void sproto_short(str s, size_t n, struct buf *out) {
    if (s.len <= n) {
        buf_put(out, s);
        return;
    }
    // A character boundary is any byte that isn't a continuation byte.
    if (((unsigned char)s.ptr[n] & 0xC0) != 0x80) {
        buf_put(out, str_slice(s, 0, n));
        return;
    }
    size_t start = n;
    while (start > 0 && ((unsigned char)s.ptr[start] & 0xC0) == 0x80) {
        start--;
    }
    buf_put(out, str_slice(s, 0, start));
    for (size_t k = start; k < n; k++) {
        buf_put(out, STR("\xEF\xBF\xBD"));
    }
}

void sproto_go_quote(str s, struct buf *out) {
    buf_put_byte(out, '"');
    size_t i = 0;
    while (i < s.len) {
        size_t from = i;
        uint32_t r = next_rune(s, &i);
        unsigned char c = (unsigned char)s.ptr[from];
        bool broken = r == 0xFFFD && !(i - from == 3 && str_eq(str_slice(s, from, 3), STR("\xEF\xBF\xBD")));
        if (broken) {
            buf_format(out, "\\x%02x", c);
            continue;
        }
        switch (r) {
        case '"':
            buf_put(out, STR("\\\""));
            continue;
        case '\\':
            buf_put(out, STR("\\\\"));
            continue;
        case '\a':
            buf_put(out, STR("\\a"));
            continue;
        case '\b':
            buf_put(out, STR("\\b"));
            continue;
        case '\f':
            buf_put(out, STR("\\f"));
            continue;
        case '\n':
            buf_put(out, STR("\\n"));
            continue;
        case '\r':
            buf_put(out, STR("\\r"));
            continue;
        case '\t':
            buf_put(out, STR("\\t"));
            continue;
        case '\v':
            buf_put(out, STR("\\v"));
            continue;
        default:
            break;
        }
        if (r < 0x20 || r == 0x7F) {
            buf_format(out, "\\x%02x", (unsigned)r);
        } else if (r >= 0x80 && r < 0xA0) {
            buf_format(out, "\\u%04x", (unsigned)r);
        } else {
            buf_put(out, str_slice(s, from, i - from));
        }
    }
    buf_put_byte(out, '"');
}

void sproto_json_string(str s, struct buf *out) {
    struct decl_json_writer w;
    decl_json_writer_init(&w, out, decl_json_compact);
    decl_json_string(&w, s);
}

void sproto_table_row(struct buf *out, str key, str value) {
    struct buf cell;
    buf_init(&cell, alloc_heap());
    sproto_table_cell(value, &cell);
    buf_put(out, STR("| "));
    buf_put(out, key);
    buf_put(out, STR(" | "));
    sproto_one_line(buf_str(&cell), out);
    buf_put(out, STR(" |\n"));
    buf_drop(&cell);
}

void sproto_table(struct buf *out, const struct sproto_row *rows, size_t count) {
    buf_put(out, STR("| | |\n|---|---|\n"));
    for (size_t i = 0; i < count; i++) {
        sproto_table_row(out, rows[i].key, rows[i].value);
    }
}

void sproto_rows_push(struct sproto_rows *rows, str key, str value) {
    struct sproto_owned_row *r = DECL_PUSH(*rows, rows->a);
    buf_init(&r->key, rows->a);
    buf_init(&r->value, rows->a);
    buf_put(&r->key, key);
    buf_put(&r->value, value);
}

void sproto_rows_add(struct sproto_rows *rows, str key, str value) {
    value = sproto_trim(value);
    if (value.len > 0) {
        sproto_rows_push(rows, key, value);
    }
}

void sproto_rows_table(struct buf *out, const struct sproto_rows *rows) {
    buf_put(out, STR("| | |\n|---|---|\n"));
    for (size_t i = 0; i < rows->len; i++) {
        sproto_table_row(out, buf_str(&rows->items[i].key), buf_str(&rows->items[i].value));
    }
}

void sproto_rows_drop(struct sproto_rows *rows) {
    for (size_t i = 0; i < rows->len; i++) {
        buf_drop(&rows->items[i].key);
        buf_drop(&rows->items[i].value);
    }
    if (rows->items != nullptr) {
        ALLOC_DROP(rows->a, rows->items, rows->cap);
    }
    *rows = (struct sproto_rows){0};
}
