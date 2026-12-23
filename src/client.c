// The client: calls on strip-owner, which serves in this process (ix.md 4.1). serve says what
// answers (sproto_use_local); a call that finds no owner has the world start one and waits to be
// told it is up (awaiting.c). Each call's method runs on a thread of the owner's own, in the
// owner's heap, while its caller waits: so a caller whose time runs out leaves it to finish, and
// its answer is copied into the caller's heap.
#include "internal.h"
#include "platform/heap.h"

// ---- what answers in this process

// The owner serving here. It lasts until sproto_use_local takes it down, which waits for everything
// inside it.
struct here {
    struct sproto_local local;
    struct platform_app *app; // whose heap its methods allocate from
    size_t inside;            // calls and placings using it now
    bool ending;              // no new call finds it
};

// A wait for a session's wake: put on whichever owner serves, and on the next when that one goes,
// until its caller lets it go. All but the strings is here_lock's.
struct kept {
    struct kept *next;
    struct here *on; // the owner it is on, and what takes it off
    struct sproto_release release;
    struct buf session;
    struct buf text; // once answered
    struct sproto_world_end *caller_end;
    // Told when it is answered or let go, and stopped when its caller's World ends, which is what can
    // always end its wait, as long as it takes.
    struct retry_ready *changed;
    struct retry_stop *ended;
    bool moving; // being put on or taken off an owner, under no lock
    bool let_go;
    bool answered;
};

static struct platform_mutex here_lock = PLATFORM_MUTEX_INIT;
static struct platform_cond here_moved; // made by its first use (here_take)
static bool here_ready;
static struct retry_ready *here_came; // told as an owner comes to serve; made with here_moved, the process's
static bool none_came;                // a wait with no World ran out, and no owner has served since
static struct here *here;
static struct kept *kept_list;
static struct sproto_settings settings;

static void here_take(void) {
    platform_mutex_lock(&here_lock);
    if (!here_ready) {
        platform_cond_init(&here_moved);
        here_came = retry_ready_new_on(alloc_process());
        here_ready = true;
    }
}

static void here_give(void) {
    platform_mutex_unlock(&here_lock);
}

// The owner, kept from going until here_leave; nullptr when none serves. One that is ending still
// answers its own app, whose threads finish what they had under way.
static struct here *here_enter(void) {
    here_take();
    struct here *h = here;
    if (h != nullptr && h->ending && (h->app == nullptr || h->app != platform_app_current())) {
        h = nullptr;
    }
    if (h != nullptr) {
        h->inside++;
    }
    here_give();
    return h;
}

static void here_leave(struct here *h) {
    here_take();
    h->inside--;
    platform_cond_broadcast(&here_moved);
    here_give();
}

bool sproto_owner_serves(void) {
    here_take();
    bool serves = here != nullptr && !here->ending;
    here_give();
    return serves;
}

// ---- what ends a wait with no time limit

// A stop the calling app's World ending stops (sproto_world_end_start): what can always end a wait
// that is as long as it takes (ix/retry's retry_no_limit).
struct caller_stop {
    struct retry_stop *stop;
    struct sproto_world_end *end;
};

static void caller_ended(void *context) {
    retry_stop_now(context);
}

// false on a thread with no World, which has nothing to end such a wait.
static bool caller_stop_start(struct caller_stop *c) {
    c->stop = retry_stop_new();
    c->end = sproto_world_end_start(caller_ended, c->stop);
    if (c->end == nullptr) {
        retry_stop_free(c->stop);
        return false;
    }
    return true;
}

static void caller_stop_end(struct caller_stop *c) {
    sproto_world_end_stop(c->end);
    retry_stop_free(c->stop);
}

// ---- wakes on the owner

static bool kept_told(void *context, str text) {
    struct kept *k = context;
    here_take();
    bool waits = !k->let_go && !k->answered;
    if (waits) {
        buf_put(&k->text, text);
        k->answered = true;
        platform_cond_broadcast(&here_moved);
        // under here_lock, which its waiter takes before letting k go
        retry_ready_tell(k->changed);
    }
    here_give();
    return waits;
}

static struct sproto_release kept_ask(const struct here *h, struct kept *k) {
    struct platform_app *mine = platform_app_current();
    platform_app_enter(h->app);
    struct sproto_release r = {0};
    if (h->local.wake != nullptr) {
        r = h->local.wake(h->local.context, buf_str(&k->session),
                          &(struct sproto_wake_to){.told = kept_told, .context = k});
    }
    platform_app_enter(mine);
    return r;
}

