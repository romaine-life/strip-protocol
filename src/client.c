// The client: calls over strip-owner's socket, starting it where this process may; a call whose
// connection drops, as when strip-owner restarts under it, waits for it to listen again
// (awaiting.c) and asks again (AGT-88); holds last as long as their connection (AHT-69).
#include "internal.h"

// ---- what answers in this process, and the settings tests change

static struct platform_mutex state_lock = PLATFORM_MUTEX_INIT;
static const struct sproto_local *local_answers;
static struct sproto_settings settings;
static bool settings_set;

void sproto_use_local(const struct sproto_local *local) {
    platform_mutex_lock(&state_lock);
    local_answers = local;
    platform_mutex_unlock(&state_lock);
}

static const struct sproto_local *local_now(void) {
    platform_mutex_lock(&state_lock);
    const struct sproto_local *l = local_answers;
    platform_mutex_unlock(&state_lock);
    return l;
}

// The settings with each one left out its default.
static struct sproto_settings settings_now(void) {
    platform_mutex_lock(&state_lock);
    struct sproto_settings s = settings_set ? settings : (struct sproto_settings){0};
    platform_mutex_unlock(&state_lock);
    if (s.await_owner == nullptr) {
        s.await_owner = sproto_await_owner;
    }
    if (s.await_by_host == nullptr) {
        s.await_by_host = sproto_await_through_host;
    }
    if (s.restart_within_ms == 0) {
        s.restart_within_ms = 120000;
    }
    if (s.own_level == nullptr) {
        s.own_level = platform_own_integrity;
    }
    return s;
}

void sproto_set_settings(const struct sproto_settings *s) {
    platform_mutex_lock(&state_lock);
    settings_set = s != nullptr;
    settings = s != nullptr ? *s : (struct sproto_settings){0};
    platform_mutex_unlock(&state_lock);
}

uint64_t sproto_restart_within_ms(void) {
    return settings_now().restart_within_ms;
}

void sproto_set_restart_within_ms(uint64_t ms) {
    platform_mutex_lock(&state_lock);
    settings.restart_within_ms = ms;
    settings_set = true;
    platform_mutex_unlock(&state_lock);
}

// ---- Go's Duration.String

// v's last prec digits as a fraction, trailing zeros dropped, written backwards into text before
// *w; v without them.
static uint64_t frac(char *text, size_t *w, uint64_t v, int prec) {
    bool print = false;
    for (int i = 0; i < prec; i++) {
        uint64_t digit = v % 10;
        print = print || digit != 0;
        if (print) {
            text[--*w] = (char)('0' + digit);
        }
        v /= 10;
    }
    if (print) {
        text[--*w] = '.';
    }
    return v;
}

static void integer(char *text, size_t *w, uint64_t v) {
    if (v == 0) {
        text[--*w] = '0';
        return;
    }
    while (v > 0) {
        text[--*w] = (char)('0' + v % 10);
        v /= 10;
    }
}

void sproto_go_duration(int64_t nanoseconds, struct buf *out) {
    char text[32];
    size_t w = sizeof text;
    uint64_t u = (uint64_t)nanoseconds;
    bool negative = nanoseconds < 0;
    if (negative) {
        u = 0 - u;
    }
    if (u < UINT64_C(1000000000)) {
        int prec = 0;
        text[--w] = 's';
        if (u == 0) {
            buf_put(out, STR("0s"));
            return;
        }
        if (u < 1000) {
            text[--w] = 'n';
        } else if (u < 1000000) {
            prec = 3;
            text[--w] = '\xB5';
            text[--w] = '\xC2';
        } else {
            prec = 6;
            text[--w] = 'm';
        }
        u = frac(text, &w, u, prec);
        integer(text, &w, u);
    } else {
        text[--w] = 's';
        u = frac(text, &w, u, 9);
        integer(text, &w, u % 60);
        u /= 60;
        if (u > 0) {
            text[--w] = 'm';
            integer(text, &w, u % 60);
            u /= 60;
            if (u > 0) {
                text[--w] = 'h';
                integer(text, &w, u);
            }
        }
    }
    if (negative) {
        text[--w] = '-';
    }
    for (size_t i = w; i < sizeof text; i++) {
        buf_put_byte(out, text[i]);
    }
}

