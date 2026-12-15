// sproto_role_start in the one process (ORD-724): an app of the world asks through its thread's
// World, which is in process, and the world is asked role start -R for the app, as entry's record
// takes it to start a table app on a thread of its own. A core in the test answers it.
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
    const char *refuse; // nullptr: start it; else refuse with this
    // What it was asked, read once the World is freed and the thread joined.
    int starts;
    bool role, resident, successor, mover, held;
    struct buf argv;    // the words, one a line
    bool has_pane;
    uint64_t instance;
};

static void core_post(void *ctx, struct lang_envelope *e) {
    struct core *c = ctx;
    CHECK(platform_queue_send(c->inbox, (const void *)&e));
}

static void core_start(struct core *c, struct lang_envelope *e, const struct lang_role_start *r) {
    struct allocator *a = lang_envelope_allocator(e);
    const struct lang_app_caller *caller = lang_envelope_caller(e);
    c->starts++;
    c->role = r->role;
    c->resident = r->resident;
    c->successor = r->successor;
    c->mover = r->mover;
    c->held = r->held;
    c->has_pane = caller->has_pane;
    c->instance = caller->instance;
    for (size_t i = 0; r->program != nullptr && i < r->program->argv.len; i++) {
        buf_put(&c->argv, r->program->argv.items[i]);
        buf_put_byte(&c->argv, '\n');
    }
    struct lang_answer *answer = lang_new(a, &lang_answer_desc);
    if (c->refuse != nullptr || r->program == nullptr || r->program->argv.len == 0) {
        struct lang_error *body = lang_new(a, &lang_error_desc);
        body->message = lang_str_copy(a, str_from(c->refuse != nullptr ? c->refuse : "no program"));
        lang_answer_set_error(answer, body);
    } else {
        struct lang_role_instance *in = lang_new(a, &lang_role_instance_desc);
        in->id = 41;
        in->role = lang_str_copy(a, r->program->argv.items[0]);
        lang_answer_set_started(answer, in);
    }
    lang_envelope_answer(e, answer);
}

// Answers role start until the World's last envelope, which has no request.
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
            return;
        }
        const struct lang_role_start *start = lang_request_get_role_start(r);
        CHECK(start != nullptr);
        if (start != nullptr) {
            core_start(c, e, start);
        }
        lang_envelope_free(e);
    }
}

// An app's World in process on a core in the test, set as the thread's, as entry starts an app.
struct app {
    struct core core;
    struct lang_door *door;
    struct lang_world *world;
};

static void app_begin(struct app *t, const char *refuse) {
    struct error err;
    *t = (struct app){.core = {.refuse = refuse}};
    buf_init(&t->core.argv, alloc_heap());
    t->core.inbox = platform_queue_new(alloc_heap(), sizeof(struct lang_envelope *));
    must(platform_thread_start(core_run, &t->core, 0, "test core", &t->core.thread, &err), &err);
    t->door = lang_door_new(alloc_heap(), core_post, &t->core);
    struct lang_app_caller caller = {.instance = 9};
    struct lang_world_error werr;
    CHECK(lang_world_in_process(alloc_heap(), t->door, &caller, &t->world, &werr) == status_ok);
    lang_world_set_current(t->world);
}

// The World let go of as entry does when the app's run returns; the core's thread then ends.
static void app_end(struct app *t) {
    lang_world_set_current(nullptr);
    lang_world_free(t->world);
    platform_thread_join(t->core.thread);
    lang_door_free(t->door);
    platform_queue_unref(t->core.inbox);
}

TEST(an_app_in_process_has_its_world_start_the_app) {
    struct app t;
    app_begin(&t, nullptr);
    const str args[] = {STR("check-run"), STR("--check"), STR("7")};
    struct error err;
    CHECK(sproto_role_start(STR("strip"), args, 3, &err) == status_ok);
    app_end(&t);
    CHECK(t.core.starts == 1);
    // role start -R strip check-run --check 7: the app first, never the world's file, and nothing
    // only a process has, so entry's record starts it on a thread.
    CHECK(t.core.role);
    CHECK(!t.core.resident && !t.core.successor && !t.core.mover && !t.core.held);
    CHECK(str_eq(buf_str(&t.core.argv), STR("strip\ncheck-run\n--check\n7\n")));
    // It came through the app's own World, not a dialled one.
    CHECK(!t.core.has_pane && t.core.instance == 9);
    buf_drop(&t.core.argv);
}

TEST(a_refused_start_says_which_app) {
    struct app t;
    app_begin(&t, "no app strip here");
    struct error err;
    CHECK(sproto_role_start(STR("strip"), nullptr, 0, &err) == status_failed);
    app_end(&t);
    CHECK(t.core.starts == 1);
    CHECK(str_eq(buf_str(&t.core.argv), STR("strip\n")));
    CHECK(says(error_text(&err), "starting strip: "));
    CHECK(says(error_text(&err), "no app strip here"));
    buf_drop(&t.core.argv);
}
