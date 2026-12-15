// The held post and the CI load (holdpost.rs's and ciload.rs's tests), carried over. The records
// are read from JSON, as strip-owner keeps them.
#include "sproto.h"

#include <test_harness.h>
#include <stdlib.h>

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

static void read_json(const struct decl_type *type, const char *json, void *out) {
    struct error err;
    must(decl_json_read(type, str_from(json), out, alloc_heap(), &err), &err);
}

static const struct sproto_usual none = {0};
static const struct sproto_hide keep_all = {0};

static struct sproto_clock at(int64_t s) {
    return (struct sproto_clock){.now = s};
}

static int32_t utc(int64_t t) {
    (void)t;
    return 0;
}

// The text of f's mark or time, for the caller to drop.
static struct buf since(int64_t t) {
    struct buf b = fresh();
    sproto_since_mark(t, &b);
    return b;
}

static size_t count(str s, str part) {
    size_t n = 0;
    for (size_t i = 0; i + part.len <= s.len; i++) {
        n += str_eq(str_slice(s, i, part.len), part) ? 1 : 0;
    }
    return n;
}

// ATC-183: the post lists ten checks, what needs looking at first, then a row counting the rest,
// which follow it for claude-harness to open (ATC-223).
TEST(the_hold_post_lists_ten_checks) {
    struct buf json = fresh();
    buf_put(&json, STR("{\"title\":\"t\",\"url\":\"u\",\"state\":\"CI running\",\"opened\":100,\"ciStarted\":100,"
                       "\"checks\":["));
    for (int i = 0; i < 12; i++) {
        buf_format(&json, "{\"name\":\"ci / c%02d\",\"state\":\"passed\",\"took\":60},", i);
    }
    buf_put(&json, STR("{\"name\":\"ci / slow\",\"state\":\"running\",\"started\":200}]}"));
    struct sproto_note n = {0};
    struct error err;
    must(decl_json_read(&sproto_note_decl, B(json), &n, alloc_heap(), &err), &err);
    struct sproto_delivery d = {0};
    struct buf post = fresh();
    sproto_hold_post(&n, &d, none, keep_all, at(300), &post);
    size_t from = str_find(B(post), STR("| check |"));
    CHECK_LT(from, post.len);
    str checks = str_slice(B(post), from, post.len - from);
    EXPECT_EQ(count(checks, STR("\n| ")), 14);
    struct buf mark = since(200);
    struct buf want = fresh();
    buf_format(&want, "| slow | running | %.*s |", (int)mark.len, mark.ptr);
    EXPECT_CONTAINS(checks, want.ptr);
    EXPECT_CONTAINS(checks, "| +3 more " SPROTO_FOLD_MARK " | 3 passed | | |\n| c09 | passed | 1m |");
    struct buf ci = since(100);
    EXPECT_CONTAINS(B(post), "| CI | ");
    EXPECT_CONTAINS(B(post), ci.ptr);
    buf_drop(&ci);
    buf_drop(&want);
    buf_drop(&mark);
    buf_drop(&post);
    buf_drop(&json);
    decl_drop(&sproto_note_decl, &n);
}

// A commit handed over has no number: it is keyed and named by its sha, and while held its post
// names its run as main CI (AGT-55).
TEST(a_commit_is_keyed_and_shown_by_its_sha) {
    struct sproto_note n = {0};
    read_json(&sproto_note_decl,
              "{\"host\":\"h\",\"repo\":\"o/at\",\"title\":\"Update menu to v66\","
              "\"url\":\"https://h/o/at/commit/7520489aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\",\"state\":\"merged\","
              "\"head\":\"7520489aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\",\"merge\":\"7520489aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\","
              "\"merged\":1000,\"release\":\"running\",\"releaseStarted\":1010}",
              &n);
    struct buf key = fresh();
    struct buf ref = fresh();
    sproto_note_key(&n, &key);
    sproto_note_ref(&n, &ref);
    EXPECT(sproto_note_commit(&n));
    EXPECT_STR_EQ(B(key), STR("h/o/at@7520489aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"));
    EXPECT_STR_EQ(B(ref), STR("7520489"));
    struct sproto_note pr = {0};
    read_json(&sproto_note_decl,
              "{\"host\":\"h\",\"repo\":\"o/at\",\"number\":3,\"merge\":\"7520489aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\"}", &pr);
    buf_clear(&key);
    buf_clear(&ref);
    sproto_note_key(&pr, &key);
    sproto_note_ref(&pr, &ref);
    EXPECT(!sproto_note_commit(&pr));
    EXPECT_STR_EQ(B(key), STR("h/o/at#3"));
    EXPECT_STR_EQ(B(ref), STR("#3"));
    struct sproto_delivery d = {0};
    struct buf post = fresh();
    sproto_hold_post(&n, &d, none, keep_all, at(1100), &post);
    EXPECT_CONTAINS(B(post), "**Main CI running**");
    EXPECT_CONTAINS(B(post), "| committed |");
    EXPECT_CONTAINS(B(post), "| main CI |");
    EXPECT_NOT_CONTAINS(B(post), "| merged |");
    EXPECT_NOT_CONTAINS(B(post), "| CI |");
    buf_drop(&post);
    buf_drop(&ref);
    buf_drop(&key);
    decl_drop(&sproto_note_decl, &pr);
    decl_drop(&sproto_note_decl, &n);
}