static void say_duration_ms(uint64_t ms, struct buf *out) {
    sproto_go_duration((int64_t)(ms * UINT64_C(1000000)), out);
}

// ---- one connection and its exchange

// A connection to strip-owner, with the deadline its exchange runs to (0 for none).
struct conn {
    struct platform_stream stream;
    uint64_t deadline;
};

STATUS enum status sproto_dial_socket(str path, struct platform_stream *out, struct error *err) {
    struct error os;
    if (platform_unix_connect(path, out, &os) != status_ok) {
        str why = error_text(&os);
        error_set(err, "dial unix %.*s: connect: %.*s", (int)path.len, path.ptr, (int)why.len, why.ptr);
        return status_failed;
    }
    return status_ok;
}

// The milliseconds left before the deadline: 0 for none; false once it has passed.
static bool remaining(const struct conn *c, uint64_t *ms) {
    *ms = 0;
    if (c->deadline == 0) {
        return true;
    }
    uint64_t now = platform_timer_ms();
    if (now >= c->deadline) {
        return false;
    }
    *ms = c->deadline - now;
    return true;
}

// How an exchange failed: its words, and whether the connection ended under it.
struct failure {
    struct error text;
    bool dropped;
};

// The wording of a failed read or write on the socket, as Go's net.OpError has it.
static void op_text(struct failure *f, const char *op, str path, enum platform_stream_failure why, const struct error *os) {
    f->dropped = why == platform_stream_dropped;
    if (why == platform_stream_timed_out) {
        error_set(&f->text, "%s unix ->%.*s: i/o timeout", op, (int)path.len, path.ptr);
        return;
    }
#ifdef _WIN32
    const char *call = op[0] == 'r' ? "wsarecv" : "wsasend";
#else
    const char *call = op;
#endif
    str words = error_text(os);
    error_set(&f->text, "%s unix ->%.*s: %s: %.*s", op, (int)path.len, path.ptr, call, (int)words.len, words.ptr);
}

// The request's line: its method and its params where they are JSON (none otherwise), as Go's
// Encoder writes it.
static void request_line(str method, str params, struct buf *out) {
    struct sproto_request r = {0};
    if (params.len > 0) {
        struct buf text;
        struct error ignored;
        buf_init(&text, alloc_heap());
        buf_put(&text, STR("{\"params\":"));
        buf_put(&text, params);
        buf_put_byte(&text, '}');
        if (decl_json_read(&sproto_request_decl, buf_str(&text), &r, alloc_heap(), &ignored) != status_ok) {
            r = (struct sproto_request){0};
        }
        buf_drop(&text);
    }
    sproto_set(&r.method, alloc_heap(), method);
    decl_json_write(&sproto_request_decl, &r, decl_json_compact, out);
    buf_put_byte(out, '\n');
    decl_drop(&sproto_request_decl, &r);
}

static bool blank(str s) {
    for (size_t i = 0; i < s.len; i++) {
        if (s.ptr[i] != ' ' && s.ptr[i] != '\t' && s.ptr[i] != '\r' && s.ptr[i] != '\n') {
            return false;
        }
    }
    return true;
}

// Reads the first JSON value strip-owner answers with into r. A value that doesn't read is waited
// on until a line of it has come, as an answer is one line.
static bool read_answer(struct conn *c, str path, struct sproto_response *r, struct failure *f) {
    struct allocator *heap = alloc_heap();
    struct buf got;
    buf_init(&got, heap);
    enum { CHUNK = 64 << 10 };
    char *chunk = ALLOC(heap, char, CHUNK);
    bool ok = false;
    for (;;) {
        str text = buf_str(&got);
        if (!blank(text)) {
            size_t used = 0;
            bool found = false;
            *r = (struct sproto_response){0};
            if (decl_json_read_next(&sproto_response_decl, text, r, &used, &found, heap, &f->text) == status_ok &&
                found) {
                ok = true;
                break;
            }
            if (str_find(text, STR("\n")) < text.len) {
                f->dropped = false;
                break;
            }
        }
        uint64_t ms;
        size_t n = 0;
        enum platform_stream_failure why = platform_stream_other;
        struct error os;
        if (!remaining(c, &ms)) {
            op_text(f, "read", path, platform_stream_timed_out, nullptr);
            break;
        }
        if (platform_stream_read_within(c->stream, chunk, CHUNK, ms, &n, &why, &os) != status_ok) {
            op_text(f, "read", path, why, &os);
            break;
        }
        if (n == 0) {
            error_set(&f->text, "%s", blank(text) ? "EOF" : "unexpected EOF");
            f->dropped = true;
            break;
        }
        buf_put(&got, (str){chunk, n});
    }
    ALLOC_DROP(heap, chunk, CHUNK);
    buf_drop(&got);
    return ok;
}

