// Applying a job's event to the PR whose head it ran on (AGT-44), and the state an open PR's checks
// give it. A job page is read through what Go's url.Parse makes of its path (the Rust's gourl).
#include "internal.h"

// ---- Go's url.Parse, as far as the path it gives (gourl.rs)

enum url_mode {
    URL_PATH,
    URL_HOST,
    URL_ZONE,
    URL_FRAGMENT,
};

static bool is_digit(char c) {
    return c >= '0' && c <= '9';
}

static bool is_alpha(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

static bool is_hex(char c) {
    return is_digit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

static unsigned unhex(char c) {
    if (is_digit(c)) {
        return (unsigned)(c - '0');
    }
    if (c >= 'a' && c <= 'f') {
        return (unsigned)(c - 'a' + 10);
    }
    if (c >= 'A' && c <= 'F') {
        return (unsigned)(c - 'A' + 10);
    }
    return 0;
}

static bool one_of(char c, const char *set) {
    for (size_t i = 0; set[i] != 0; i++) {
        if (set[i] == c) {
            return true;
        }
    }
    return false;
}

static bool host_ok(unsigned char c) {
    return is_alpha((char)c) || is_digit((char)c) || (c != 0 && one_of((char)c, "-_.~!$&'()*+,;=:[]<>\""));
}

// Go's unescape in mode: s with its %XX decoded, appended to out (nullptr to check alone); false
// for what Go refuses. The bytes are kept as they decode, where the Rust made them UTF-8 lossily.
static bool unescape(str s, enum url_mode mode, struct buf *out) {
    for (size_t i = 0; i < s.len;) {
        unsigned char c = (unsigned char)s.ptr[i];
        if (c == '%') {
            if (i + 2 >= s.len || !is_hex(s.ptr[i + 1]) || !is_hex(s.ptr[i + 2])) {
                return false;
            }
            bool percent25 = str_eq(str_slice(s, i, 3), STR("%25"));
            if (mode == URL_HOST && unhex(s.ptr[i + 1]) < 8 && !percent25) {
                return false;
            }
            if (mode == URL_ZONE) {
                unsigned v = unhex(s.ptr[i + 1]) << 4 | unhex(s.ptr[i + 2]);
                if (!percent25 && v != ' ' && !host_ok((unsigned char)v)) {
                    return false;
                }
            }
            i += 3;
            continue;
        }
        if ((mode == URL_HOST || mode == URL_ZONE) && c < 0x80 && !host_ok(c)) {
            return false;
        }
        i++;
    }
    if (out == nullptr) {
        return true;
    }
    for (size_t i = 0; i < s.len;) {
        if (s.ptr[i] == '%') {
            buf_put_byte(out, (char)(unhex(s.ptr[i + 1]) << 4 | unhex(s.ptr[i + 2])));
            i += 3;
        } else {
            buf_put_byte(out, s.ptr[i]);
            i++;
        }
    }
    return true;
}

// Go's getScheme: whether raw has one (has false and rest all of raw when it has none); false
// for a URL Go refuses ("missing protocol scheme").
static bool get_scheme(str raw, bool *has, str *rest) {
    *has = false;
    *rest = raw;
    for (size_t i = 0; i < raw.len; i++) {
        char c = raw.ptr[i];
        if (is_alpha(c)) {
            continue;
        }
        if (is_digit(c) || c == '+' || c == '-' || c == '.') {
            if (i == 0) {
                return true;
            }
            continue;
        }
        if (c == ':') {
            if (i == 0) {
                return false;
            }
            *has = true;
            *rest = str_slice(raw, i + 1, raw.len - i - 1);
            return true;
        }
        return true;
    }
    return true;
}

static bool valid_optional_port(str port) {
    if (port.len == 0) {
        return true;
    }
    if (port.ptr[0] != ':') {
        return false;
    }
    for (size_t i = 1; i < port.len; i++) {
        if (!is_digit(port.ptr[i])) {
            return false;
        }
    }
    return true;
}

// Where the last sep in s is, s.len for none.
static size_t last_index(str s, char sep) {
    for (size_t i = s.len; i > 0; i--) {
        if (s.ptr[i - 1] == sep) {
            return i - 1;
        }
    }
    return s.len;
}

static bool parse_host(str host) {
    if (host.len > 0 && host.ptr[0] == '[') {
        str stripped = str_slice(host, 1, host.len - 1);
        size_t close = last_index(stripped, ']');
        if (close == stripped.len) {
            return false;
        }
        size_t i = close + 1;
        if (!valid_optional_port(str_slice(host, i + 1, host.len - i - 1))) {
            return false;
        }
        str inside = str_slice(host, 0, i + 1);
        size_t z = str_find(inside, STR("%25"));
        if (z < inside.len) {
            return unescape(str_slice(inside, 0, z), URL_HOST, nullptr) &&
                   unescape(str_slice(inside, z, inside.len - z), URL_ZONE, nullptr);
        }
        return unescape(inside, URL_HOST, nullptr);
    }
    size_t colon = last_index(host, ':');
    if (colon < host.len && !valid_optional_port(str_slice(host, colon, host.len - colon))) {
        return false;
    }
    return unescape(host, URL_HOST, nullptr);
}

static bool valid_userinfo(str s) {
    for (size_t i = 0; i < s.len; i++) {
        unsigned char r = (unsigned char)s.ptr[i];
        if (!(is_alpha((char)r) || is_digit((char)r) || r >= 0x80 || one_of((char)r, "-._:~!$&'()*+,;=%@"))) {
            return false;
        }
    }
    return true;
}

static bool parse_authority(str authority) {
    size_t at = last_index(authority, '@');
    str host = authority;
    if (at < authority.len) {
        host = str_slice(authority, at + 1, authority.len - at - 1);
    }
    if (!parse_host(host)) {
        return false;
    }
    if (at < authority.len) {
        str userinfo = str_slice(authority, 0, at);
        if (!valid_userinfo(userinfo)) {
            return false;
        }
        str user;
        str pass;
        bool has = sproto_cut(userinfo, STR(":"), &user, &pass);
        if (!unescape(user, URL_PATH, nullptr) || (has && !unescape(pass, URL_PATH, nullptr))) {
            return false;
        }
    }
    return true;
}

// Go's url.Parse(raw).Path appended to out, or false where Go fails to parse raw.
static bool url_path(str raw, struct buf *out) {
    str u;
    str frag;
    (void)sproto_cut(raw, STR("#"), &u, &frag);
    for (size_t i = 0; i < u.len; i++) {
        unsigned char c = (unsigned char)u.ptr[i];
        if (c < 0x20 || c == 0x7f) {
            return false;
        }
    }
    if (sproto_is(u, "*")) {
        if (!unescape(frag, URL_FRAGMENT, nullptr)) {
            return false;
        }
        buf_put(out, STR("*"));
        return true;
    }
    bool scheme;
    str rest;
    if (!get_scheme(u, &scheme, &rest)) {
        return false;
    }
    size_t marks = 0;
    for (size_t i = 0; i < rest.len; i++) {
        marks += rest.ptr[i] == '?' ? 1 : 0;
    }
    if (rest.len > 0 && rest.ptr[rest.len - 1] == '?' && marks == 1) {
        rest.len--;
    } else {
        str query;
        (void)sproto_cut(rest, STR("?"), &rest, &query);
    }
    bool slash = rest.len > 0 && rest.ptr[0] == '/';
    if (!slash) {
        if (scheme) {
            return unescape(frag, URL_FRAGMENT, nullptr);
        }
        str segment;
        str after;
        (void)sproto_cut(rest, STR("/"), &segment, &after);
        if (str_find(segment, STR(":")) < segment.len) {
            return false;
        }
    }
    bool two = rest.len >= 2 && rest.ptr[0] == '/' && rest.ptr[1] == '/';
    bool three = two && rest.len >= 3 && rest.ptr[2] == '/';
    if ((scheme || !three) && two) {
        str after = str_slice(rest, 2, rest.len - 2);
        size_t i = str_find(after, STR("/"));
        if (!parse_authority(str_slice(after, 0, i))) {
            return false;
        }
        rest = str_slice(after, i, after.len - i);
    }
    struct buf path;
    buf_init(&path, alloc_heap());
    bool ok = unescape(rest, URL_PATH, &path) && unescape(frag, URL_FRAGMENT, nullptr);
    if (ok) {
        buf_put(out, buf_str(&path));
    }
    buf_drop(&path);
    return ok;
}

// ---- job pages

static bool digits(str s) {
    if (s.len == 0) {
        return false;
    }
    for (size_t i = 0; i < s.len; i++) {
        if (!is_digit(s.ptr[i])) {
            return false;
        }
    }
    return true;
}

// The path's job page, appended to out, or nothing where it names none.
static void match_job_page(str p, struct buf *out) {
    if (p.len == 0 || p.ptr[0] != '/') {
        return;
    }
    str rest = str_slice(p, 1, p.len - 1);
    // Its parts split at each slash, at most ten looked at (a job page and its attempt).
    str parts[11];
    size_t count = 0;
    for (;;) {
        str part;
        str after;
        bool more = sproto_cut(rest, STR("/"), &part, &after);
        if (count == 11) {
            return;
        }
        parts[count++] = part;
        if (!more) {
            break;
        }
        rest = after;
    }
    if (count < 7) {
        return;
    }
    bool ok = parts[0].len > 0 && parts[1].len > 0 && sproto_is(parts[2], "actions") && sproto_is(parts[3], "runs") &&
              digits(parts[4]) && sproto_is(parts[5], "jobs") && digits(parts[6]);
    if (!ok) {
        return;
    }
    size_t tail = count - 7;
    bool tail_ok = tail == 0 || (tail == 1 && parts[7].len == 0) ||
                   ((tail == 2 || (tail == 3 && parts[9].len == 0)) && sproto_is(parts[7], "attempt") &&
                    digits(parts[8]));
    if (!tail_ok) {
        return;
    }
    for (size_t i = 0; i < 7; i++) {
        buf_put_byte(out, '/');
        buf_put(out, parts[i]);
    }
}

void sproto_job_path(str page, struct buf *out) {
    struct buf path;
    buf_init(&path, alloc_heap());
    if (!url_path(page, &path)) {
        buf_clear(&path);
        buf_put(&path, page);
    }
    match_job_page(buf_str(&path), out);
    buf_drop(&path);
}

bool sproto_apply_job(struct sproto_note *n, const struct sproto_job_event *j, int64_t at) {
    struct buf path;
    struct buf other;
    buf_init(&path, alloc_heap());
    buf_init(&other, alloc_heap());
    sproto_job_path(buf_str(&j->url), &path);
    bool applied = false;
    for (size_t i = 0; path.len > 0 && i < n->checks.len; i++) {
        struct sproto_check *c = &n->checks.items[i];
        buf_clear(&other);
        sproto_job_path(buf_str(&c->url), &other);
        if (!str_eq(buf_str(&other), buf_str(&path))) {
            continue;
        }
        str status = buf_str(&j->status);
        str state = STR("");
        if (sproto_is(status, "waiting") || sproto_is(status, "blocked")) {
            state = STR(SPROTO_CHECK_WAITING);
            c->started = 0;
            c->took = 0;
        } else if (sproto_is(status, "running")) {
            if (!sproto_is(buf_str(&c->state), SPROTO_CHECK_RUNNING) || c->started == 0) {
                state = STR(SPROTO_CHECK_RUNNING);
                c->started = at;
                c->took = 0;
            }
        } else if (sproto_is(status, "success") || sproto_is(status, "failure") || sproto_is(status, "cancelled")) {
            state = STR(SPROTO_CHECK_FAILED);
            if (sproto_is(status, "success")) {
                state = STR(SPROTO_CHECK_PASSED);
            } else if (sproto_is(status, "cancelled") && c->started == 0) {
                state = STR(SPROTO_CHECK_NEVER_RAN);
            }
            if (c->started > 0 && at >= c->started) {
                c->took = at - c->started;
            }
            c->started = 0;
        } else if (sproto_is(status, "skipped")) {
            state = STR(SPROTO_CHECK_SKIPPED);
            c->started = 0;
            c->took = 0;
        } else {
            break;
        }
        if (state.len > 0) {
            buf_clear(&c->state);
            buf_put(&c->state, state);
        }
        applied = true;
        break;
    }
    buf_drop(&other);
    buf_drop(&path);
    return applied;
}

bool sproto_ci_state(const struct sproto_note *n, struct buf *state, struct buf *detail) {
    int64_t pending = 0;
    int64_t failing = 0;
    for (size_t i = 0; i < n->checks.len; i++) {
        str s = buf_str(&n->checks.items[i].state);
        if (sproto_is(s, SPROTO_CHECK_WAITING) || sproto_is(s, SPROTO_CHECK_RUNNING)) {
            pending++;
        } else if (sproto_is(s, SPROTO_CHECK_FAILED) || sproto_is(s, SPROTO_CHECK_NEVER_RAN)) {
            failing++;
        }
    }
    str d = buf_str(&n->detail);
    size_t at = str_find(d, STR(" \xC2\xB7 "));
    str rest = str_slice(d, at, d.len - at);
    if (pending > 0) {
        buf_put(state, STR("CI running"));
        buf_format(detail, "%lld check(s) pending%.*s", (long long)pending, (int)rest.len, rest.ptr);
        return false;
    }
    if (failing > 0) {
        buf_put(state, STR("CI failed"));
        buf_format(detail, "%lld check(s) failed%.*s", (long long)failing, (int)rest.len, rest.ptr);
        return false;
    }
    buf_put(state, buf_str(&n->state));
    buf_put(detail, d);
    return true;
}