static void kept_release(const struct here *h, struct sproto_release r) {
    struct platform_app *mine = platform_app_current();
    platform_app_enter(h->app);
    sproto_release_call(&r);
    platform_app_enter(mine);
}

static bool kept_unplaced(const struct kept *k) {
    return k->on == nullptr && !k->moving && !k->let_go && !k->answered;
}

// Puts k on h, which the caller is inside. Under here_lock, let go while h is asked.
static void kept_place(struct here *h, struct kept *k) {
    if (h->ending || !kept_unplaced(k)) {
        return;
    }
    k->moving = true;
    here_give();
    struct sproto_release r = kept_ask(h, k);
    here_take();
    if (k->let_go || h->ending) {
        here_give();
        kept_release(h, r);
        here_take();
    } else {
        k->on = h;
        k->release = r;
    }
    k->moving = false;
    platform_cond_broadcast(&here_moved);
}

// Lets k go: off the owner it is on, and on no other. Once it returns nothing uses k but its caller.
static void kept_take_off(struct kept *k) {
    here_take();
    k->let_go = true;
    for (struct kept **at = &kept_list; *at != nullptr; at = &(*at)->next) {
        if (*at == k) {
            *at = k->next;
            break;
        }
    }
    while (k->moving) {
        platform_cond_wait(&here_moved, &here_lock);
    }
    struct here *h = k->on;
    if (h != nullptr) {
        k->on = nullptr;
        h->inside++;
    }
    platform_cond_broadcast(&here_moved);
    here_give();
    if (h != nullptr) {
        kept_release(h, k->release);
        here_leave(h);
    }
    if (k->changed != nullptr) {
        retry_ready_tell(k->changed);
    }
}

// Its caller's World ended: nobody is left to let it go.
static void kept_caller_ended(void *context) {
    struct kept *k = context;
    if (k->ended != nullptr) {
        retry_stop_now(k->ended);
    }
    kept_take_off(k);
}

static struct kept *kept_new(str session) {
    struct allocator *heap = alloc_heap();
    struct kept *k = ALLOC_ZEROED(heap, struct kept, 1);
    buf_init(&k->session, heap);
    buf_init(&k->text, heap);
    buf_put(&k->session, session);
    k->changed = retry_ready_new();
    k->ended = retry_stop_new();
    here_take();
    k->next = kept_list;
    kept_list = k;
    here_give();
    k->caller_end = sproto_world_end_start(kept_caller_ended, k);
    return k;
}

static void kept_free(struct kept *k) {
    sproto_world_end_stop(k->caller_end);
    kept_take_off(k);
    buf_drop(&k->text);
    buf_drop(&k->session);
    retry_stop_free(k->ended);
    retry_ready_free(k->changed);
    ALLOC_DROP(alloc_heap(), k, 1);
}

// ---- the owner coming and going

void sproto_local_end(void) {
    here_take();
    struct here *h = here;
    if (h == nullptr || h->ending) {
        here_give();
        return;
    }
    h->ending = true;
    h->inside++;
    here_give();
    if (h->local.end != nullptr) {
        h->local.end(h->local.context);
    }
    here_leave(h);
}

// Takes the owner down: the wakes off it, everything inside it finished.
static void here_down(void) {
    sproto_local_end();
    here_take();
    struct here *h = here;
    while (h != nullptr) {
        struct kept *k = kept_list;
        while (k != nullptr && k->on != h) {
            k = k->next;
        }
        if (k != nullptr) {
            struct sproto_release r = k->release;
            k->on = nullptr;
            k->moving = true;
            here_give();
            kept_release(h, r);
            here_take();
            k->moving = false;
            platform_cond_broadcast(&here_moved);
        } else if (h->inside > 0) {
            platform_cond_wait(&here_moved, &here_lock);
        } else {
            here = nullptr;
            ALLOC_DROP(alloc_heap(), h, 1);
            h = nullptr;
        }
    }
    here_give();
}

void sproto_use_local(const struct sproto_local *local) {
    here_down();
    if (local == nullptr) {
        return;
    }
    struct here *h = ALLOC(alloc_heap(), struct here, 1);
    *h = (struct here){.local = *local, .app = platform_app_current(), .inside = 1};
    here_take();
    here = h;
    none_came = false;
    retry_ready_tell(here_came);
    for (struct kept *k = kept_list; k != nullptr && !h->ending;) {
        if (kept_unplaced(k)) {
            kept_place(h, k);
            k = kept_list; // the list may have changed meanwhile
        } else {
            k = k->next;
        }
    }
    here_give();
    here_leave(h);
}