// Sends one request on c and reads its answer into r, within timeout_ms when it isn't 0. *sent
// says whether strip-owner can have read the whole request, and so acted on it.
static bool exchange(struct conn *c, uint64_t timeout_ms, str method, str params, struct sproto_response *r,
                     bool *sent, struct failure *f) {
    if (timeout_ms != 0) {
        c->deadline = platform_timer_ms() + timeout_ms;
    }
    struct buf path;
    struct buf line;
    buf_init(&path, alloc_heap());
    buf_init(&line, alloc_heap());
    sproto_socket_path(&path);
    request_line(method, params, &line);
    uint64_t ms;
    size_t n = 0;
    enum platform_stream_failure why = platform_stream_other;
    struct error os;
    bool ok = false;
    if (!remaining(c, &ms)) {
        op_text(f, "write", buf_str(&path), platform_stream_timed_out, nullptr);
        *sent = false;
    } else if (platform_stream_write_within(c->stream, buf_str(&line), ms, &n, &why, &os) != status_ok) {
        // Without its closing brace strip-owner can't have decoded the request.
        op_text(f, "write", buf_str(&path), why, &os);
        *sent = n + 1 >= line.len;
    } else {
        *sent = true;
        ok = read_answer(c, buf_str(&path), r, f);
    }
    buf_drop(&line);
    buf_drop(&path);
    return ok;
}

// ---- reaching the owner

// Reaches the owner. When none answers it waits for one to listen, up to within_ms (0: as long as
// it takes), then dials once. A caller at Medium integrity or above has the world start one
// (await_owner). One below, a Claude session's tools on Windows, never starts one, which would run
// at Low too: it asks its own claude-harness host to wait for it.
STATUS static enum status reach(uint64_t within_ms, struct platform_stream *out, struct error *err) {
    struct buf path;
    buf_init(&path, alloc_heap());
    sproto_socket_path(&path);
    str p = buf_str(&path);
    struct error ignored;
    enum status s = status_ok;
    if (sproto_dial_socket(p, out, &ignored) == status_ok) {
        buf_drop(&path);
        return status_ok;
    }
    struct sproto_settings now = settings_now();
    if (now.own_level() < PLATFORM_INTEGRITY_MEDIUM) {
        struct error e;
        if (now.await_by_host(within_ms, &e) != status_ok) {
            str why = error_text(&e);
            error_set(err, "strip-owner isn't answering at %.*s: %.*s", (int)p.len, p.ptr, (int)why.len, why.ptr);
            s = status_failed;
        }
    } else if (now.await_owner(within_ms, err) != status_ok) {
        s = status_failed;
    }
    if (s == status_ok) {
        struct error e;
        if (sproto_dial_socket(p, out, &e) != status_ok) {
            str why = error_text(&e);
            error_set(err, "strip-owner said it listens, yet isn't answering at %.*s: %.*s", (int)p.len, p.ptr,
                      (int)why.len, why.ptr);
            s = status_failed;
        }
    }
    buf_drop(&path);
    return s;
}

// Every method strip-owner takes a second time as it took the first (redial.go).
static bool repeatable(str method) {
    static const char *const methods[] = {"mark",         "wait",    "wake",          "landing", "conversation",
                                          "pr",           "ci",      "account-reading", "note",  "land",
                                          "own",          "remote-wait", "continue",  "account", "changed",
                                          "check-hold",   "hold"};
    for (size_t i = 0; i < sizeof methods / sizeof methods[0]; i++) {
        if (sproto_is(method, methods[i])) {
            return true;
        }
    }
    return false;
}

