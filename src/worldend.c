// An app hearing its World end (ORD-1004): the world ending, or the app asked to end as its pane's
// close asks.
#include "internal.h"
#include <language.h>
#include <stdatomic.h>

struct sproto_world_end {
    struct lang_subscription *heard;
    struct platform_thread *thread;
    void (*ended)(void *context);
    void *context;
    atomic_bool letting_go; // sproto_world_end_stop closed the hearing, not the World's end
};

static void world_end_run(void *arg) {
    struct sproto_world_end *e = arg;
    struct lang_event *ev = nullptr;
    while (lang_subscription_recv(e->heard, &ev)) {
        lang_free(alloc_heap(), &lang_event_desc, ev);
        ev = nullptr;
    }
    if (!atomic_load(&e->letting_go)) {
        e->ended(e->context);
    }
}

struct sproto_world_end *sproto_world_end_start(void (*ended)(void *context), void *context) {
    struct lang_world *app = lang_world_current();
    if (app == nullptr) {
        return nullptr;
    }
    // Told of the world's moves, which in process carry the whole process, so they come seldom;
    // what is waited for is the hearing's end, which only the World's end brings.
    int32_t kinds[] = {lang_event_moved};
    struct lang_subscribe sub = {.events = {kinds, 1}};
    struct lang_subscription *heard = nullptr;
    struct lang_world_error werr;
    if (lang_world_subscribe(app, &sub, &heard, &werr) != status_ok) {
        return nullptr;
    }
    struct sproto_world_end *e = ALLOC_ZEROED(alloc_heap(), struct sproto_world_end, 1);
    *e = (struct sproto_world_end){.heard = heard, .ended = ended, .context = context};
    struct error err;
    if (platform_thread_start(world_end_run, e, 0, "strip world end", &e->thread, &err) != status_ok) {
        lang_subscription_free(heard);
        ALLOC_DROP(alloc_heap(), e, 1);
        return nullptr;
    }
    return e;
}

void sproto_world_end_stop(struct sproto_world_end *e) {
    if (e == nullptr) {
        return;
    }
    atomic_store(&e->letting_go, true);
    lang_subscription_close(e->heard);
    platform_thread_join(e->thread);
    lang_subscription_free(e->heard);
    ALLOC_DROP(alloc_heap(), e, 1);
}
