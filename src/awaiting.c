// await.go, carried over: a caller that finds no owner serving waits to be told one is, and then
// calls once: our own pieces never poll each other (kb ordos-no-polling-between-our-pieces).
// strip-owner serve signals SPROTO_OWNER_CHANNEL in its world once it serves, and tells the world
// it is ready (RoleReady), which answers a RoleWait on the copy a caller started. The world is
// found as find.go found it.
#include "internal.h"
#include <language.h>
#include <sessions/calls_wait.h>
#include <sessions/door.h>

// What the owner is awaited and started in: this app's World (whose events are heard), its run's line to the core,
// and its pane, if one. strip's pieces are apps of ix and ask the ix they run in (kb
// ix-is-functions-commands-only-in-the-shell): nothing outside ix dials in.
struct owner_world {
    struct lang_world *world;
    struct sessions_door_line *line;
    bool has_pane;
    uint32_t pane;
};

// The name of the world this runs in, from the socket it listens on (the world's own socket_path field), appended to
// name.
STATUS static enum status world_name_of(struct sessions_door_line *line, struct buf *name, struct error *err) {
    struct allocator *a = alloc_heap();
    struct lang_field_ref field = {0};
    lang_field_ref_set_known(&field, lang_field_socket_path);
    struct lang_record *r = nullptr;
    struct sessions_call_error werr;
    if (sessions_call_record(line, nullptr, &field, 1, a, &r, &werr) != status_ok) {
        *err = werr.error;
        return status_failed;
    }
    str path = {0};
    for (size_t i = 0; i < r->values.len && path.len == 0; i++) {
        const str *text = r->values.items[i].value != nullptr ? lang_value_get_text(r->values.items[i].value) : nullptr;
        if (text != nullptr) {
            path = *text;
        }
    }
    enum status s = status_ok;
    if (!lang_world_in(path, name)) {
        error_set(err, "the world this runs in has a socket that names no world of this user's: %.*s", (int)path.len,
                  path.ptr);
        s = status_failed;
    }
    lang_free(a, &lang_record_desc, r);
    return s;
}

// The world this app runs in, on its run thread, its name appended to name.
STATUS static enum status owner_world(struct owner_world *w, struct buf *name, struct error *err) {
    *w = (struct owner_world){.world = lang_world_current(), .line = sessions_core_line_current()};
    if (w->world == nullptr || w->line == nullptr) {
        error_set(err, "this runs outside ix: only an app of ix calls its core");
        return status_failed;
    }
    const struct lang_app_caller *caller = lang_world_app_caller(w->world);
    if (caller != nullptr && caller->has_pane) {
        w->has_pane = true;
        w->pane = caller->pane;
    }
    return world_name_of(w->line, name, err);
}

// Starts the app words[0] (its arguments after) as an app of ix's table, by a call; told: ready once it says so.
STATUS static enum status app_start_in(const struct owner_world *w, const str *words, size_t count, bool told,
                                       uint64_t *instance, struct error *err) {
    struct sessions_call_app_start start = {
        .words = words, .count = count, .told = told, .has_caller = w->has_pane, .caller = w->pane};
    struct sessions_call_error werr;
    if (sessions_call_app_start(w->line, &start, instance, &werr) != status_ok) {
        *err = werr.error;
        return status_failed;
    }
    return status_ok;
}

// Starts the owner, strip-owner serve, as an app of its own, ready once it says it serves.
STATUS static enum status start_owner_in(const struct owner_world *w, uint64_t *started, struct error *err) {
    const str words[] = {STR("strip-owner"), STR("serve")};
    struct error why;
    if (app_start_in(w, words, 2, true, started, &why) != status_ok) {
        str e = error_text(&why);
        error_set(err, "starting strip-owner: %.*s", (int)e.len, e.ptr);
        return status_failed;
    }
    return status_ok;
}

// What the waits told.
enum told_kind {
    TOLD_SERVES,
    TOLD_WORLD_ENDED,
    TOLD_STATE,
};

struct told {
    enum told_kind kind;
    // TOLD_STATE's: the copy up, or ended with its exit and how (from the C runtime's heap, the receiver's).
    bool ready, ended;
    int64_t exit;
    struct buf how;
};