void sproto_set_settings(const struct sproto_settings *s) {
    here_take();
    settings = s != nullptr ? *s : (struct sproto_settings){0};
    here_give();
}

// The longest a caller with no World waits for an owner: one that is starting, or coming back, takes milliseconds.
enum : uint64_t { AWAY_MOST_MS = 5000 };

static bool owner_came(void *context) {
    (void)context;
    return sproto_owner_serves();
}

// Waits for an owner to serve, on a thread that has no World to start one with (claude-harness's host, a hook): the
// world starts it as the world starts, and a restart brings the next. Once one wait has run out, the calls after it
// look once, so a run of them doesn't wait again and again for an owner nobody starts.
STATUS static enum status await_here(uint64_t within_ms, struct error *err) {
    here_take();
    struct retry_ready *came = here_came;
    uint64_t ms = none_came ? 0 : within_ms != 0 && within_ms < AWAY_MOST_MS ? within_ms : AWAY_MOST_MS;
    here_give();
    struct error why;
    if (retry_ready_wait(came, STR("strip-owner"), ms, nullptr, owner_came, nullptr, &why) == status_ok) {
        return status_ok;
    }
    here_take();
    none_came = here == nullptr || here->ending;
    here_give();
    error_set(err, "strip-owner isn't serving in this ix, and this thread has no World to start it with");
    return status_failed;
}

