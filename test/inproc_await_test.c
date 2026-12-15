// sproto_await_owner in the world's own process (ORD-1004): an app is no world's caller there, so
// it asks on the World it was handed (lang_world_current), named by its socket, and never closes
// it. A copy it started that says it is ready ends the wait; one that never serves in time is
// ended (RoleStop), which answers the wait, and the app's World is still open afterwards. A core in
// the test answers through the door, as entry's world does; no owner serves
// there. Then an app's World ending, and what of its holds and waits ends with it.
#include "sproto.h"

#include <test_harness.h>
#include <language.h>
#include <platform.h>

static void must(enum status s, const struct error *err) {
    if (s != status_ok) {
        fault("%s", err->text);
    }
}

static bool says(str text, const char *part) {
    return str_find(text, str_from(part)) != text.len;
}

// The core: post hands each envelope to the core's thread through its queue and never waits.
struct core {
    struct platform_queue *inbox;
    struct platform_thread *thread;
    struct buf socket;              // the world's socket, as sessions answers socket_path
    bool ready;                     // the copy says ready at once; else it never does
    struct lang_events *events;     // the subscription it holds, until the World goes
    struct lang_envelope *held;     // a RoleWait not yet answered
    int starts, stops, waits;       // read once the core's thread is joined
};

static void core_post(void *ctx, struct lang_envelope *e) {
    struct core *c = ctx;
    CHECK(platform_queue_send(c->inbox, (const void *)&e));
}

static void answer_with(struct lang_envelope *e, void (*set)(struct lang_answer *, void *), void *body) {
    struct lang_answer *answer = lang_new(lang_envelope_allocator(e), &lang_answer_desc);
    set(answer, body);
    lang_envelope_answer(e, answer);
}

static void set_done(struct lang_answer *answer, void *body) {
    lang_answer_set_done(answer, body);
}

static void set_record(struct lang_answer *answer, void *body) {
    lang_answer_set_record(answer, body);
}

static void set_started(struct lang_answer *answer, void *body) {
    lang_answer_set_started(answer, body);
}

static void set_state(struct lang_answer *answer, void *body) {
    lang_answer_set_role_state(answer, body);
}

static void answer_done(struct lang_envelope *e) {
    answer_with(e, set_done, lang_new(lang_envelope_allocator(e), &lang_done_desc));
}

static struct lang_role_state *state_of(struct lang_envelope *e, bool ready) {
    struct allocator *a = lang_envelope_allocator(e);
    struct lang_role_state *s = lang_new(a, &lang_role_state_desc);
    s->ready = ready;
    s->ended = !ready;
    s->exit = ready ? 0 : 1;
    s->how = lang_str_copy(a, ready ? STR("") : STR("stopped"));
    return s;
}

static void answer_socket(struct core *c, struct lang_envelope *e) {
    struct allocator *a = lang_envelope_allocator(e);
    struct lang_record *r = lang_new(a, &lang_record_desc);
    struct lang_field_value *fv = lang_list_push(a, &lang_field_value_desc, &r->values);
    fv->field = lang_new(a, &lang_field_ref_desc);
    lang_field_ref_set_known(fv->field, lang_field_socket_path);
    fv->value = lang_new(a, &lang_value_desc);
    lang_value_set_text(fv->value, lang_str_copy(a, buf_str(&c->socket)));
    answer_with(e, set_record, r);
}

// Answers until the World's last envelope, which has no request.
static void core_run(void *arg) {
    struct core *c = arg;
    for (;;) {
        struct lang_envelope *e = nullptr;
        if (!platform_queue_recv(c->inbox, (void *)&e)) {
            return;
        }
        struct lang_request *r = lang_envelope_request(e);
        if (r == nullptr) {
            lang_envelope_free(e);
            lang_envelope_free(c->held);
            c->held = nullptr;
            lang_events_free(c->events);
            c->events = nullptr;
            return;
        }
        if (lang_request_get_query(r) != nullptr) {
            answer_socket(c, e);
        } else if (lang_request_get_subscribe(r) != nullptr) {
            lang_events_free(c->events);
            c->events = lang_envelope_events(e);
            answer_done(e);
        } else if (lang_request_get_role_start(r) != nullptr) {
            c->starts++;
            struct allocator *a = lang_envelope_allocator(e);
            struct lang_role_instance *in = lang_new(a, &lang_role_instance_desc);
            in->id = 41;
            in->role = lang_str_copy(a, STR("strip-owner"));
            answer_with(e, set_started, in);
        } else if (lang_request_get_role_wait(r) != nullptr) {
            c->waits++;
            if (c->ready) {
                answer_with(e, set_state, state_of(e, true));
            } else {
                c->held = e;
                continue;
            }
        } else if (lang_request_get_role_stop(r) != nullptr) {
            // The copy ends: its wait is answered, then the stop.
            c->stops++;
            if (c->held != nullptr) {
                answer_with(c->held, set_state, state_of(c->held, false));
                lang_envelope_free(c->held);
                c->held = nullptr;
            }
            answer_with(e, set_state, state_of(e, false));
        } else {
            answer_done(e);
        }
        lang_envelope_free(e);
    }
}

// An app's World in process on a core in the test, set as the thread's.
struct app {
    struct core core;
    struct lang_door *door;
    struct lang_world *world;
};

