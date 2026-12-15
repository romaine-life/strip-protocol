// Calls, holds and wakes on an owner in this process, going and coming again under its callers as
// strip-owner's restart does. The owner is a stand-in; where a test waits it waits on what the
// owner does, and every wait is bounded.
#include "sproto.h"

#include <test_harness.h>
#include <platform.h>
#include <stdatomic.h>

#define B(b) buf_str(&(b))
#define SOON_MS 10000u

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

// ---- the stand-in owner

struct owner {
    struct platform_mutex lock;
    struct platform_cond moved;
    bool open;               // "hang" may return
    bool ended;              // told that it goes
    int asked, holds, wakes; // calls answered, and what is held or waits now
    struct buf last;         // the last hold's or wake's "session label"
    struct sproto_wake_to to;
    struct platform_app *app; // whose heap the last call allocated from
    struct platform_queue *heard; // an int for each call, hold and wake
};

static void owner_init(struct owner *o) {
    *o = (struct owner){.last = fresh(), .heard = platform_queue_new(alloc_heap(), sizeof(int))};
    platform_mutex_init(&o->lock);
    platform_cond_init(&o->moved);
}

static void owner_drop(struct owner *o) {
    EXPECT_EQ(o->holds, 0);
    EXPECT_EQ(o->wakes, 0);
    platform_queue_unref(o->heard);
    platform_cond_finish(&o->moved);
    platform_mutex_finish(&o->lock);
    buf_drop(&o->last);
}

static void heard(struct owner *o) {
    int one = 1;
    (void)platform_queue_send(o->heard, &one);
}

static void hears(struct owner *o) {
    int one;
    if (platform_queue_recv_ms(o->heard, &one, SOON_MS) != platform_recv_got) {
        fault("the owner heard nothing");
    }
}

// "hang" waits until opened, "wait" until the owner goes, "refuse" fails, and anything else answers
// its params.
STATUS static enum status owner_dispatch(void *context, str method, str params, struct buf *result,
                                         struct error *err) {
    struct owner *o = context;
    heard(o);
    platform_mutex_lock(&o->lock);
    o->asked++;
    o->app = platform_app_current();
    while ((str_eq(method, STR("hang")) && !o->open) || (str_eq(method, STR("wait")) && !o->ended)) {
        platform_cond_wait(&o->moved, &o->lock);
    }
    platform_mutex_unlock(&o->lock);
    if (str_eq(method, STR("refuse"))) {
        error_set(err, "a PR record needs its URL");
        return status_failed;
    }
    buf_put(result, params);
    return status_ok;
}

static void owner_unhold(void *context) {
    struct owner *o = context;
    platform_mutex_lock(&o->lock);
    o->holds--;
    platform_mutex_unlock(&o->lock);
}

static struct sproto_release owner_hold(void *context, const struct sproto_hold_request *h) {
    struct owner *o = context;
    platform_mutex_lock(&o->lock);
    o->holds++;
    buf_clear(&o->last);
    buf_format(&o->last, "%.*s %.*s", (int)h->session.len, h->session.ptr, (int)h->label.len, h->label.ptr);
    platform_mutex_unlock(&o->lock);
    heard(o);
    return (struct sproto_release){.release = owner_unhold, .context = o};
}

static void owner_unwake(void *context) {
    struct owner *o = context;
    platform_mutex_lock(&o->lock);
    o->wakes--;
    platform_mutex_unlock(&o->lock);
}

static struct sproto_release owner_wake(void *context, str session, const struct sproto_wake_to *to) {
    struct owner *o = context;
    platform_mutex_lock(&o->lock);
    o->wakes++;
    o->to = *to;
    buf_clear(&o->last);
    buf_put(&o->last, session);
    platform_mutex_unlock(&o->lock);
    heard(o);
    return (struct sproto_release){.release = owner_unwake, .context = o};
}

static void owner_end(void *context) {
    struct owner *o = context;
    platform_mutex_lock(&o->lock);
    o->ended = true;
    platform_cond_broadcast(&o->moved);
    platform_mutex_unlock(&o->lock);
}

static void owner_open(struct owner *o) {
    platform_mutex_lock(&o->lock);
    o->open = true;
    platform_cond_broadcast(&o->moved);
    platform_mutex_unlock(&o->lock);
}

static int count(struct owner *o, const int *of) {
    platform_mutex_lock(&o->lock);
    int n = *of;
    platform_mutex_unlock(&o->lock);
    return n;
}

