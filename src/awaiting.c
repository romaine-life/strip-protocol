// await.go, carried over: a caller that finds no owner listening waits to be told it is, and then
// dials once: our own pieces never poll each other (kb ordos-no-polling-between-our-pieces).
// strip-owner serve signals SPROTO_OWNER_CHANNEL in its world once it listens, and tells the world
// it is ready (RoleReady), which answers a RoleWait on the copy a caller started. The world is
// found as find.go found it.
#include "internal.h"
#include <language.h>

// What lang_world_connect_caller says of a process no world claims.
#define IN_NO_WORLD "this process is in no world"

// The calling process's facts, as the world's requests carry them; f is the caller's to drop.
static struct lang_caller_facts caller_facts(struct platform_caller_facts *f) {
    platform_caller_facts(alloc_heap(), f);
    return (struct lang_caller_facts){
        .tty = buf_str(&f->tty),
        .working_directory = buf_str(&f->working_directory),
        .parent_pids = {f->parent_pids.items, f->parent_pids.len},
        .pid = f->pid,
    };
}

// The name of the world w is, from the socket it listens on (a Query of socket_path with no
// target), appended to name.
STATUS static enum status world_name_of(struct lang_world *w, struct buf *name, struct error *err) {
    struct allocator *a = alloc_heap();
    struct lang_field_ref field = {0};
    lang_field_ref_set_known(&field, lang_field_socket_path);
    struct lang_query q = {.fields = {&field, 1}};
    struct lang_record *r = nullptr;
    struct lang_world_error werr;
    if (lang_world_query(w, &q, &r, &werr) != status_ok) {
        *err = werr.text;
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

// The world the caller is in, or the PC's world for a caller in none (find.go's ownerWorld):
// *w and its name appended to name. In the world's own process, which is no world's caller, it is
// the World the app was handed on its run thread (lang_world_current), and *borrowed says so: it is
// never closed or freed here (ORD-1004). Otherwise *w is the caller's (lang_world_free).
STATUS static enum status owner_world(struct lang_world **w, bool *borrowed, struct buf *name, struct error *err) {
    struct lang_world *app = lang_world_current();
    *borrowed = app != nullptr;
    if (app != nullptr) {
        if (world_name_of(app, name, err) != status_ok) {
            return status_failed;
        }
        *w = app;
        return status_ok;
    }
    struct platform_caller_facts f;
    struct lang_caller_facts facts = caller_facts(&f);
    struct lang_mine mine = {0};
    struct lang_world_error werr;
    enum status s = lang_world_connect_caller(alloc_heap(), buf_str(&f.ix), &facts, &mine, &werr);
    if (s == status_ok) {
        *w = mine.world;
        buf_put(name, buf_str(&mine.name));
        mine.world = nullptr;
        lang_mine_drop(&mine);
    } else if (werr.kind == lang_world_error_closed && sproto_is(error_text(&werr.text), IN_NO_WORLD)) {
        struct lang_world_error pc;
        s = lang_world_connect(alloc_heap(), STR(SPROTO_PC_WORLD), &facts, w, &pc);
        if (s == status_ok) {
            buf_put(name, STR(SPROTO_PC_WORLD));
        } else {
            str why = error_text(&pc.text);
            error_set(err, IN_NO_WORLD ", and the PC's world " SPROTO_PC_WORLD " can't be reached: %.*s", (int)why.len,
                      why.ptr);
        }
    } else {
        *err = werr.text;
    }
    platform_caller_facts_drop(&f);
    return s;
}

// Has w start the owner, strip-owner serve, as a role of its own, ready once it says it listens.
STATUS static enum status start_owner_in(struct lang_world *w, struct lang_role_instance **started, struct error *err) {
    struct allocator *heap = alloc_heap();
    struct lang_program program = {0};
    lang_strs_push(heap, &program.argv, STR("strip-owner"));
    lang_strs_push(heap, &program.argv, STR("serve"));
    struct lang_role_start start = {.program = &program, .readiness = lang_role_readiness_told, .role = true};
    struct lang_world_error werr;
    enum status s = lang_world_role_start(w, &start, started, &werr);
    lang_strs_drop(heap, &program.argv);
    if (s != status_ok) {
        str why = error_text(&werr.text);
        error_set(err, "starting strip-owner: %.*s", (int)why.len, why.ptr);
    }
    return s;
}

// What the waits told.
enum told_kind {
    TOLD_LISTENING,
    TOLD_WORLD_ENDED,
    TOLD_STATE,
};

struct told {
    enum told_kind kind;
    struct lang_role_state *state; // TOLD_STATE's, the receiver's to free
};

struct watch {
    struct lang_world *world;
    struct lang_subscription *sub;
    uint64_t instance;
    struct platform_queue *told;
};

// Ends the hearing: the World's close ends it, or, on a borrowed World, its own.
static void end_hearing(struct lang_world *world, bool borrowed, struct lang_subscription *sub) {
    if (borrowed) {
        lang_subscription_close(sub);
    } else {
        lang_world_close(world);
    }
}

// Ends the waits on a World that isn't the caller's to close (the app's own, in the world's
// process): the hearing closes alone, and a role wait still unanswered is answered by the copy's
// end. The owner tells it is ready before it signals, so after its signal nothing is left waiting;
// a copy that hasn't listened in time is ended (RoleStop), as the World's close ends it out of
// process. Only when the world won't end it (a copy that is a process of its own) is the World
// closed, the one way left to end the wait.
static void end_waits_borrowed(struct watch *w, bool role_waiting) {
    lang_subscription_close(w->sub);
    if (!role_waiting) {
        return;
    }
    struct lang_role_state *state = nullptr;
    struct lang_world_error werr;
    if (lang_world_role_stop(w->world, &(struct lang_role_stop){.instance = w->instance}, &state, &werr) ==
        status_ok) {
        lang_free(alloc_heap(), &lang_role_state_desc, state);
    } else {
        lang_world_close(w->world);
    }
}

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
            t.kind = TOLD_LISTENING;
            break;
        }
    }
    (void)platform_queue_send(w->told, &t);
}

