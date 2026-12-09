// house: os
// redial_test.go, as the Rust carried it over (tests_redial.rs): a fake strip-owner on the test's
// own socket, stopped and started again under calls as a restart does. Where the Rust slept for
// the fake to turn, these wait on what it does: its accept stopped and joined, each request it
// hears queued for the test.
#include "sproto.h"

#include <ammon_test.h>
#include <stdatomic.h>

#include "../src/internal.h"

#define B(b) buf_str(&(b))

static struct buf fresh(void) {
    struct buf b;
    buf_init(&b, alloc_heap());
    return b;
}

static void must(enum status s, const struct error *err) {
    if (s != status_ok) {
        fault("%s", err->text);
    }
}

// ---- the test's socket and its stand-in for the world's signal

// How many times a test's owner has started listening, and the signal that it has: the test's
// stand-in for the world's channel strip-owner serve signals.
static struct platform_mutex listened_lock = PLATFORM_MUTEX_INIT;
static struct platform_cond listened;
static uint64_t listens;

static void say_duration(uint64_t ms, struct buf *out) {
    sproto_go_duration((int64_t)(ms * UINT64_C(1000000)), out);
}

// The test's await_owner: one already listening is answered at once, as the world's subscription
// and the check after it do; otherwise it waits to be told, up to within_ms (0: as long as it
// takes).
STATUS static enum status told_when_listening(uint64_t within_ms, struct error *err) {
    platform_mutex_lock(&listened_lock);
    uint64_t before = listens;
    struct buf path = fresh();
    sproto_socket_path(&path);
    struct platform_stream probe;
    struct error ignored;
    enum status s = status_ok;
    if (sproto_dial_socket(B(path), &probe, &ignored) == status_ok) {
        platform_stream_close(&probe);
    } else {
        uint64_t until = platform_timer_ms() + within_ms;
        while (listens == before) {
            if (within_ms == 0) {
                platform_cond_wait(&listened, &listened_lock);
                continue;
            }
            uint64_t now = platform_timer_ms();
            if (now >= until || !platform_cond_wait_ms(&listened, &listened_lock, until - now)) {
                if (listens != before) {
                    break;
                }
                struct buf d = fresh();
                say_duration(within_ms, &d);
                error_set(err, "strip-owner didn't start listening within %.*s", (int)d.len, d.ptr);
                buf_drop(&d);
                s = status_failed;
                break;
            }
        }
    }
    buf_drop(&path);
    platform_mutex_unlock(&listened_lock);
    return s;
}

STATUS static enum status no_host(uint64_t within_ms, struct error *err) {
    (void)within_ms;
    error_set(err, "the test has no host");
    return status_failed;
}

static uint32_t medium(void) {
    return PLATFORM_INTEGRITY_MEDIUM;
}

static uint32_t low(void) {
    return PLATFORM_INTEGRITY_LOW;
}

// The test's own state folder (XDG_STATE_HOME), with strip-owner never started for real and a
// restart allowance of within_ms.
struct test_socket {
    struct buf base;
};

static void test_socket(struct test_socket *t, uint64_t within_ms) {
    static atomic_int n;
    platform_cond_init(&listened);
    t->base = fresh();
    struct buf tmp = fresh();
    platform_temp_dir(&tmp);
    struct buf name = fresh();
    buf_format(&name, "strip-protocol-test-%u-%d", (unsigned)platform_process_id(), atomic_fetch_add(&n, 1));
    platform_path_join(&t->base, B(tmp), B(name));
    platform_env_set(platform_env_xdg_state, B(t->base));
    struct buf dir = fresh();
    sproto_dir(&dir);
    struct error err;
    must(platform_dir_create_all(B(dir), &err), &err);
    sproto_set_settings(&(struct sproto_settings){
        .await_owner = told_when_listening,
        .await_by_host = no_host,
        .restart_within_ms = within_ms,
        .own_level = medium,
    });
    buf_drop(&dir);
    buf_drop(&name);
    buf_drop(&tmp);
}

static void test_socket_drop(struct test_socket *t) {
    sproto_set_settings(nullptr);
    struct buf dir = fresh();
    sproto_dir(&dir);
    struct error ignored;
    (void)platform_dir_remove(B(dir), &ignored);
    (void)platform_dir_remove(B(t->base), &ignored);
    platform_env_remove(platform_env_xdg_state);
    buf_drop(&dir);
    buf_drop(&t->base);
    platform_cond_finish(&listened);
}

// ---- the fake owner

struct owner;