struct watch {
    struct lang_subscription *sub;
    struct sessions_call_app_waiting *waiting;
    struct platform_queue *told;
};

// Tells of the owner's signal, or of the world ending first.
static void watch_signals(void *arg) {
    struct watch *w = arg;
    struct lang_event *e = nullptr;
    struct told t = {.kind = TOLD_WORLD_ENDED};
    while (lang_subscription_recv(w->sub, &e)) {
        const struct lang_channel_signalled *s = lang_event_get_channel_signalled(e);
        bool owner = s != nullptr && sproto_is(s->channel, SPROTO_OWNER_CHANNEL);
        lang_free(alloc_heap(), &lang_event_desc, e);
        if (owner) {
            t.kind = TOLD_SERVES;
            break;
        }
    }
    (void)platform_queue_send(w->told, &t);
}

// Tells of the copy started saying it is ready, or ending: the app table's word, on a wait this app owns, which the
// awaiting ends when it has decided (calls_wait.h).
static void watch_role(void *arg) {
    struct watch *w = arg;
    struct sessions_call_app_state state = {0};
    buf_init(&state.how, alloc_heap_runtime());
    struct sessions_call_error ignored;
    if (sessions_call_app_waiting_wait(w->waiting, &state, &ignored) == status_ok) {
        struct told t = {.kind = TOLD_STATE, .ready = state.up && !state.ended, .ended = state.ended,
                         .exit = state.exit, .how = state.how};
        if (platform_queue_send(w->told, &t)) {
            return;
        }
    }
    buf_drop(&state.how);
}

STATUS static enum status await_in(const struct owner_world *ow, str name, uint64_t within_ms, struct error *err) {
    struct allocator *heap = alloc_heap();
    struct watch w = {0};
    int32_t kinds[] = {lang_event_channel_signalled};
    struct lang_world_error werr;
    if (lang_world_subscribe(ow->world, &(struct lang_subscribe){.events = {kinds, 1}}, &w.sub, &werr) != status_ok) {
        str why = error_text(&werr.text);
        error_set(err, "waiting for strip-owner in the world %.*s: %.*s", (int)name.len, name.ptr, (int)why.len,
                  why.ptr);
        return status_failed;
    }
    // An owner that came to serve before the world took the subscription signalled already, so this
    // looks once now; one that hasn't will signal.
    if (sproto_owner_serves()) {
        lang_subscription_close(w.sub);
        lang_subscription_free(w.sub);
        return status_ok;
    }
    uint64_t instance = 0;
    if (start_owner_in(ow, &instance, err) != status_ok) {
        lang_subscription_close(w.sub);
        lang_subscription_free(w.sub);
        return status_failed;
    }
    struct sessions_call_error cerr;
    if (sessions_call_app_waiting_new(ow->line, instance, false, &w.waiting, &cerr) != status_ok) {
        str why = error_text(&cerr.error);
        error_set(err, "waiting for strip-owner in the world %.*s: %.*s", (int)name.len, name.ptr, (int)why.len,
                  why.ptr);
        lang_subscription_close(w.sub);
        lang_subscription_free(w.sub);
        return status_failed;
    }
    w.told = platform_queue_new(heap, sizeof(struct told));
    struct platform_thread *signals = nullptr;
    struct platform_thread *role = nullptr;
    enum status s = platform_thread_start(watch_signals, &w, 0, "strip owner signals", &signals, err);
    if (s == status_ok) {
        s = platform_thread_start(watch_role, &w, 0, "strip owner role", &role, err);
    }
    uint64_t until = within_ms == 0 ? 0 : platform_timer_ms() + within_ms;
    bool decided = s != status_ok;
    bool role_answered = false; // the copy's state came, so its wait has returned
    bool signalled = false;     // the owner's signal came, after its readiness
    while (!decided) {
        struct told t = {0};
        bool got;
        if (until == 0) {
            got = platform_queue_recv(w.told, &t);
        } else {
            uint64_t now = platform_timer_ms();
            got = now < until ? platform_queue_recv_ms(w.told, &t, until - now) == platform_recv_got
                              : platform_queue_try_recv(w.told, &t);
        }
        if (!got) {
            struct buf d;
            buf_init(&d, heap);
            sproto_go_duration((int64_t)(within_ms * UINT64_C(1000000)), &d);
            error_set(err, "strip-owner, started by the world %.*s, didn't start serving within %.*s", (int)name.len,
                      name.ptr, (int)d.len, d.ptr);
            buf_drop(&d);
            s = status_failed;
            break;
        }
        switch (t.kind) {
        case TOLD_SERVES:
            signalled = true;
            decided = true;
            break;
        case TOLD_WORLD_ENDED:
            error_set(err, "the world %.*s ended while strip-owner was awaited", (int)name.len, name.ptr);
            s = status_failed;
            decided = true;
            break;
        case TOLD_STATE: {
            // The copy started says it serves, or ended: with nothing wrong when another owner served before it
            // could; otherwise its exit says why (an app prints to no output of its own).
            role_answered = true;
            if (t.ready || (t.ended && t.exit == 0)) {
                decided = true;
            } else if (t.ended) {
                error_set(err, "strip-owner ended as it started (%.*s, exit %lld): its log says why", (int)t.how.len,
                          t.how.ptr, (long long)t.exit);
                s = status_failed;
                decided = true;
            }
            buf_drop(&t.how);
            break;
        }
        }
    }
    // The hearing closes, and the wait on the copy is ended by this app, which owns it. A copy that doesn't serve in
    // time is asked to end, as before.
    lang_subscription_close(w.sub);
    if (role != nullptr && !role_answered && !signalled) {
        (void)sessions_call_app_stop(ow->line, instance, &cerr);
    }
    sessions_call_app_waiting_end(w.waiting);
    if (signals != nullptr) {
        platform_thread_join(signals);
    }
    if (role != nullptr) {
        platform_thread_join(role);
    }
    platform_queue_close(w.told);
    struct told left;
    while (platform_queue_try_recv(w.told, &left)) {
        if (left.kind == TOLD_STATE) {
            buf_drop(&left.how);
        }
    }
    platform_queue_unref(w.told);
    sessions_call_app_waiting_free(w.waiting);
    lang_subscription_free(w.sub);
    return s;
}