// Tells of the copy started saying it is ready, or ending.
static void watch_role(void *arg) {
    struct watch *w = arg;
    struct told t = {.kind = TOLD_STATE};
    struct lang_world_error ignored;
    if (lang_world_role_wait(w->world, &(struct lang_role_wait){.instance = w->instance}, &t.state, &ignored) ==
        status_ok) {
        if (!platform_queue_send(w->told, &t)) {
            lang_free(alloc_heap(), &lang_role_state_desc, t.state);
        }
    }
}

// s with white space trimmed from both ends, as Rust's trim.
static void put_trimmed(struct buf *out, str s) {
    buf_put(out, sproto_trim(s));
}

STATUS static enum status await_in(struct lang_world *world, bool borrowed, str name, uint64_t within_ms,
                                   struct error *err) {
    struct allocator *heap = alloc_heap();
    struct watch w = {.world = world};
    int32_t kinds[] = {lang_event_channel_signalled};
    struct lang_world_error werr;
    if (lang_world_subscribe(world, &(struct lang_subscribe){.events = {kinds, 1}}, &w.sub, &werr) != status_ok) {
        str why = error_text(&werr.text);
        error_set(err, "waiting for strip-owner in the world %.*s: %.*s", (int)name.len, name.ptr, (int)why.len,
                  why.ptr);
        return status_failed;
    }
    // An owner that started listening before the world took the subscription signalled already, so
    // it is asked once now; one that hasn't will signal.
    struct buf path;
    buf_init(&path, heap);
    sproto_socket_path(&path);
    struct platform_stream probe;
    struct error ignored;
    bool listening = sproto_dial_socket(buf_str(&path), &probe, &ignored) == status_ok;
    buf_drop(&path);
    if (listening) {
        platform_stream_close(&probe);
        end_hearing(world, borrowed, w.sub);
        lang_subscription_free(w.sub);
        return status_ok;
    }
    struct lang_role_instance *started = nullptr;
    if (start_owner_in(world, &started, err) != status_ok) {
        end_hearing(world, borrowed, w.sub);
        lang_subscription_free(w.sub);
        return status_failed;
    }
    w.instance = started->id;
    lang_free(heap, &lang_role_instance_desc, started);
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
            error_set(err, "strip-owner, started by the world %.*s, didn't start listening within %.*s", (int)name.len,
                      name.ptr, (int)d.len, d.ptr);
            buf_drop(&d);
            s = status_failed;
            break;
        }
        switch (t.kind) {
        case TOLD_LISTENING:
            signalled = true;
            decided = true;
            break;
        case TOLD_WORLD_ENDED:
            error_set(err, "the world %.*s ended while strip-owner was awaited", (int)name.len, name.ptr);
            s = status_failed;
            decided = true;
            break;
        case TOLD_STATE: {
            // The copy started says it listens, or ended: with nothing wrong when another owner
            // listened before it could, which it then answers; otherwise its exit and the last of
            // its output say why.
            const struct lang_role_state *r = t.state;
            role_answered = true;
            if (r->ready || (r->ended && r->exit == 0)) {
                decided = true;
            } else if (r->ended) {
                struct buf output;
                buf_init(&output, heap);
                put_trimmed(&output, r->output);
                error_set(err, "strip-owner ended as it started (%.*s, exit %lld): %.*s", (int)r->how.len, r->how.ptr,
                          (long long)r->exit, (int)output.len, output.ptr);
                buf_drop(&output);
                s = status_failed;
                decided = true;
            }
            lang_free(heap, &lang_role_state_desc, t.state);
            break;
        }
        }
    }
    // Closing the connection ends the subscription and the role's wait with it; a borrowed World
    // is left open, and each wait is ended on its own.
    if (borrowed) {
        end_waits_borrowed(&w, role != nullptr && !role_answered && !signalled);
    } else {
        lang_world_close(world);
    }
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
            lang_free(heap, &lang_role_state_desc, left.state);
        }
    }
    platform_queue_unref(w.told);
    lang_subscription_free(w.sub);
    return s;
}