// The owner, entered. When none serves, waits for one to, up to within_ms (0: as long as it takes):
// the world starts it, and says when it is up. A thread with no World waits for one to come (await_here).
STATUS static enum status reach(uint64_t within_ms, struct here **out, struct error *err) {
    *out = here_enter();
    if (*out != nullptr) {
        return status_ok;
    }
    here_take();
    enum status (*await_owner)(uint64_t within_ms, struct error *err) = settings.await_owner;
    here_give();
    if (await_owner == nullptr) await_owner = lang_world_current() != nullptr ? sproto_await_owner : await_here;
    if (await_owner(within_ms, err) != status_ok) {
        return status_failed;
    }
    *out = here_enter();
    if (*out == nullptr) {
        error_set(err, "strip-owner isn't answering: it said it serves, yet isn't in this process");
        return status_failed;
    }
    return status_ok;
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

// ---- one call

// A call under way, its caller's and its thread's until both let it go: a caller whose time runs
// out leaves the thread to finish.
struct asked {
    struct platform_mutex lock;
    struct retry_ready *done; // told once it ended
    int refs;
    bool ended;
    enum status status;
    struct here *h;
    struct buf method;
    struct buf params;
    struct buf result; // from the owner's heap
    struct error err;
};

static void asked_unref(struct asked *q) {
    platform_mutex_lock(&q->lock);
    bool last = --q->refs == 0;
    platform_mutex_unlock(&q->lock);
    if (!last) {
        return;
    }
    if (q->result.a != nullptr) {
        buf_drop(&q->result);
    }
    buf_drop(&q->params);
    buf_drop(&q->method);
    retry_ready_free(q->done);
    platform_mutex_finish(&q->lock);
    ALLOC_DROP(alloc_heap(), q, 1);
}

static void asked_run(void *arg) {
    struct asked *q = arg;
    struct here *h = q->h;
    platform_app_enter(h->app);
    struct buf result;
    struct error err = {0};
    buf_init(&result, alloc_heap());
    enum status s = h->local.dispatch(h->local.context, buf_str(&q->method), buf_str(&q->params), &result, &err);
    platform_mutex_lock(&q->lock);
    q->result = result;
    q->err = err;
    q->status = s;
    q->ended = true;
    platform_mutex_unlock(&q->lock);
    retry_ready_tell(q->done);
    asked_unref(q);
    here_leave(h);
}

static bool asked_ended(void *context) {
    struct asked *q = context;
    platform_mutex_lock(&q->lock);
    bool ended = q->ended;
    platform_mutex_unlock(&q->lock);
    return ended;
}

// Waits for q's answer to method, at most timeout_ms; 0 is as long as it takes, until the caller's World ends.
STATUS static enum status asked_wait(struct asked *q, str method, uint64_t timeout_ms, struct error *err) {
    struct error why;
    if (timeout_ms != 0) {
        if (retry_ready_wait(q->done, STR("strip-owner's answer"), timeout_ms, nullptr, asked_ended, q, &why) ==
            status_ok) {
            return status_ok;
        }
        struct buf d;
        buf_init(&d, alloc_heap());
        sproto_go_duration((int64_t)(timeout_ms * UINT64_C(1000000)), &d);
        error_set(err, "strip-owner didn't answer %.*s within %.*s", (int)method.len, method.ptr, (int)d.len, d.ptr);
        buf_drop(&d);
        return status_failed;
    }
    struct caller_stop c;
    if (!caller_stop_start(&c)) {
        error_set(err, "strip-owner's answer to %.*s is waited for as long as it takes only by an app of ix, whose "
                       "World's end can end the wait", (int)method.len, method.ptr);
        return status_failed;
    }
    enum status s =
        retry_ready_wait(q->done, STR("strip-owner's answer"), retry_no_limit, c.stop, asked_ended, q, &why);
    if (s != status_ok) {
        error_set(err, "the world ended while strip-owner's answer to %.*s was waited for", (int)method.len,
                  method.ptr);
    }
    caller_stop_end(&c);
    return s;
}

STATUS enum status sproto_call_json(uint64_t timeout_ms, str method, str params, struct buf *result,
                                    bool *has_result, struct error *err) {
    *has_result = false;
    struct here *h = nullptr;
    if (reach(timeout_ms, &h, err) != status_ok) {
        return status_failed;
    }
    struct allocator *heap = alloc_heap();
    struct asked *q = ALLOC_ZEROED(heap, struct asked, 1);
    platform_mutex_init(&q->lock);
    q->done = retry_ready_new();
    q->refs = 2;
    q->h = h;
    buf_init(&q->method, heap);
    buf_init(&q->params, heap);
    buf_put(&q->method, method);
    buf_put(&q->params, params);
    struct platform_thread *t;
    struct error why;
    enum status s = status_failed;
    if (platform_thread_start(asked_run, q, 0, "strip-owner answer", &t, &why) != status_ok) {
        str e = error_text(&why);
        error_set(err, "strip-owner didn't answer %.*s: %.*s", (int)method.len, method.ptr, (int)e.len, e.ptr);
        asked_unref(q);
        here_leave(h);
    } else {
        platform_thread_detach(t);
        if (asked_wait(q, method, timeout_ms, err) != status_ok) {
            // err says why: its time ran out, or its World ended
        } else if (q->status != status_ok) {
            *err = q->err;
        } else {
            buf_put(result, buf_str(&q->result));
            *has_result = true;
            s = status_ok;
        }
    }
    asked_unref(q);
    return s;
}

static bool blank(str s) {
    for (size_t i = 0; i < s.len; i++) {
        if (s.ptr[i] != ' ' && s.ptr[i] != '\t' && s.ptr[i] != '\r' && s.ptr[i] != '\n') {
            return false;
        }
    }
    return true;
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

// ---- wakes

// Whether a wake's wait is over: answered, or let go as its caller's World ended.
static bool wake_came(void *context) {
    struct kept *k = context;
    here_take();
    bool over = k->answered || k->let_go;
    here_give();
    return over;
}

STATUS enum status sproto_wait_wake(str session, struct buf *text, struct error *err) {
    if (session.len == 0) {
        error_set(err, "a wake needs a session");
        return status_failed;
    }
    struct kept *k = kept_new(session);
    if (k->caller_end == nullptr) {
        // As long as it takes needs what can always end it: the caller's World ending.
        error_set(err, "a wake is waited for only by an app of ix, whose World's end can end the wait");
        kept_free(k);
        return status_failed;
    }
    struct here *h = nullptr;
    enum status s = reach(0, &h, err);
    if (s == status_ok) {
        here_take();
        kept_place(h, k);
        here_give();
        here_leave(h);
        struct error why;
        (void)retry_ready_wait(k->changed, STR("a wake"), retry_no_limit, k->ended, wake_came, k, &why);
        here_take();
        if (!k->answered) {
            error_set(err, "the world ended while a wake was waited for");
            s = status_failed;
        }
        here_give();
    }
    if (s == status_ok) {
        buf_put(text, buf_str(&k->text));
    }
    kept_free(k);
    return s;
}

void sproto_release_call(struct sproto_release *release) {
    if (release->release != nullptr) {
        release->release(release->context);
    }
    *release = (struct sproto_release){0};
}