// The mark request for a wait's repo: its params, the repo's JSON string.
static void wait_as_mark(str params, struct buf *out) {
    struct sproto_wait_request w = {0};
    struct error ignored;
    if (decl_json_read(&sproto_wait_request_decl, params, &w, alloc_heap(), &ignored) != status_ok) {
        w = (struct sproto_wait_request){0};
    }
    sproto_json_string(buf_str(&w.repo), out);
    decl_drop(&sproto_wait_request_decl, &w);
}

// A mark's answer as a wait's: the repo's seq, as r's result.
STATUS static enum status mark_as_wait(struct sproto_response *r, struct error *err) {
    struct sproto_mark m = {0};
    str result = r->result.some ? buf_str(&r->result.value) : STR("");
    if (decl_json_read(&sproto_mark_decl, result, &m, alloc_heap(), err) != status_ok) {
        return status_failed;
    }
    if (!r->result.some) {
        buf_init(&r->result.value, alloc_heap());
        r->result.some = true;
    }
    buf_clear(&r->result.value);
    buf_format(&r->result.value, "%llu", (unsigned long long)m.seq);
    decl_drop(&sproto_mark_decl, &m);
    return status_ok;
}

// Asks strip-owner method over its socket and returns its answer (r, the caller's to drop) with
// the connection still open (out), for a hold. When no owner answers it waits for one within
// timeout_ms; after_drop is a caller whose connection has already dropped, which waits within
// restart_within instead. A call with no timeout, a wake's wait, waits as long as it takes, after
// a drop too: it lasts until there is something to tell.
STATUS enum status sproto_dial(uint64_t timeout_ms, str method, str params, bool after_drop,
                               struct sproto_response *r, struct platform_stream *out, struct error *err) {
    struct allocator *heap = alloc_heap();
    uint64_t until = platform_timer_ms();
    struct buf drop;
    struct buf ask;
    struct buf ask_params;
    buf_init(&drop, heap);
    buf_init(&ask, heap);
    buf_init(&ask_params, heap);
    bool dropped = false;
    if (after_drop) {
        until = platform_timer_ms() + sproto_restart_within_ms();
        buf_put(&drop, STR("its connection had dropped"));
        dropped = true;
    }
    buf_put(&ask, method);
    buf_put(&ask_params, params);
    enum status s = status_failed;
    for (;;) {
        struct conn c = {0};
        struct error e;
        enum status reached;
        if (!dropped || timeout_ms == 0) {
            reached = reach(timeout_ms, &c.stream, &e);
        } else {
            uint64_t now = platform_timer_ms();
            if (until > now) {
                reached = reach(until - now, &c.stream, &e);
            } else {
                error_set(&e, "the time allowed passed");
                reached = status_failed;
            }
        }
        if (reached != status_ok) {
            if (dropped) {
                struct buf within;
                buf_init(&within, heap);
                say_duration_ms(sproto_restart_within_ms(), &within);
                str why = error_text(&e);
                error_set(err,
                          "strip-owner's connection dropped during %.*s (%.*s), and it didn't answer again within "
                          "%.*s, as it does after a restart: %.*s",
                          (int)method.len, method.ptr, (int)drop.len, drop.ptr, (int)within.len, within.ptr,
                          (int)why.len, why.ptr);
                buf_drop(&within);
            } else {
                *err = e;
            }
            break;
        }
        bool sent = false;
        struct failure f = {0};
        if (exchange(&c, timeout_ms, buf_str(&ask), buf_str(&ask_params), r, &sent, &f)) {
            if (r->error.len > 0) {
                platform_stream_close(&c.stream);
                error_set(err, "%.*s", (int)r->error.len, r->error.ptr);
                decl_drop(&sproto_response_decl, r);
                break;
            }
            if (!str_eq(buf_str(&ask), method) && mark_as_wait(r, err) != status_ok) {
                platform_stream_close(&c.stream);
                decl_drop(&sproto_response_decl, r);
                break;
            }
            *out = c.stream;
            s = status_ok;
            break;
        }
        platform_stream_close(&c.stream);
        str text = error_text(&f.text);
        if (!f.dropped) {
            error_set(err, "strip-owner didn't answer %.*s: %.*s", (int)method.len, method.ptr, (int)text.len,
                      text.ptr);
            break;
        }
        if (sent && !repeatable(method)) {
            error_set(err,
                      "strip-owner's connection dropped after it was asked %.*s (%.*s), as when it restarts, so "
                      "whether it did it is unknown; %.*s isn't asked twice, since a second could do it again or be "
                      "refused: look at what it was for before running it again",
                      (int)method.len, method.ptr, (int)text.len, text.ptr, (int)method.len, method.ptr);
            break;
        }
        if (!dropped) {
            until = platform_timer_ms() + sproto_restart_within_ms();
        }
        dropped = true;
        buf_clear(&drop);
        buf_put(&drop, text);
        if (sent && sproto_is(method, "wait")) {
            buf_clear(&ask);
            buf_put(&ask, STR("mark"));
            buf_clear(&ask_params);
            wait_as_mark(params, &ask_params);
        }
    }
    buf_drop(&ask_params);
    buf_drop(&ask);
    buf_drop(&drop);
    return s;
}