static void serve(struct owner *o) {
    struct sproto_local local = {
        .dispatch = owner_dispatch, .hold = owner_hold, .wake = owner_wake, .end = owner_end, .context = o};
    sproto_use_local(&local);
}

// ---- the test's stand-in for the world, which says when an owner serves

static struct platform_queue *awaited; // an int for each caller that came to wait
static struct platform_queue *up;      // an int for each caller to let on

STATUS static enum status await_told(uint64_t within_ms, struct error *err) {
    int one = 1;
    (void)platform_queue_send(awaited, &one);
    if (platform_queue_recv_ms(up, &one, within_ms == 0 ? SOON_MS : within_ms) != platform_recv_got) {
        error_set(err, "strip-owner didn't start serving");
        return status_failed;
    }
    return status_ok;
}

static void world_begin(void) {
    awaited = platform_queue_new(alloc_heap(), sizeof(int));
    up = platform_queue_new(alloc_heap(), sizeof(int));
    sproto_set_settings(&(struct sproto_settings){.await_owner = await_told});
}

static void world_end(void) {
    sproto_set_settings(nullptr);
    platform_queue_unref(awaited);
    platform_queue_unref(up);
}

static void caller_awaits(void) {
    int one;
    CHECK(platform_queue_recv_ms(awaited, &one, SOON_MS) == platform_recv_got);
}

static void say_up(void) {
    int one = 1;
    CHECK(platform_queue_send(up, &one));
}

// ---- a call on a thread of its own

struct call {
    const char *method;
    const char *params;
    uint64_t timeout_ms;
    bool wake;
    enum status status;
    struct error err;
    struct buf result;
    struct platform_queue *done;
    struct platform_thread *thread;
};

static void call_run(void *arg) {
    struct call *c = arg;
    bool has = false;
    c->status = c->wake ? sproto_wait_wake(str_from(c->params), &c->result, &c->err)
                        : sproto_call_json(c->timeout_ms, str_from(c->method), str_from(c->params), &c->result, &has,
                                           &c->err);
    int one = 1;
    (void)platform_queue_send(c->done, &one);
}

static void call_start(struct call *c) {
    c->result = fresh();
    c->done = platform_queue_new(alloc_heap(), sizeof(int));
    struct error err;
    must(platform_thread_start(call_run, c, 0, "call", &c->thread, &err), &err);
}

static bool call_ended(struct call *c, uint64_t ms) {
    int one;
    return platform_queue_recv_ms(c->done, &one, ms) == platform_recv_got;
}

static void call_drop(struct call *c) {
    platform_thread_join(c->thread);
    platform_queue_unref(c->done);
    buf_drop(&c->result);
}

// ---- the tests

TEST(a_call_is_answered_by_the_owner_here) {
    struct owner o;
    owner_init(&o);
    EXPECT(!sproto_owner_serves());
    serve(&o);
    EXPECT(sproto_owner_serves());
    struct sproto_mark m = {0};
    struct error err;
    must(sproto_call(STR("mark"), STR("{\"Seq\":7,\"Listening\":true}"), &sproto_mark_decl, &m, alloc_heap(), &err),
         &err);
    EXPECT_EQ(m.seq, 7);
    EXPECT(m.listening);
    decl_drop(&sproto_mark_decl, &m);
    EXPECT(sproto_call(STR("refuse"), STR("null"), nullptr, nullptr, alloc_heap(), &err) != status_ok);
    EXPECT_STR_EQ(error_text(&err), STR("a PR record needs its URL"));
    EXPECT_EQ(o.asked, 2);
    sproto_use_local(nullptr);
    EXPECT(!sproto_owner_serves());
    owner_drop(&o);
}

// The method allocates from the owner's app's heap, and its answer is the caller's own copy.
TEST(an_answer_crosses_to_the_callers_heap) {
    struct platform_app *owners = nullptr;
    struct platform_app *callers = nullptr;
    struct error err;
    must(platform_app_new("owner", 0, &owners, &err), &err);
    must(platform_app_new("caller", 0, &callers, &err), &err);
    platform_app_enter(owners);
    struct owner o;
    owner_init(&o);
    serve(&o);
    platform_app_enter(callers);
    struct buf got = fresh();
    struct allocator *mine = got.a;
    bool has = false;
    must(sproto_call_json(SOON_MS, STR("echo"), STR("\"hello\""), &got, &has, &err), &err);
    EXPECT(has);
    EXPECT_STR_EQ(B(got), STR("\"hello\""));
    EXPECT(got.a == mine);
    EXPECT(platform_app_current() == callers);
    buf_drop(&got);
    struct sproto_release release;
    must(sproto_hold(STR("s1"), STR("wp wait A-1"), &release, &err), &err);
    sproto_release_call(&release);
    EXPECT(platform_app_current() == callers);
    platform_app_enter(owners);
    sproto_use_local(nullptr);
    EXPECT(o.app == owners);
    owner_drop(&o);
    // Nothing of the calls is left in either heap.
    EXPECT_EQ(platform_app_counts(callers).live, 0);
    EXPECT_EQ(platform_app_counts(owners).live, 0);
    platform_app_enter(nullptr);
}