TEST(steps_to_come_follow_the_furthest_reached) {
    struct sproto_note last = {0};
    read_json(&sproto_note_decl,
              "{\"repo\":\"o/r\",\"number\":1,\"state\":\"merged\",\"opened\":10,\"merged\":20,\"release\":\"passed\","
              "\"releaseStarted\":21,\"released\":30}",
              &last);
    struct sproto_delivery last_d = {0};
    read_json(&sproto_delivery_decl,
              "{\"done\":true,\"targets\":[{\"repo\":\"o/r\",\"tool\":\"r\",\"released\":true,\"deployed\":true,"
              "\"done\":true,\"steps\":[{\"stage\":\"" SPROTO_STAGE_RELEASE "\",\"at\":30,\"took\":9},"
              "{\"stage\":\"" SPROTO_STAGE_INSTALL "\",\"at\":40,\"took\":10}]}]}",
              &last_d);
    struct sproto_note n = {0};
    read_json(&sproto_note_decl, "{\"repo\":\"o/r\",\"number\":2,\"state\":\"open\",\"opened\":50}", &n);
    struct sproto_delivery d = {0};
    struct sproto_steps_to_come got = {0};
    sproto_steps_to_come(&n, &d, &last, &last_d, none, alloc_heap(), &got);
    // The open PR is waiting to merge, so what follows its merge is ahead.
    CHECK_EQ(got.len, 2);
    EXPECT_STR_EQ(B(got.items[0].step), STR("release"));
    EXPECT_STR_EQ(B(got.items[1].step), STR("install r"));
    for (size_t i = 0; i < got.len; i++) {
        decl_drop(&sproto_step_to_come_decl, &got.items[i]);
    }
    ALLOC_DROP(got.a, got.items, got.cap);
    decl_drop(&sproto_note_decl, &n);
    decl_drop(&sproto_delivery_decl, &last_d);
    decl_drop(&sproto_note_decl, &last);
}

// ---- the CI load

// A Linux job waiting since seen, on run run of o/r, as JSON.
static void line_job(struct buf *json, int64_t id, int64_t run, const char *status, int64_t seen) {
    buf_format(json,
               "{\"id\":%lld,\"repo\":\"o/r\",\"name\":\"scope\",\"status\":\"%s\",\"runsOn\":[\"ubuntu-latest\"],"
               "\"url\":\"https://f/o/r/actions/runs/%lld/jobs/0/attempt/1\",\"seen\":%lld}",
               (long long)id, status, (long long)run, (long long)seen);
}

static struct sproto_ci_load load(const char *jobs[][4], size_t count, const char *extra) {
    struct buf json = fresh();
    buf_put(&json, STR("{\"observed\":0,\"jobs\":["));
    for (size_t i = 0; i < count; i++) {
        if (i > 0) {
            buf_put_byte(&json, ',');
        }
        if (jobs[i][0][0] == '{') {
            buf_put(&json, str_from(jobs[i][0]));
            continue;
        }
        line_job(&json, (int64_t)(jobs[i][0][0] - '0'), (int64_t)(jobs[i][1][0] - '0'), jobs[i][2],
                 (int64_t)strtoll(jobs[i][3], nullptr, 10));
    }
    buf_put(&json, STR("]"));
    buf_put(&json, str_from(extra));
    buf_put(&json, STR("}"));
    struct sproto_ci_load l = {0};
    struct error err;
    must(decl_json_read(&sproto_ci_load_decl, B(json), &l, alloc_heap(), &err), &err);
    buf_drop(&json);
    return l;
}