STATUS enum status sproto_await_owner(uint64_t within_ms, struct error *err) {
    struct buf path;
    struct buf name;
    buf_init(&path, alloc_heap());
    buf_init(&name, alloc_heap());
    sproto_socket_path(&path);
    struct lang_world *w = nullptr;
    bool borrowed = false;
    struct error e;
    enum status s = owner_world(&w, &borrowed, &name, &e);
    if (s != status_ok) {
        str why = error_text(&e);
        error_set(err,
                  "strip-owner isn't answering at %.*s, and the world this runs in, which starts it, can't be reached: "
                  "%.*s",
                  (int)path.len, path.ptr, (int)why.len, why.ptr);
    } else {
        s = await_in(w, borrowed, buf_str(&name), within_ms, err);
        if (!borrowed) {
            lang_world_free(w);
        }
    }
    buf_drop(&name);
    buf_drop(&path);
    return s;
}

STATUS enum status sproto_await_through_host(uint64_t within_ms, struct error *err) {
    (void)within_ms;
    // Not ported (ORD-166): the Rust ran at-claude await-owner and read what it said, and starting
    // an outsider and reading its output is claude-harness's and ix/shell's alone.
    error_set(err, "this process runs below Medium integrity, as a Claude session's tools do, so it can't have the "
                   "world start the owner, and has no claude-harness host to wait for it: asking claude-harness's host "
                   "(claude-harness await-owner) isn't in the C port (ORD-166)");
    return status_failed;
}

STATUS enum status sproto_start(struct error *err) {
    struct lang_world *w = nullptr;
    bool borrowed = false;
    struct buf name;
    buf_init(&name, alloc_heap());
    struct error e;
    enum status s = owner_world(&w, &borrowed, &name, &e);
    buf_drop(&name);
    if (s != status_ok) {
        str why = error_text(&e);
        error_set(err, "starting strip-owner: %.*s", (int)why.len, why.ptr);
        return s;
    }
    struct lang_role_instance *started = nullptr;
    s = start_owner_in(w, &started, err);
    if (s == status_ok) {
        lang_free(alloc_heap(), &lang_role_instance_desc, started);
    }
    if (!borrowed) {
        lang_world_free(w);
    }
    return s;
}

// Has w start the app name with args, as role start -R does: in the one process, an app of the
// world's table runs on a thread of its own (entry's record, ORD-684).
STATUS static enum status role_start_in(struct lang_world *w, str name, const str *args, size_t count,
                                        struct lang_world_error *werr) {
    struct allocator *heap = alloc_heap();
    struct lang_program program = {0};
    lang_strs_push(heap, &program.argv, name);
    for (size_t i = 0; i < count; i++) {
        lang_strs_push(heap, &program.argv, args[i]);
    }
    struct lang_role_start start = {.program = &program, .role = true};
    struct lang_role_instance *started = nullptr;
    enum status s = lang_world_role_start(w, &start, &started, werr);
    lang_strs_drop(heap, &program.argv);
    if (s == status_ok) {
        lang_free(heap, &lang_role_instance_desc, started);
    }
    return s;
}

STATUS enum status sproto_role_start(str name, const str *args, size_t count, struct error *err) {
    struct lang_world_error werr;
    enum status s;
    struct lang_world *current = lang_world_current();
    if (current != nullptr) {
        // An app of the world in process asks through its own World.
        s = role_start_in(current, name, args, count, &werr);
    } else {
        // A command typed outside the world (ix.md §4.2) dials the world it runs in.
        struct platform_caller_facts f;
        struct lang_caller_facts facts = caller_facts(&f);
        struct lang_mine mine = {0};
        s = lang_world_connect_caller(alloc_heap(), buf_str(&f.ix), &facts, &mine, &werr);
        platform_caller_facts_drop(&f);
        if (s == status_ok) {
            s = role_start_in(mine.world, name, args, count, &werr);
            lang_mine_drop(&mine);
        }
    }
    if (s != status_ok) {
        str why = error_text(&werr.text);
        error_set(err, "starting %.*s: %.*s", (int)name.len, name.ptr, (int)why.len, why.ptr);
    }
    return s;
}
