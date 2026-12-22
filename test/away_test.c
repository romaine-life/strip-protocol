// A call made on a thread with no World while the owner is away: until 2026-12-22 it failed at once, so a turn's usage
// and a session's work package were lost whenever strip-owner was starting or being restarted.
#include <sproto.h>

#include <platform/thread.h>
#include <retry.h>
#include <test_harness.h>

STATUS static enum status answers(void *context, str method, str params, struct buf *result, struct error *err) {
    (void)context;
    (void)method;
    (void)params;
    (void)err;
    buf_put(result, STR("true"));
    return status_ok;
}

static void comes(void *arg) {
    struct retry_stop *stop = retry_stop_new();
    (void)retry_pause(stop, 50);
    retry_stop_free(stop);
    sproto_use_local(arg);
}

TEST(a_call_waits_for_the_owner_that_is_coming) {
    struct sproto_local local = {.dispatch = answers};
    struct platform_thread *t = nullptr;
    struct error err;
    CHECK(platform_thread_start(comes, &local, 0, "owner", &t, &err) == status_ok);
    bool said = false;
    EXPECT(sproto_call(STR("save"), STR("null"), &decl_bool, &said, alloc_heap(), &err) == status_ok);
    EXPECT(said);
    platform_thread_join(t);
    sproto_use_local(nullptr);
    // With none, it says so plainly, after a bounded time.
    EXPECT(sproto_call_for(20, STR("save"), STR("null"), nullptr, nullptr, alloc_heap(), &err) != status_ok);
    EXPECT(str_starts_with(error_text(&err), STR("strip-owner isn't serving")));
}