// A caller whose time runs out goes; the method finishes, and the owner isn't let go before it has.
TEST(a_call_out_of_time_leaves_its_method_to_finish) {
    struct owner o;
    owner_init(&o);
    serve(&o);
    struct buf got = fresh();
    bool has = false;
    struct error err;
    EXPECT(sproto_call_json(50, STR("hang"), STR("null"), &got, &has, &err) != status_ok);
    EXPECT_STR_EQ(error_text(&err), STR("strip-owner didn't answer hang within 50ms"));
    EXPECT(!has && got.len == 0);
    owner_open(&o);
    sproto_use_local(nullptr);
    buf_drop(&got);
    owner_drop(&o);
}

static void take_down(void *arg) {
    sproto_use_local(nullptr);
    int one = 1;
    (void)platform_queue_send(arg, &one);
}

// An owner that stops answers the calls inside it first: a wait returns, another finishes.
TEST(an_owner_that_stops_finishes_the_calls_inside_it) {
    world_begin();
    struct owner first;
    owner_init(&first);
    serve(&first);
    struct call wait = {.method = "wait", .params = "7", .timeout_ms = SOON_MS};
    struct call hang = {.method = "hang", .params = "8", .timeout_ms = SOON_MS};
    call_start(&wait);
    call_start(&hang);
    hears(&first);
    hears(&first);
    struct platform_queue *down = platform_queue_new(alloc_heap(), sizeof(int));
    struct platform_thread *t;
    struct error err;
    must(platform_thread_start(take_down, down, 0, "take down", &t, &err), &err);
    CHECK(call_ended(&wait, SOON_MS));
    must(wait.status, &wait.err);
    EXPECT_STR_EQ(B(wait.result), STR("7"));
    EXPECT(!sproto_owner_serves());
    // One that comes now isn't the going owner's: it waits for the next.
    struct call late = {.method = "echo", .params = "9", .timeout_ms = SOON_MS};
    call_start(&late);
    caller_awaits();
    int one;
    EXPECT(platform_queue_recv_ms(down, &one, 50) == platform_recv_timeout);
    owner_open(&first);
    CHECK(call_ended(&hang, SOON_MS));
    must(hang.status, &hang.err);
    EXPECT_STR_EQ(B(hang.result), STR("8"));
    platform_thread_join(t);
    EXPECT_EQ(first.asked, 2);
    owner_drop(&first);

    struct owner second;
    owner_init(&second);
    serve(&second);
    say_up();
    CHECK(call_ended(&late, SOON_MS));
    must(late.status, &late.err);
    EXPECT_STR_EQ(B(late.result), STR("9"));
    sproto_use_local(nullptr);
    EXPECT_EQ(second.asked, 1);
    owner_drop(&second);
    call_drop(&late);
    call_drop(&hang);
    call_drop(&wait);
    platform_queue_unref(down);
    world_end();
}

// A method may end the owner it is inside, as stop does, and is still answered.
STATUS static enum status stop_dispatch(void *context, str method, str params, struct buf *result,
                                        struct error *err) {
    (void)context;
    (void)method;
    (void)params;
    (void)err;
    sproto_local_end();
    buf_put(result, STR("null"));
    return status_ok;
}

TEST(a_method_ends_its_own_owner) {
    struct sproto_local local = {.dispatch = stop_dispatch};
    sproto_use_local(&local);
    struct error err;
    must(sproto_call(STR("stop"), STR("null"), nullptr, nullptr, alloc_heap(), &err), &err);
    EXPECT(!sproto_owner_serves());
    sproto_use_local(nullptr);
}