// ---- the calls

STATUS enum status sproto_call_json(uint64_t timeout_ms, str method, str params, struct buf *result,
                                    bool *has_result, struct error *err) {
    *has_result = false;
    const struct sproto_local *l = local_now();
    if (l != nullptr) {
        if (l->dispatch(l->context, method, params, result, err) != status_ok) {
            return status_failed;
        }
        *has_result = true;
        return status_ok;
    }
    struct sproto_response r = {0};
    struct platform_stream stream;
    if (sproto_dial(timeout_ms, method, params, false, &r, &stream, err) != status_ok) {
        return status_failed;
    }
    platform_stream_close(&stream);
    if (r.result.some) {
        buf_put(result, buf_str(&r.result.value));
        *has_result = true;
    }
    decl_drop(&sproto_response_decl, &r);
    return status_ok;
}

// Go's json.Unmarshal(result, out): no result, Go's nil RawMessage, fails as an empty text does.
STATUS static enum status fill_out(str result, bool has_result, const struct decl_type *type, void *out, struct allocator *a,
                        struct error *err) {
    if (!has_result || blank(result)) {
        error_set(err, "unexpected end of JSON input");
        return status_failed;
    }
    return decl_json_read(type, result, out, a, err);
}

STATUS enum status sproto_call_for(uint64_t timeout_ms, str method, str params, const struct decl_type *out_type,
                                   void *out, struct allocator *a, struct error *err) {
    struct buf result;
    buf_init(&result, alloc_heap());
    bool has = false;
    enum status s = sproto_call_json(timeout_ms, method, params, &result, &has, err);
    if (s == status_ok && out_type != nullptr) {
        s = fill_out(buf_str(&result), has, out_type, out, a, err);
    }
    buf_drop(&result);
    return s;
}

STATUS enum status sproto_call(str method, str params, const struct decl_type *out_type, void *out,
                               struct allocator *a, struct error *err) {
    return sproto_call_for(SPROTO_CALL_TIMEOUT_MS, method, params, out_type, out, a, err);
}

// A JSON string's text, through a record holding it (null reads as "", as Go's does).
#define SPROTO_TEXT(X) X(string, text, "t")
DECL_RECORD(sproto_text_value, SPROTO_TEXT);
DECL_DESCRIBE(sproto_text_value, SPROTO_TEXT, .defaulted = true, .null_empty = true);

STATUS enum status sproto_wait_wake(str session, struct buf *text, struct error *err) {
    struct buf params;
    buf_init(&params, alloc_heap());
    sproto_json_string(session, &params);
    struct sproto_response r = {0};
    struct platform_stream stream;
    enum status s = sproto_dial(0, STR("wake"), buf_str(&params), false, &r, &stream, err);
    buf_drop(&params);
    if (s != status_ok) {
        return s;
    }
    platform_stream_close(&stream);
    str result = r.result.some ? buf_str(&r.result.value) : STR("");
    if (!r.result.some || blank(result)) {
        error_set(err, "unexpected end of JSON input");
        s = status_failed;
    } else {
        struct buf wrapped;
        buf_init(&wrapped, alloc_heap());
        buf_put(&wrapped, STR("{\"t\":"));
        buf_put(&wrapped, result);
        buf_put_byte(&wrapped, '}');
        struct sproto_text_value v = {0};
        s = decl_json_read(&sproto_text_value_decl, buf_str(&wrapped), &v, alloc_heap(), err);
        if (s == status_ok) {
            buf_put(text, buf_str(&v.text));
        }
        decl_drop(&sproto_text_value_decl, &v);
        buf_drop(&wrapped);
    }
    decl_drop(&sproto_response_decl, &r);
    return s;
}