// What the owner does with a request it heard on stream: answer it, drop it, or keep it open.
typedef void (*answer_fn)(struct owner *o, struct platform_stream stream, const struct sproto_request *r);

struct heard {
    struct buf method;
    struct buf params;
};

struct owner {
    struct platform_unix_listener listener;
    struct platform_thread *accepting;
    answer_fn answer;
    atomic_bool stopped;
    atomic_int once;
    struct platform_mutex lock;
    struct {
        struct allocator *a;
        struct heard *items;
        size_t len;
        size_t cap;
    } asked;
    struct {
        struct allocator *a;
        struct platform_stream *items;
        size_t len;
        size_t cap;
    } conns;
    struct {
        struct allocator *a;
        struct platform_thread **items;
        size_t len;
        size_t cap;
    } handlers;
    struct platform_queue *heard; // size_t: an index into asked
};

struct handling {
    struct owner *o;
    struct platform_stream stream;
};

// Reads one request from stream, as Go's json.Decoder reads its first value.
static bool read_request(struct platform_stream stream, struct sproto_request *r) {
    struct buf got = fresh();
    char chunk[4096];
    bool ok = false;
    for (;;) {
        size_t used = 0;
        bool found = false;
        struct error ignored;
        *r = (struct sproto_request){0};
        if (got.len > 0 && decl_json_read_next(&sproto_request_decl, B(got), r, &used, &found, alloc_heap(),
                                               &ignored) == status_ok &&
            found) {
            ok = true;
            break;
        }
        size_t n = 0;
        if (platform_stream_read(stream, chunk, sizeof chunk, &n, &ignored) != status_ok || n == 0) {
            break;
        }
        buf_put(&got, (str){chunk, n});
    }
    buf_drop(&got);
    return ok;
}

static void handle(void *arg) {
    struct handling *h = arg;
    struct owner *o = h->o;
    struct platform_stream stream = h->stream;
    ALLOC_DROP(alloc_heap(), h, 1);
    struct sproto_request r;
    if (!read_request(stream, &r)) {
        platform_stream_close(&stream);
        return;
    }
    platform_mutex_lock(&o->lock);
    struct heard *a = DECL_PUSH(o->asked, alloc_heap());
    a->method = fresh();
    a->params = fresh();
    buf_put(&a->method, B(r.method));
    if (r.params.some) {
        buf_put(&a->params, B(r.params.value));
    }
    size_t index = o->asked.len - 1;
    *DECL_PUSH(o->conns, alloc_heap()) = stream;
    platform_mutex_unlock(&o->lock);
    (void)platform_queue_send(o->heard, &index);
    o->answer(o, stream, &r);
    decl_drop(&sproto_request_decl, &r);
}

static void accept_loop(void *arg) {
    struct owner *o = arg;
    for (;;) {
        struct platform_stream c;
        struct error ignored;
        if (platform_unix_accept(&o->listener, &c, &ignored) != status_ok) {
            if (atomic_load(&o->stopped)) {
                return;
            }
            continue;
        }
        struct handling *h = ALLOC(alloc_heap(), struct handling, 1);
        *h = (struct handling){o, c};
        struct platform_thread *t;
        struct error err;
        must(platform_thread_start(handle, h, 0, "fake owner request", &t, &err), &err);
        platform_mutex_lock(&o->lock);
        *DECL_PUSH(o->handlers, alloc_heap()) = t;
        platform_mutex_unlock(&o->lock);
    }
}

static struct owner *listen_owner(answer_fn answer) {
    struct owner *o = ALLOC_ZEROED(alloc_heap(), struct owner, 1);
    o->answer = answer;
    platform_mutex_init(&o->lock);
    o->heard = platform_queue_new(alloc_heap(), sizeof(size_t));
    struct buf path = fresh();
    sproto_socket_path(&path);
    struct error err;
    (void)platform_file_remove(B(path), &err);
    must(platform_unix_listen(B(path), &o->listener, &err), &err);
    buf_drop(&path);
    must(platform_thread_start(accept_loop, o, 0, "fake owner", &o->accepting, &err), &err);
    // Listening, it says so, as strip-owner serve signals in its world.
    platform_mutex_lock(&listened_lock);
    listens++;
    platform_cond_broadcast(&listened);
    platform_mutex_unlock(&listened_lock);
    return o;
}