TEST(a_caller_with_no_owner_fails_with_why) {
    world_begin();
    struct buf got = fresh();
    bool has = false;
    struct error err;
    EXPECT(sproto_call_json(50, STR("changed"), STR("null"), &got, &has, &err) != status_ok);
    EXPECT_STR_EQ(error_text(&err), STR("strip-owner didn't start serving"));
    // Told one serves that isn't here.
    say_up();
    EXPECT(sproto_call_json(SOON_MS, STR("changed"), STR("null"), &got, &has, &err) != status_ok);
    EXPECT_CONTAINS(error_text(&err), "isn't in this process");
    struct sproto_release release;
    say_up();
    EXPECT(sproto_hold(STR("s1"), STR("label"), &release, &err) != status_ok);
    EXPECT(release.release == nullptr);
    EXPECT(sproto_hold(STR(""), STR("label"), &release, &err) != status_ok);
    EXPECT_STR_EQ(error_text(&err), STR("a hold needs a session and a label"));
    buf_drop(&got);
    world_end();
}

// A tool's hold is held again on the owner that comes back, and let go there.
TEST(a_hold_is_held_again_after_a_restart) {
    struct owner first;
    struct owner second;
    owner_init(&first);
    owner_init(&second);
    serve(&first);
    struct sproto_release release;
    struct error err;
    must(sproto_hold(STR("s1"), STR("pull-request watch r#1"), &release, &err), &err);
    EXPECT_EQ(count(&first, &first.holds), 1);
    sproto_use_local(nullptr);
    EXPECT_EQ(count(&first, &first.holds), 0);
    serve(&second);
    EXPECT_EQ(count(&second, &second.holds), 1);
    EXPECT_STR_EQ(B(second.last), STR("s1 pull-request watch r#1"));
    sproto_release_call(&release);
    EXPECT_EQ(count(&second, &second.holds), 0);
    sproto_use_local(nullptr);

    // Let go while no owner serves, it isn't held on the next.
    serve(&first);
    must(sproto_hold(STR("s1"), STR("label"), &release, &err), &err);
    sproto_use_local(nullptr);
    sproto_release_call(&release);
    serve(&second);
    EXPECT_EQ(count(&second, &second.holds), 0);
    sproto_use_local(nullptr);
    owner_drop(&second);
    owner_drop(&first);
}

// A pr-wake hook's wait lasts over a restart, and ends with the next owner's word.
TEST(a_wake_wait_survives_a_restart) {
    struct owner first;
    struct owner second;
    owner_init(&first);
    owner_init(&second);
    serve(&first);
    struct call c = {.wake = true, .params = "s1"};
    call_start(&c);
    hears(&first);
    sproto_use_local(nullptr);
    EXPECT_EQ(first.wakes, 0);
    EXPECT(!call_ended(&c, 50));
    serve(&second);
    hears(&second);
    EXPECT_STR_EQ(B(second.last), STR("s1"));
    EXPECT(second.to.told(second.to.context, STR("wake up")));
    CHECK(call_ended(&c, SOON_MS));
    must(c.status, &c.err);
    EXPECT_STR_EQ(B(c.result), STR("wake up"));
    call_drop(&c);
    sproto_use_local(nullptr);
    owner_drop(&second);
    owner_drop(&first);
}

static void churn(void *arg) {
    atomic_bool *stop = arg;
    while (!atomic_load(stop)) {
        struct sproto_release release;
        struct error err;
        // An owner that went again as soon as it was up fails these, which is their answer.
        (void)sproto_hold(STR("s1"), STR("label"), &release, &err);
        (void)sproto_call(STR("echo"), STR("null"), nullptr, nullptr, alloc_heap(), &err);
        sproto_release_call(&release);
    }
}

// The churn's word that an owner serves.
STATUS static enum status await_serves(uint64_t within_ms, struct error *err) {
    (void)within_ms;
    (void)err;
    while (!sproto_owner_serves()) {
        platform_retry_pause_ms(1);
    }
    return status_ok;
}

// Callers come and go while owners do: nothing stays held, and nothing is used after it went.
TEST(callers_come_and_go_while_owners_do) {
    sproto_set_settings(&(struct sproto_settings){.await_owner = await_serves});
    struct owner o;
    owner_init(&o);
    atomic_bool stop = false;
    struct platform_thread *threads[4];
    struct error err;
    serve(&o);
    for (size_t i = 0; i < 4; i++) {
        must(platform_thread_start(churn, &stop, 0, "churn", &threads[i], &err), &err);
    }
    for (size_t i = 0; i < 50; i++) {
        hears(&o);
        struct sproto_local local = {
            .dispatch = owner_dispatch, .hold = owner_hold, .wake = owner_wake, .context = &o};
        sproto_use_local(&local); // the one before is taken down first
    }
    atomic_store(&stop, true);
    for (size_t i = 0; i < 4; i++) {
        platform_thread_join(threads[i]);
    }
    sproto_use_local(nullptr);
    owner_drop(&o);
    sproto_set_settings(nullptr);
}