// ---- holds

// A hold over the socket: the connection that holds it now, whether its caller let it go, and
// who still refers to it (the keeper and the caller's release; the last frees it).
struct held {
    struct platform_mutex lock;
    struct platform_stream stream;
    bool let_go;
    int refs;
    struct buf params;
};

static void held_unref(struct held *h) {
    platform_mutex_lock(&h->lock);
    bool last = --h->refs == 0;
    platform_mutex_unlock(&h->lock);
    if (last) {
        buf_drop(&h->params);
        platform_mutex_finish(&h->lock);
        ALLOC_DROP(alloc_heap(), h, 1);
    }
}

static void let_go(void *context) {
    struct held *h = context;
    platform_mutex_lock(&h->lock);
    h->let_go = true;
    if (h->stream.socket != -1) {
        platform_stream_shutdown(h->stream);
    }
    platform_mutex_unlock(&h->lock);
    held_unref(h);
}

// Holds again each time the connection ends while the caller still holds, until a hold fails.
static void keep(void *arg) {
    struct held *h = arg;
    char chunk[4096];
    for (;;) {
        platform_mutex_lock(&h->lock);
        struct platform_stream stream = h->stream;
        platform_mutex_unlock(&h->lock);
        for (;;) {
            size_t n = 0;
            struct error ignored;
            if (platform_stream_read(stream, chunk, sizeof chunk, &n, &ignored) != status_ok || n == 0) {
                break;
            }
        }
        platform_mutex_lock(&h->lock);
        bool done = h->let_go;
        platform_mutex_unlock(&h->lock);
        struct sproto_response r = {0};
        struct platform_stream next = {.socket = -1};
        struct error ignored;
        if (!done && sproto_dial(SPROTO_CALL_TIMEOUT_MS, STR("hold"), buf_str(&h->params), true, &r, &next,
                                 &ignored) == status_ok) {
            decl_drop(&sproto_response_decl, &r);
        } else {
            done = true;
        }
        platform_mutex_lock(&h->lock);
        platform_stream_close(&h->stream);
        if (h->let_go) {
            done = true;
            platform_stream_close(&next);
        }
        h->stream = next;
        platform_mutex_unlock(&h->lock);
        if (done) {
            break;
        }
    }
    held_unref(h);
}

STATUS enum status sproto_hold(str session, str label, struct sproto_release *release, struct error *err) {
    *release = (struct sproto_release){0};
    struct allocator *heap = alloc_heap();
    struct sproto_hold_request h = {0};
    buf_init(&h.session, heap);
    buf_init(&h.label, heap);
    buf_put(&h.session, session);
    buf_put(&h.label, label);
    const struct sproto_local *l = local_now();
    if (l != nullptr) {
        *release = l->hold(l->context, &h);
        decl_drop(&sproto_hold_request_decl, &h);
        return status_ok;
    }
    struct held *held = ALLOC_ZEROED(heap, struct held, 1);
    platform_mutex_init(&held->lock);
    buf_init(&held->params, heap);
    decl_json_write(&sproto_hold_request_decl, &h, decl_json_compact, &held->params);
    decl_drop(&sproto_hold_request_decl, &h);
    struct sproto_response r = {0};
    if (sproto_dial(SPROTO_CALL_TIMEOUT_MS, STR("hold"), buf_str(&held->params), false, &r, &held->stream, err) !=
        status_ok) {
        held->refs = 1;
        held_unref(held);
        return status_failed;
    }
    decl_drop(&sproto_response_decl, &r);
    held->refs = 2;
    struct platform_thread *t;
    if (platform_thread_start(keep, held, 0, "strip hold", &t, err) != status_ok) {
        platform_stream_close(&held->stream);
        held->refs = 1;
        held_unref(held);
        return status_failed;
    }
    platform_thread_detach(t);
    *release = (struct sproto_release){.release = let_go, .context = held};
    return status_ok;
}

void sproto_release_call(struct sproto_release *release) {
    if (release->release != nullptr) {
        release->release(release->context);
    }
    *release = (struct sproto_release){0};
}