// strip-owner exiting: no listener, and every open connection closed under its caller.
static void owner_stop(struct owner *o) {
    if (atomic_exchange(&o->stopped, true)) {
        return;
    }
    platform_unix_listener_stop(&o->listener);
    platform_thread_join(o->accepting);
    platform_unix_listener_close(&o->listener);
    struct buf path = fresh();
    sproto_socket_path(&path);
    struct error ignored;
    (void)platform_file_remove(B(path), &ignored);
    buf_drop(&path);
    platform_mutex_lock(&o->lock);
    for (size_t i = 0; i < o->conns.len; i++) {
        platform_stream_shutdown(o->conns.items[i]);
    }
    platform_mutex_unlock(&o->lock);
}

static void owner_free(struct owner *o) {
    owner_stop(o);
    // Every handler has read its request or the end of its connection by now.
    for (size_t i = 0; i < o->handlers.len; i++) {
        platform_thread_join(o->handlers.items[i]);
    }
    for (size_t i = 0; i < o->conns.len; i++) {
        platform_stream_close(&o->conns.items[i]);
    }
    for (size_t i = 0; i < o->asked.len; i++) {
        buf_drop(&o->asked.items[i].method);
        buf_drop(&o->asked.items[i].params);
    }
    if (o->asked.items != nullptr) {
        ALLOC_DROP(o->asked.a, o->asked.items, o->asked.cap);
    }
    if (o->conns.items != nullptr) {
        ALLOC_DROP(o->conns.a, o->conns.items, o->conns.cap);
    }
    if (o->handlers.items != nullptr) {
        ALLOC_DROP(o->handlers.a, o->handlers.items, o->handlers.cap);
    }
    platform_queue_unref(o->heard);
    platform_mutex_finish(&o->lock);
    ALLOC_DROP(alloc_heap(), o, 1);
}

static size_t owner_count(struct owner *o, const char *method) {
    platform_mutex_lock(&o->lock);
    size_t n = 0;
    for (size_t i = 0; i < o->asked.len; i++) {
        n += sproto_is(B(o->asked.items[i].method), method) ? 1 : 0;
    }
    platform_mutex_unlock(&o->lock);
    return n;
}

// The next request the owner hears: its method and params, copied into the caller's bufs.
static void wait_for(struct owner *o, struct buf *method, struct buf *params) {
    size_t index;
    if (platform_queue_recv_ms(o->heard, &index, 10000) != platform_recv_got) {
        fault("the owner heard nothing");
    }
    platform_mutex_lock(&o->lock);
    if (method != nullptr) {
        buf_put(method, B(o->asked.items[index].method));
    }
    if (params != nullptr) {
        buf_put(params, B(o->asked.items[index].params));
    }
    platform_mutex_unlock(&o->lock);
}

static void reply(struct platform_stream stream, const char *result) {
    struct buf b = fresh();
    buf_format(&b, "{\"result\":%s}\n", result);
    struct error ignored;
    (void)platform_stream_write_all(stream, B(b), &ignored);
    buf_drop(&b);
}

// Keeps the request open, as a wait does, until the owner stops.
static void hang(struct owner *o, struct platform_stream stream, const struct sproto_request *r) {
    (void)o;
    (void)stream;
    (void)r;
}

// ---- calls on threads of their own, as the Rust's tests spawned them

struct call {
    const char *method;
    const char *params;
    uint64_t timeout_ms;
    bool wake;
    enum status status;
    struct error err;
    struct buf result;
    struct platform_queue *done;
};

static void run_call(void *arg) {
    struct call *c = arg;
    if (c->wake) {
        c->status = sproto_wait_wake(str_from(c->params), &c->result, &c->err);
    } else {
        bool has = false;
        c->status = sproto_call_json(c->timeout_ms, str_from(c->method), str_from(c->params), &c->result, &has, &c->err);
    }
    int one = 1;
    (void)platform_queue_send(c->done, &one);
}

static struct platform_thread *start_call(struct call *c) {
    c->result = fresh();
    c->done = platform_queue_new(alloc_heap(), sizeof(int));
    struct platform_thread *t;
    struct error err;
    must(platform_thread_start(run_call, c, 0, "call", &t, &err), &err);
    return t;
}

// Whether the call ended within ms.
static bool ended_within(struct call *c, uint64_t ms) {
    int one;
    return platform_queue_recv_ms(c->done, &one, ms) == platform_recv_got;
}

static void call_drop(struct call *c, struct platform_thread *t) {
    platform_thread_join(t);
    platform_queue_unref(c->done);
    buf_drop(&c->result);
}

// ---- the tests

static void answer_mark_7(struct owner *o, struct platform_stream stream, const struct sproto_request *r) {
    (void)o;
    if (sproto_is(B(r->method), "mark")) {
        reply(stream, "{\"Seq\":7,\"Listening\":true}");
    }
}