// The checks of a PR whose CI is run run.
static struct sproto_note pr_checks(int64_t run) {
    struct buf json = fresh();
    buf_format(&json,
               "{\"repo\":\"o/r\",\"number\":1,\"title\":\"t\",\"url\":\"u\",\"state\":\"CI running\",\"opened\":50,"
               "\"checks\":[{\"name\":\"Suite default / scope\",\"state\":\"waiting\","
               "\"url\":\"/o/r/actions/runs/%lld/jobs/0\"}]}",
               (long long)run);
    struct sproto_note n = {0};
    struct error err;
    must(decl_json_read(&sproto_note_decl, B(json), &n, alloc_heap(), &err), &err);
    buf_drop(&json);
    return n;
}

static bool place(const struct sproto_ci_load *l, int64_t run, struct sproto_queue_place *p) {
    struct sproto_note n = pr_checks(run);
    bool placed = sproto_ci_load_place(l, n.checks.items, n.checks.len, alloc_heap(), p);
    decl_drop(&sproto_note_decl, &n);
    return placed;
}

static struct sproto_ci_runner runner(const char *json) {
    struct sproto_ci_runner r = {0};
    read_json(&sproto_ci_runner_decl, json, &r);
    return r;
}

#define LINUX "{\"name\":\"cluster\",\"status\":\"idle\",\"labels\":[\"cluster\",\"linux\",\"ubuntu-latest\"]}"
#define DOWN "{\"name\":\"cluster\",\"status\":\"offline\",\"labels\":[\"cluster\",\"linux\",\"ubuntu-latest\"]}"

// l replaced by what f made of it.
static void swap(struct sproto_ci_load *l, struct sproto_ci_load *next) {
    decl_drop(&sproto_ci_load_decl, l);
    *l = *next;
}

// AGT-75: a PR's waiting checks are placed behind the jobs Forgejo hands its runner first, the
// ones waiting longer, not its own, nor jobs another runner takes.
TEST(a_prs_place_counts_the_jobs_ahead_for_its_runner) {
    const char *jobs[][4] = {
        {"1", "1", "waiting", "100"},
        {"2", "2", "waiting", "150"},
        {"3", "3", "running", "0"},
        {"4", "5", "waiting", "200"},
        {"5", "5", "waiting", "200"},
        {"6", "6", "waiting", "300"},
        {"{\"id\":9,\"repo\":\"\",\"name\":\"\",\"status\":\"waiting\",\"runsOn\":[\"windows-latest\"],"
         "\"url\":\"https://f/o/w/actions/runs/1/jobs/0\",\"seen\":10}"},
    };
    struct sproto_ci_load l = load(jobs, 7, "");
    struct sproto_queue_place p;
    CHECK(place(&l, 5, &p));
    EXPECT_EQ(p.ahead, 2);
    EXPECT_EQ(p.running, 1);
    EXPECT_EQ(p.since, 200);
    EXPECT_STR_EQ(B(p.platform), STR("Linux"));
    EXPECT_EQ(p.offline, 0);
    EXPECT(!p.no_runner);
    sproto_queue_place_drop(&p);
    EXPECT(!place(&l, 3, &p));
    decl_drop(&sproto_ci_load_decl, &l);
}

// AGT-75: with the runners read since its wait began, every runner able to take it being offline
// is said with when it went; a read from before the wait says nothing.
TEST(a_prs_place_says_its_runner_is_offline) {
    const char *jobs[][4] = {{"1", "1", "waiting", "100"}, {"2", "5", "waiting", "200"}};
    struct sproto_ci_load l = load(jobs, 2, "");
    struct sproto_ci_runner down = runner(DOWN);
    struct sproto_ci_load next;
    sproto_ci_load_with_runners(&l, 250, &down, 1, alloc_heap(), &next);
    swap(&l, &next);
    sproto_ci_load_with_runners(&l, 310, &down, 1, alloc_heap(), &next);
    swap(&l, &next);
    struct sproto_queue_place p;
    CHECK(place(&l, 5, &p));
    EXPECT_EQ(p.offline, 250);
    EXPECT_EQ(p.ahead, 1);
    struct sproto_clock now = {.now = 1795870800, .offset = utc};
    p.offline = 1795868880;
    struct buf line = fresh();
    sproto_place_line(&p, now, &line);
    EXPECT_STR_EQ(B(line), STR("The Linux runner has been offline since 12:28 PM: 1 job ahead."));
    sproto_queue_place_drop(&p);

    l.runners_read = 150;
    CHECK(place(&l, 5, &p));
    EXPECT_EQ(p.offline, 0);
    sproto_queue_place_drop(&p);

    struct sproto_ci_runner up = runner(LINUX);
    sproto_ci_load_with_runners(&l, 400, &up, 1, alloc_heap(), &next);
    swap(&l, &next);
    CHECK(place(&l, 5, &p));
    EXPECT_EQ(p.offline, 0);
    EXPECT_EQ(l.runners.items[0].offline_since, 0);
    sproto_queue_place_drop(&p);

    struct sproto_ci_runner windows =
        runner("{\"name\":\"upstairspc\",\"status\":\"idle\",\"labels\":[\"windows-latest\"]}");
    sproto_ci_load_with_runners(&l, 500, &windows, 1, alloc_heap(), &next);
    swap(&l, &next);
    CHECK(place(&l, 5, &p));
    EXPECT(p.no_runner);
    buf_clear(&line);
    sproto_place_line(&p, now, &line);
    EXPECT_CONTAINS(B(line), "No runner can take");
    sproto_queue_place_drop(&p);
    buf_drop(&line);
    decl_drop(&sproto_ci_runner_decl, &windows);
    decl_drop(&sproto_ci_runner_decl, &up);
    decl_drop(&sproto_ci_runner_decl, &down);
    decl_drop(&sproto_ci_load_decl, &l);
}

