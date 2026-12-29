// The changes that sessions handed in to genesis, as it told ix last: the strip shows a session's own, and claude-pane plays no sound at the end of a
// turn that only waits for one. In memory: genesis tells all of it again to an ix that starts.
#include "internal.h"

#include <platform/thread.h>

enum : size_t { changes_most = 500 };

struct change_kept {
    struct buf session, stage, title, words;
    int64_t change, since;
    bool over;
    bool waited; // a turn ended while it was on its way
};

// Any app of ix asks and tells: the process's memory.
static struct {
    struct platform_mutex lock;
    struct change_kept items[changes_most]; // the one told of longest ago first
    size_t len;
} changes = {.lock = PLATFORM_MUTEX_INIT};

static void change_drop(struct change_kept *k) {
    buf_drop(&k->session);
    buf_drop(&k->stage);
    buf_drop(&k->title);
    buf_drop(&k->words);
}

static void change_take_out(size_t at) {
    change_drop(&changes.items[at]);
    for (size_t i = at + 1; i < changes.len; i++) changes.items[i - 1] = changes.items[i];
    changes.len--;
}

static struct buf change_own(str s) {
    struct buf b;
    buf_init(&b, alloc_process());
    buf_put(&b, s);
    return b;
}

void sproto_change_put(const struct sproto_change *c) {
    platform_mutex_lock(&changes.lock);
    bool waited = false;
    for (size_t i = 0; i < changes.len; i++) {
        if (changes.items[i].change != c->change) continue;
        waited = changes.items[i].waited;
        change_take_out(i);
        break;
    }
    if (changes.len == changes_most) change_take_out(0);
    changes.items[changes.len++] = (struct change_kept){.session = change_own(c->session), .stage = change_own(c->stage), .title = change_own(c->title), .words = change_own(c->words),
                                                 .change = c->change, .since = c->since, .over = c->over, .waited = waited};
    platform_mutex_unlock(&changes.lock);
}

void sproto_changes_of(str session, void (*each)(void *context, const struct sproto_change *c), void *context) {
    platform_mutex_lock(&changes.lock);
    for (size_t i = changes.len; i > 0; i--) {
        const struct change_kept *k = &changes.items[i - 1];
        if (!str_eq(buf_str(&k->session), session)) continue;
        each(context, &(struct sproto_change){.change = k->change, .session = session, .stage = buf_str(&k->stage), .title = buf_str(&k->title),
                                              .words = buf_str(&k->words), .since = k->since, .over = k->over});
    }
    platform_mutex_unlock(&changes.lock);
}

bool sproto_turn_waits(str session) {
    bool waits = false;
    platform_mutex_lock(&changes.lock);
    for (size_t i = 0; i < changes.len; i++) {
        struct change_kept *k = &changes.items[i];
        if (k->over || k->waited || !str_eq(buf_str(&k->session), session) || sproto_is(buf_str(&k->stage), "stuck")) continue;
        k->waited = waits = true;
    }
    platform_mutex_unlock(&changes.lock);
    return waits;
}