static void answer_mark_2(struct owner *o, struct platform_stream stream, const struct sproto_request *r) {
    (void)o;
    if (sproto_is(B(r->method), "mark")) {
        reply(stream, "{\"Seq\":2,\"Listening\":true}");
    }
}

// A watch's wait survives strip-owner restarting under it: the wait ends with the new owner's
// count, so the watch reads the PR again and waits from there.
TEST(a_wait_survives_a_restart) {
    struct test_socket s;
    test_socket(&s, 10000);
    struct owner *first = listen_owner(answer_mark_7);
    struct sproto_mark m = {0};
    struct error err;
    must(sproto_call(STR("mark"), STR("\"ordos/pr\""), &sproto_mark_decl, &m, alloc_heap(), &err), &err);
    EXPECT_EQ(m.seq, 7);
    wait_for(first, nullptr, nullptr);
    struct call c = {.method = "wait", .params = "{\"Repo\":\"ordos/pr\",\"Seq\":7,\"Seconds\":60}",
                     .timeout_ms = 60000};
    struct platform_thread *t = start_call(&c);
    struct buf method = fresh();
    wait_for(first, &method, nullptr);
    EXPECT_STR_EQ(B(method), STR("wait"));
    owner_stop(first);
    struct owner *second = listen_owner(answer_mark_2);
    CHECK(ended_within(&c, 10000));
    must(c.status, &c.err);
    EXPECT_STR_EQ(B(c.result), STR("2"));
    struct buf params = fresh();
    buf_clear(&method);
    wait_for(second, &method, &params);
    EXPECT_STR_EQ(B(method), STR("mark"));
    EXPECT_STR_EQ(B(params), STR("\"ordos/pr\""));
    buf_drop(&params);
    buf_drop(&method);
    call_drop(&c, t);
    owner_free(second);
    owner_free(first);
    decl_drop(&sproto_mark_decl, &m);
    test_socket_drop(&s);
}

static void answer_wake(struct owner *o, struct platform_stream stream, const struct sproto_request *r) {
    (void)o;
    (void)r;
    reply(stream, "\"wake up\"");
}

// A pr-wake hook's wait is waited again on the owner that comes back.
TEST(a_wake_wait_survives_a_restart) {
    struct test_socket s;
    test_socket(&s, 10000);
    struct owner *first = listen_owner(hang);
    struct call c = {.wake = true, .params = "s1"};
    struct platform_thread *t = start_call(&c);
    wait_for(first, nullptr, nullptr);
    owner_stop(first);
    struct owner *second = listen_owner(answer_wake);
    CHECK(ended_within(&c, 10000));
    must(c.status, &c.err);
    EXPECT_STR_EQ(B(c.result), STR("wake up"));
    call_drop(&c, t);
    owner_free(second);
    owner_free(first);
    test_socket_drop(&s);
}

static void answer_hold(struct owner *o, struct platform_stream stream, const struct sproto_request *r) {
    (void)o;
    (void)r;
    reply(stream, "true");
}

// A tool's hold is held again on the owner that comes back, and let go there.
TEST(a_hold_is_held_again_after_a_restart) {
    struct test_socket s;
    test_socket(&s, 10000);
    struct owner *first = listen_owner(answer_hold);
    struct sproto_release release;
    struct error err;
    must(sproto_hold(STR("s1"), STR("pull-request watch r#1"), &release, &err), &err);
    wait_for(first, nullptr, nullptr);
    owner_stop(first);
    struct owner *second = listen_owner(answer_hold);
    struct buf method = fresh();
    struct buf params = fresh();
    wait_for(second, &method, &params);
    EXPECT_STR_EQ(B(method), STR("hold"));
    EXPECT_STR_EQ(B(params), STR("{\"session\":\"s1\",\"label\":\"pull-request watch r#1\"}"));
    sproto_release_call(&release);
    platform_mutex_lock(&second->lock);
    struct platform_stream held = second->conns.items[0];
    platform_mutex_unlock(&second->lock);
    char byte;
    size_t n = 0;
    enum platform_stream_failure why = platform_stream_other;
    enum status got = platform_stream_read_within(held, &byte, 1, 5000, &n, &why, &err);
    // Released: the new hold's connection ends (its end, or the OS's reset), not its time.
    EXPECT((got == status_ok && n == 0) || (got != status_ok && why != platform_stream_timed_out));
    buf_drop(&params);
    buf_drop(&method);
    owner_free(second);
    owner_free(first);
    test_socket_drop(&s);
}