// AGT-75: the runners are read only while a job waits with nothing running on its platform.
TEST(the_runners_are_read_only_while_a_job_is_stalled) {
    const char *jobs[][4] = {{"1", "1", "waiting", "100"}, {"2", "2", "running", "0"}};
    struct sproto_ci_load l = load(jobs, 2, "");
    EXPECT_EQ(sproto_ci_load_stalled(&l), 0);
    sproto_set(&l.jobs.items[1].status, alloc_heap(), STR("waiting"));
    l.jobs.items[1].seen = 90;
    EXPECT_EQ(sproto_ci_load_stalled(&l), 90);
    struct sproto_ci_load empty = {0};
    EXPECT_EQ(sproto_ci_load_stalled(&empty), 0);
    decl_drop(&sproto_ci_load_decl, &l);
}

// AGT-75: the held post says where the PR's waiting checks stand and how long they have waited,
// and a check's own event starting it moves the CI row on with no read.
TEST(the_hold_post_says_the_place_in_line_and_the_wait) {
    struct sproto_note n = pr_checks(5);
    const char *jobs[][4] = {{"1", "1", "waiting", "100"}, {"2", "3", "running", "0"}, {"4", "5", "waiting", "200"}};
    struct sproto_ci_load l = load(jobs, 3, "");
    struct sproto_clock now = at(1000);
    struct sproto_delivery d = {0};
    struct buf head = fresh();
    struct buf post = fresh();
    sproto_hold_heading(&n, &head);
    sproto_headed_hold_post(B(head), &n, &d, &l, none, keep_all, now, &post);
    EXPECT_CONTAINS(B(post), "\n\nWaiting for the Linux runner: 1 job ahead, 1 running.\n\n");
    struct buf want = fresh();
    struct buf when = fresh();
    struct buf mark = since(200);
    sproto_clock_at(200, now, &when);
    buf_format(&want, "| CI queued | %.*s | %.*s |", (int)when.len, when.ptr, (int)mark.len, mark.ptr);
    EXPECT_CONTAINS(B(post), want.ptr);

    sproto_set(&n.checks.items[0].state, alloc_heap(), STR(SPROTO_CHECK_RUNNING));
    n.checks.items[0].started = 600;
    sproto_set(&l.jobs.items[2].status, alloc_heap(), STR("running"));
    l.jobs.items[2].seen = 0;
    buf_clear(&post);
    buf_clear(&head);
    sproto_hold_heading(&n, &head);
    sproto_headed_hold_post(B(head), &n, &d, &l, none, keep_all, now, &post);
    EXPECT_NOT_CONTAINS(B(post), "Waiting for");
    buf_clear(&want);
    buf_clear(&when);
    buf_drop(&mark);
    mark = since(600);
    sproto_clock_at(600, now, &when);
    buf_format(&want, "| CI | %.*s | %.*s |", (int)when.len, when.ptr, (int)mark.len, mark.ptr);
    EXPECT_CONTAINS(B(post), want.ptr);
    buf_drop(&mark);
    buf_drop(&when);
    buf_drop(&want);
    buf_drop(&post);
    buf_drop(&head);
    decl_drop(&sproto_ci_load_decl, &l);
    decl_drop(&sproto_note_decl, &n);
}