STATUS enum status sproto_await_owner(uint64_t within_ms, struct error *err) {
    struct buf name;
    buf_init(&name, alloc_heap());
    struct owner_world w;
    struct error e;
    enum status s = owner_world(&w, &name, &e);
    if (s != status_ok) {
        str why = error_text(&e);
        error_set(err,
                  "strip-owner isn't answering, and the world this runs in, which starts it, can't be reached: %.*s",
                  (int)why.len, why.ptr);
    } else {
        s = await_in(&w, buf_str(&name), within_ms, err);
    }
    buf_drop(&name);
    return s;
}

STATUS enum status sproto_start(struct error *err) {
    struct owner_world w;
    struct buf name;
    buf_init(&name, alloc_heap());
    struct error e;
    enum status s = owner_world(&w, &name, &e);
    buf_drop(&name);
    if (s != status_ok) {
        str why = error_text(&e);
        error_set(err, "starting strip-owner: %.*s", (int)why.len, why.ptr);
        return s;
    }
    uint64_t started = 0;
    return start_owner_in(&w, &started, err);
}

STATUS enum status sproto_role_start(str name, const str *args, size_t count, struct error *err) {
    struct owner_world w;
    struct buf world;
    buf_init(&world, alloc_heap());
    struct error why;
    enum status s = owner_world(&w, &world, &why);
    buf_drop(&world);
    if (s == status_ok) {
        // An app of ix's table runs on a thread of its own in this process (entry's record, ORD-684).
        str *words = ALLOC(alloc_heap(), str, count + 1);
        words[0] = name;
        for (size_t i = 0; i < count; i++) {
            words[i + 1] = args[i];
        }
        uint64_t started = 0;
        s = app_start_in(&w, words, count + 1, false, &started, &why);
        ALLOC_DROP(alloc_heap(), words, count + 1);
    }
    if (s != status_ok) {
        str e = error_text(&why);
        error_set(err, "starting %.*s: %.*s", (int)name.len, name.ptr, (int)e.len, e.ptr);
    }
    return s;
}