static void answer_drop(struct owner *o, struct platform_stream stream, const struct sproto_request *r) {
    (void)o;
    (void)r;
    platform_stream_shutdown(stream);
}

// A request that changes something a second time is never asked twice.
TEST(a_state_change_that_drops_is_not_asked_twice) {
    struct test_socket s;
    test_socket(&s, 10000);
    struct owner *o = listen_owner(answer_drop);
    struct error err;
    enum status got =
        sproto_call(STR("give"), STR("{\"note\":{\"repo\":\"ordos/pr\",\"number\":1},\"from\":\"a\",\"to\":\"b\"}"),
                    nullptr, nullptr, alloc_heap(), &err);
    CHECK_NE(got, status_ok);
    EXPECT_CONTAINS(error_text(&err), "give isn't asked twice");
    EXPECT_EQ(owner_count(o, "give"), 1);
    owner_free(o);
    test_socket_drop(&s);
}

// A strip-owner that never comes back fails the call once RestartWithin has passed.
TEST(an_owner_that_never_comes_back_fails_at_the_deadline) {
    struct test_socket s;
    test_socket(&s, 1000);
    struct owner *o = listen_owner(hang);
    uint64_t began = platform_timer_ms();
    struct call c = {.method = "wait", .params = "{\"Repo\":\"ordos/pr\",\"Seq\":1,\"Seconds\":60}",
                     .timeout_ms = 60000};
    struct platform_thread *t = start_call(&c);
    wait_for(o, nullptr, nullptr);
    owner_stop(o);
    CHECK(ended_within(&c, 10000));
    CHECK_NE(c.status, status_ok);
    EXPECT_CONTAINS(error_text(&c.err), "within 1s");
    EXPECT_GE(platform_timer_ms() - began, 1000);
    call_drop(&c, t);
    owner_free(o);
    test_socket_drop(&s);
}

static void answer_drop_then_refuse(struct owner *o, struct platform_stream stream, const struct sproto_request *r) {
    (void)r;
    if (atomic_exchange(&o->once, 1) == 0) {
        platform_stream_shutdown(stream);
        return;
    }
    struct error ignored;
    (void)platform_stream_write_all(stream, STR("{\"error\":\"a PR record needs its URL\"}\n"), &ignored);
}

// An answer is the call's result, an error answer included: after a drop, the refusal the owner
// answers with is returned, and not asked again.
TEST(an_error_answer_is_not_asked_again) {
    struct test_socket s;
    test_socket(&s, 10000);
    struct owner *o = listen_owner(answer_drop_then_refuse);
    struct error err;
    enum status got = sproto_call(STR("note"), STR("{\"repo\":\"ordos/pr\",\"number\":1}"), nullptr, nullptr,
                                  alloc_heap(), &err);
    CHECK_NE(got, status_ok);
    EXPECT_STR_EQ(error_text(&err), STR("a PR record needs its URL"));
    EXPECT_EQ(owner_count(o, "note"), 2);
    owner_free(o);
    test_socket_drop(&s);
}

static void answer_null(struct owner *o, struct platform_stream stream, const struct sproto_request *r) {
    (void)o;
    (void)r;
    reply(stream, "null");
}

// A caller that finds no owner waits to be told it listens and dials once then, never before and
// never again and again (kb ordos-no-polling-between-our-pieces).
TEST(a_caller_waits_to_be_told_the_owner_listens) {
    struct test_socket s;
    test_socket(&s, 10000);
    struct call c = {.method = "changed", .params = "null", .timeout_ms = SPROTO_CALL_TIMEOUT_MS};
    struct platform_thread *t = start_call(&c);
    EXPECT(!ended_within(&c, 300));
    struct owner *o = listen_owner(answer_null);
    CHECK(ended_within(&c, 10000));
    must(c.status, &c.err);
    EXPECT_EQ(owner_count(o, "changed"), 1);
    call_drop(&c, t);
    owner_free(o);
    test_socket_drop(&s);
}

// A caller below Medium integrity, a Claude session's tools, has no host to wait through in the
// C port, and says so (ORD-166).
TEST(a_caller_below_medium_says_it_has_no_host) {
    struct test_socket s;
    test_socket(&s, 10000);
    sproto_set_settings(&(struct sproto_settings){.restart_within_ms = 10000, .own_level = low});
    struct error err;
    CHECK_NE(sproto_call(STR("changed"), STR("null"), nullptr, nullptr, alloc_heap(), &err), status_ok);
    EXPECT_CONTAINS(error_text(&err), "this process runs below Medium integrity");
    test_socket_drop(&s);
}