static void app_begin(struct app *t, bool ready) {
    struct error err;
    *t = (struct app){.core = {.ready = ready}};
    buf_init(&t->core.socket, alloc_heap());
    lang_ix_address(STR("stagetest"), &t->core.socket);
    t->core.inbox = platform_queue_new(alloc_heap(), sizeof(struct lang_envelope *));
    must(platform_thread_start(core_run, &t->core, 0, "test core", &t->core.thread, &err), &err);
    t->door = lang_door_new(alloc_heap(), core_post, &t->core);
    struct lang_world_error werr;
    CHECK(lang_world_in_process(alloc_heap(), t->door, &(struct lang_app_caller){.instance = 7}, &t->world, &werr) ==
          status_ok);
    lang_world_set_current(t->world);
}

// The app's World is still open: a request on it is answered.
static bool still_open(struct app *t) {
    struct lang_query q = {0};
    struct lang_record *r = nullptr;
    struct lang_world_error werr;
    bool open = lang_world_query(t->world, &q, &r, &werr) == status_ok;
    lang_free(alloc_heap(), &lang_record_desc, r);
    return open;
}

// The World let go of as entry does when the app's run returns; the core's thread then ends.
static void app_end(struct app *t) {
    lang_world_set_current(nullptr);
    lang_world_free(t->world);
    platform_thread_join(t->core.thread);
    lang_door_free(t->door);
    platform_queue_unref(t->core.inbox);
    buf_drop(&t->core.socket);
}

TEST(in_process_a_copy_that_says_ready_ends_the_wait_on_the_apps_world) {
    struct app t;
    app_begin(&t, true);
    struct error err;
    must(sproto_await_owner(10000, &err), &err);
    CHECK(still_open(&t));
    app_end(&t);
    CHECK(t.core.starts == 1);
    CHECK(t.core.stops == 0);
}

TEST(in_process_a_copy_that_never_serves_is_ended_and_the_apps_world_stays_open) {
    struct app t;
    app_begin(&t, false);
    struct error err = {0};
    CHECK(sproto_await_owner(100, &err) == status_failed);
    CHECK(says(error_text(&err), "didn't start serving within"));
    CHECK(says(error_text(&err), "stagetest"));
    CHECK(still_open(&t));
    app_end(&t);
    CHECK(t.core.starts == 1);
    CHECK(t.core.waits == 1);
    CHECK(t.core.stops == 1);
}

// Each World end heard, sent on the queue.
static void count_ended(void *context) {
    int one = 1;
    CHECK(platform_queue_send(context, &one));
}

TEST(an_app_hears_its_worlds_end_and_a_let_go_isnt_one) {
    struct app t;
    app_begin(&t, true);
    struct platform_queue *ended = platform_queue_new(alloc_heap(), sizeof(int));
    // Let go of while the World lives: nothing ended.
    struct sproto_world_end *e = sproto_world_end_start(count_ended, ended);
    CHECK(e != nullptr);
    sproto_world_end_stop(e);
    CHECK(platform_queue_len(ended) == 0);
    // The World ending (the world's end, or the app asked to end): told, on its own thread.
    e = sproto_world_end_start(count_ended, ended);
    CHECK(e != nullptr);
    lang_world_close(t.world);
    int got = 0;
    CHECK(platform_queue_recv_ms(ended, &got, 10000) == platform_recv_got);
    sproto_world_end_stop(e);
    CHECK(platform_queue_len(ended) == 0);
    platform_queue_unref(ended);
    app_end(&t);
}

TEST(a_thread_with_no_world_has_no_end_to_hear) {
    CHECK(sproto_world_end_start(count_ended, nullptr) == nullptr);
    sproto_world_end_stop(nullptr);
}

STATUS static enum status no_answer(void *context, str method, str params, struct buf *result, struct error *err) {
    (void)context;
    (void)method;
    (void)params;
    (void)result;
    (void)err;
    return status_ok;
}

static struct sproto_release hold_kept(void *context, const struct sproto_hold_request *h) {
    (void)h;
    return (struct sproto_release){.release = count_ended, .context = context};
}

static struct sproto_release wake_never(void *context, str session, const struct sproto_wake_to *to) {
    (void)session;
    (void)to;
    // Asked to end while it waits.
    lang_world_close(lang_world_current());
    return (struct sproto_release){.release = count_ended, .context = context};
}

// A hold and a wait for a wake end with the app that made them, though it never lets go.
TEST(a_hold_and_a_wake_wait_end_with_their_callers_world) {
    struct platform_queue *released = platform_queue_new(alloc_heap(), sizeof(int));
    struct sproto_local local = {.dispatch = no_answer, .hold = hold_kept, .wake = wake_never, .context = released};
    sproto_use_local(&local);
    struct error err;
    int got = 0;
    struct app t;
    app_begin(&t, true);
    struct sproto_release release;
    must(sproto_hold(STR("s1"), STR("label"), &release, &err), &err);
    lang_world_close(t.world);
    CHECK(platform_queue_recv_ms(released, &got, 10000) == platform_recv_got);
    sproto_release_call(&release);
    app_end(&t);

    app_begin(&t, true);
    struct buf text;
    buf_init(&text, alloc_heap());
    CHECK(sproto_wait_wake(STR("s1"), &text, &err) == status_failed);
    CHECK(says(error_text(&err), "the world ended"));
    buf_drop(&text);
    app_end(&t);
    sproto_use_local(nullptr);
    CHECK(platform_queue_len(released) == 1); // the wake's, once
    platform_queue_unref(released);
}
