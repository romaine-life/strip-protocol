// deliver_test.go, as the Rust carried it over (tests_deliver.rs). The records are read from JSON,
// as strip-owner keeps them.
#include "sproto.h"

#include <ammon_test.h>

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

static struct sproto_target target(const char *json) {
    struct sproto_target t = {0};
    struct error err;
    must(decl_json_read(&sproto_target_decl, str_from(json), &t, alloc_heap(), &err), &err);
    return t;
}

static struct sproto_delivery delivery(const char *json) {
    struct sproto_delivery d = {0};
    struct error err;
    must(decl_json_read(&sproto_delivery_decl, str_from(json), &d, alloc_heap(), &err), &err);
    return d;
}

static struct sproto_note note(const char *json) {
    struct sproto_note n = {0};
    struct error err;
    must(decl_json_read(&sproto_note_decl, str_from(json), &n, alloc_heap(), &err), &err);
    return n;
}

static const struct sproto_usual none = {0};

// now at the Unix second s in the PC's zone, as Go's time.Unix(s, 0) is.
static struct sproto_clock at(int64_t s) {
    return (struct sproto_clock){.now = s};
}

static bool starts_with(str s, const char *prefix) {
    str p = str_from(prefix);
    return s.len >= p.len && str_eq(str_slice(s, 0, p.len), p);
}

static bool ends_with(str s, const char *suffix) {
    str p = str_from(suffix);
    return s.len >= p.len && str_eq(str_slice(s, s.len - p.len, p.len), p);
}

// Of a delivery's steps, the strip names a late one, with the limit it passed, wherever it is in
// the delivery (AGT-83); the hold's words and live row name the same step.
TEST(now_names_the_late_step) {
    struct sproto_delivery d =
        delivery("{\"targets\":[{\"repo\":\"o/tool\",\"released\":true,\"deployed\":true,\"onNAS\":true,"
                 "\"tool\":\"tool\",\"tag\":\"v1\",\"since\":0},"
                 "{\"repo\":\"o/home\",\"needs\":\"o/tool v1\",\"late\":1800,\"since\":0}]}");
    struct sproto_now now;
    sproto_delivery_now(&d, none, alloc_heap(), &now);
    EXPECT_STR_EQ(now.step, STR(SPROTO_STEP_TAKING));
    EXPECT_STR_EQ(B(now.subject), STR("home \xE2\x86\x90 tool v1"));
    EXPECT_EQ(now.late, 1800);
    buf_drop(&now.subject);
    struct buf doing = fresh();
    struct buf key = fresh();
    struct buf want = fresh();
    sproto_delivery_doing(&d, none, &doing);
    sproto_delivery_now_key(&d, &key);
    sproto_step_key(STR(SPROTO_STAGE_DOWNSTREAM), STR("o/home"), &want);
    EXPECT_STR_EQ(B(doing), STR("home taking tool v1"));
    EXPECT_STR_EQ(sproto_delivery_stage(&d), STR(SPROTO_STAGE_DOWNSTREAM));
    EXPECT_STR_EQ(B(key), B(want));
    d.targets.items[1].late = 0;
    sproto_delivery_now(&d, none, alloc_heap(), &now);
    EXPECT_STR_EQ(now.step, STR(SPROTO_STEP_INSTALLING));
    EXPECT_EQ(now.late, 0);
    buf_drop(&now.subject);
    buf_drop(&want);
    buf_drop(&key);
    buf_drop(&doing);
    decl_drop(&sproto_delivery_decl, &d);
}

// A release run that runs at-update on every PC it targets says so, in the notice of a step on the
// way and in the delivered post (AHT-221).
TEST(an_app_release_says_it_reaches_every_targeted_pc) {
    struct sproto_target releasing =
        target("{\"repo\":\"o/at-home-tools\",\"homeSync\":true,\"deliveryJob\":\"" SPROTO_JOB_DELIVER "\"}");
    struct buf does = fresh();
    sproto_target_does(&releasing, &does);
    EXPECT_CONTAINS(B(does), "then runs at-update on every home PC its at-app.json targets");
    EXPECT_CONTAINS(B(does), "(pipeline-templates' release suite, job deliver)");
    struct sproto_target kept_t = target("{\"repo\":\"o/at-home-tools\",\"homeSync\":true}");
    struct buf kept = fresh();
    sproto_target_does(&kept_t, &kept);
    EXPECT_CONTAINS(B(kept), "then runs at-update on every home PC its at-app.json targets (pipeline-templates' "
                             "release suite, job deliver)");
    EXPECT_NOT_CONTAINS(B(kept), "home-sync installing");
    struct buf then = fresh();
    sproto_target_ahead(&releasing, &then);
    EXPECT_CONTAINS(B(then), "at-update installing it on each home PC its at-app.json targets");
    EXPECT(ends_with(B(then), "Release complete, once every repo the change reaches is done"));

    struct sproto_target installing =
        target("{\"repo\":\"o/at-home-tools\",\"homeSync\":true,\"deliveryJob\":\"deliver\",\"released\":true,"
               "\"followed\":true,\"deployed\":true,\"onNAS\":true,\"tool\":\"at-home-tools\",\"tag\":\"v1.0.507\"}");
    buf_clear(&does);
    sproto_target_does(&installing, &does);
    EXPECT_CONTAINS(B(does), "at-update installs at-home-tools v1.0.507 on this PC");
    EXPECT_CONTAINS(B(does), "strip-owner reads no other PC's installs");
    buf_clear(&then);
    sproto_target_ahead(&installing, &then);
    EXPECT_STR_EQ(B(then), STR("Release complete, once every repo the change reaches is done"));
    decl_drop(&sproto_target_decl, &installing);
    installing = target("{\"repo\":\"o/at-home-tools\",\"homeSync\":true,\"deliveryJob\":\"deliver\",\"released\":true,"
                        "\"followed\":true,\"deployed\":true,\"onNAS\":true,\"tool\":\"at-home-tools\","
                        "\"tag\":\"v1.0.507\",\"pcs\":[{\"name\":\"nelsonpc\"},"
                        "{\"name\":\"upstairspc\",\"version\":\"v1.0.507\"}]}");
    buf_clear(&does);
    sproto_target_does(&installing, &does);
    EXPECT_CONTAINS(B(does), "at-update on each home PC the app's at-app.json targets (of "
                             "shell-config-profile-home's machine/state.json) installs at-home-tools v1.0.507");
    struct buf did = fresh();
    sproto_target_did(&installing, STR(SPROTO_STAGE_INSTALL), &did);
    EXPECT_CONTAINS(B(did), "each targeted home PC's result, in the rows above");

    struct sproto_note n = note("{\"repo\":\"o/at-home-tools\",\"url\":\"https://pr/7\",\"merged\":100}");
    struct sproto_delivery d =
        delivery("{\"done\":true,\"targets\":[{\"repo\":\"o/at-home-tools\",\"homeSync\":true,"
                 "\"deliveryJob\":\"deliver\",\"tag\":\"v1.0.507\",\"tool\":\"at-home-tools\",\"released\":true,"
                 "\"done\":true,\"steps\":[{\"stage\":\"" SPROTO_STAGE_RELEASE "\",\"at\":200,\"took\":100},"
                 "{\"stage\":\"" SPROTO_STAGE_INSTALL "\",\"at\":300,\"took\":100}]}]}");
    struct buf post = fresh();
    sproto_delivery_post(&d, &n, none, at(400), &post);
    str before;
    str for_claude;
    (void)sproto_cut(B(post), STR(SPROTO_FOR_CLAUDE), &before, &for_claude);
    EXPECT_CONTAINS(for_claude, "| release at-home-tools | at-home-tools's release run published v1.0.507, then ran "
                                "at-update on every home PC its at-app.json targets");
    EXPECT_CONTAINS(for_claude, "| install at-home-tools | this PC's at-update list (at-update's record) listed "
                                "at-home-tools at v1.0.507 or later; strip-owner read no other PC's installs: the "
                                "other targeted PCs, but any listed away, took it in the release run's delivery job |");
    buf_drop(&post);
    buf_drop(&did);
    buf_drop(&then);
    buf_drop(&kept);
    buf_drop(&does);
    decl_drop(&sproto_delivery_decl, &d);
    decl_drop(&sproto_note_decl, &n);
    decl_drop(&sproto_target_decl, &installing);
    decl_drop(&sproto_target_decl, &kept_t);
    decl_drop(&sproto_target_decl, &releasing);
}

// A repo on pipeline-templates' suites takes a release up by anvil's bump on its main, which
// strip-owner starts nothing for (MQ-8).
TEST(a_take_up_says_who_bumps_main) {
    struct sproto_target queued =
        target("{\"repo\":\"o/pr\",\"needs\":\"forgejo.romaine.life/o/strip-protocol v0.1.5\",\"queueBumps\":true}");
    struct buf does = fresh();
    sproto_target_does(&queued, &does);
    EXPECT(starts_with(B(does),
                       "anvil writes pr's dependency bump to strip-protocol v0.1.5 onto its main as one commit once "
                       "that release is tagged, or says on the PR it landed why it couldn't; strip-owner reads pr's "
                       "main on each look, which a push there brings, until its go.mod requires strip-protocol v0.1.5 "
                       "or newer; then the runs on pr's main"));
    EXPECT_NOT_CONTAINS(B(does), "take-up run");
    struct buf facts_does = fresh();
    struct buf facts_then = fresh();
    sproto_target_facts(&queued, &facts_does, &facts_then);
    EXPECT_STR_EQ(B(facts_does), B(does));
    const char *commit = "github.com/o/lib aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
    sproto_set(&queued.needs, alloc_heap(), str_from(commit));
    struct buf doing = fresh();
    struct buf stage = fresh();
    sproto_target_step(&queued, &doing, &stage);
    EXPECT_STR_EQ(B(doing), STR("pr taking lib aaaaaaa"));
    buf_clear(&does);
    sproto_target_does(&queued, &does);
    EXPECT(starts_with(B(does), "anvil writes pr's dependency bump to lib aaaaaaa onto its main"));

    struct sproto_target off = target("{\"repo\":\"o/tool\",\"needs\":\"forgejo.romaine.life/o/strip-protocol v1.2.34\"}");
    buf_clear(&does);
    sproto_target_does(&off, &does);
    EXPECT(starts_with(B(does), "tool's take-up run opens a PR moving its go.mod to strip-protocol v1.2.34, which "
                                "Forgejo's scheduled merge lands on its main; then "));
    sproto_set(&off.needs, alloc_heap(), str_from(commit));
    buf_clear(&doing);
    buf_clear(&stage);
    sproto_target_step(&off, &doing, &stage);
    EXPECT_STR_EQ(B(doing), STR("Forgejo copying lib aaaaaaa"));
    buf_clear(&does);
    sproto_target_does(&off, &does);
    EXPECT(starts_with(B(does), "Forgejo's copy of github.com/o/lib has to hold commit aaaaaaa before strip-owner "
                                "starts tool's take-up; then tool's take-up run opens a PR"));
    struct sproto_target kept = target("{\"repo\":\"o/tool\",\"needs\":\"m v1\",\"since\":1}");
    EXPECT(!kept.queue_bumps);
    struct sproto_target bare = target("{\"repo\":\"o/tool\",\"since\":0}");
    struct buf b = fresh();
    decl_json_write(&sproto_target_decl, &bare, decl_json_compact, &b);
    EXPECT_NOT_CONTAINS(B(b), "queueBumps");
    buf_drop(&b);
    buf_drop(&stage);
    buf_drop(&doing);
    buf_drop(&facts_then);
    buf_drop(&facts_does);
    buf_drop(&does);
    decl_drop(&sproto_target_decl, &bare);
    decl_drop(&sproto_target_decl, &kept);
    decl_drop(&sproto_target_decl, &off);
    decl_drop(&sproto_target_decl, &queued);
}

// A run on the merge commit that failed is never called passed (SO-4), and the later run that
// carried it is the Claude rows' (SO-12).
TEST(a_failed_main_run_is_never_called_passed) {
#define RUN "https://forgejo/o/infra-bootstrap/actions/runs/485"
#define STOOD_IN                                                                                                   \
    "release.yml's run https://forgejo/o/infra-bootstrap/actions/runs/486 on 4f2a9c1, which delivered"
    struct sproto_note n = note("{\"repo\":\"o/infra-bootstrap\",\"url\":\"https://pr/63\",\"merged\":100,"
                                "\"release\":\"failed\",\"releaseRun\":\"" RUN "\"}");
    struct sproto_delivery held =
        delivery("{\"done\":true,\"targets\":[{\"repo\":\"o/infra-bootstrap\",\"held\":\"" STOOD_IN "\","
                 "\"released\":true,\"followed\":true,\"deployed\":true,\"onNAS\":true,\"done\":true,"
                 "\"steps\":[{\"stage\":\"" SPROTO_STAGE_RELEASE "\",\"at\":200,\"took\":100}]}]}");
    struct buf post = fresh();
    sproto_delivery_post(&held, &n, none, at(400), &post);
    EXPECT_CONTAINS(B(post), "| main CI | infra-bootstrap [failed](" RUN "), a later run carried the change |");
    EXPECT_CONTAINS(B(post), "| main CI infra-bootstrap | the run on infra-bootstrap's merge commit failed; "
                             "strip-owner counted " STOOD_IN " as its release");
    EXPECT_NOT_CONTAINS(B(post), "passed");

    sproto_set(&n.release, alloc_heap(), STR(SPROTO_CHECK_PASSED));
    buf_clear(&held.targets.items[0].held);
    buf_clear(&post);
    sproto_delivery_post(&held, &n, none, at(400), &post);
    EXPECT_CONTAINS(B(post), "| main CI | infra-bootstrap [passed](" RUN ") |");
    buf_drop(&post);
    decl_drop(&sproto_delivery_decl, &held);
    decl_drop(&sproto_note_decl, &n);
#undef RUN
#undef STOOD_IN
}

TEST(took_is_said_as_go_says_it) {
    const struct {
        int64_t s;
        const char *want;
    } cases[] = {
        {0, "0s"},
        {59, "59s"},
        {60, "1m"},
        {89, "1m"},
        {90, "2m"},
        {3599, "60m"},
        {3600, "1h00m"},
        {3725, "1h02m"},
        {-5, "-5s"},
        {3540, "59m"},
        {3570, "60m"},
        {3630, "1h00m"},
        // Go 1.26.4's answers where the nanoseconds wrap past int64, as Go's multiplication wraps
        // them.
        {INT64_MAX, "9223372036854775807s"},
        {INT64_MIN, "-9223372036854775808s"},
        {INT64_C(9223372036), "2562047h47m"},
        {INT64_C(9223372037), "9223372037s"},
        {INT64_C(9223372096), "9223372096s"},
    };
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        struct buf b = fresh();
        sproto_took(cases[i].s, &b);
        EXPECT_STR_EQ(B(b), str_from(cases[i].want));
        buf_drop(&b);
    }
}

// A session that chose to go on after landing is said in the post's table, which Nelson reads in
// its wake; any other post says nothing of it (ATC-295).
TEST(the_post_says_the_session_continues) {
    struct sproto_note n = note("{\"repo\":\"o/r\",\"url\":\"https://pr/9\",\"merged\":100}");
    struct sproto_delivery d =
        delivery("{\"done\":true,\"ticket\":\"https://op/wp/ATC-295\",\"continues\":true}");
    struct buf post = fresh();
    sproto_delivery_post(&d, &n, none, at(400), &post);
    EXPECT_CONTAINS(B(post), "| continues | session woken once its PRs land; ticket left open |");
    buf_clear(&d.ticket);
    buf_clear(&post);
    sproto_delivery_post(&d, &n, none, at(400), &post);
    EXPECT_CONTAINS(B(post), "| continues | session woken once its PRs land |");
    d.continues = false;
    buf_clear(&post);
    sproto_delivery_post(&d, &n, none, at(400), &post);
    EXPECT_NOT_CONTAINS(B(post), "continues");
    buf_drop(&post);
    decl_drop(&sproto_delivery_decl, &d);
    decl_drop(&sproto_note_decl, &n);
}

// The delivered post says a PC failed and leaves why to its Claude rows, as at-update said it, and
// names an applied commit by what it did, linked, not by its hash (SO-12).
TEST(the_delivered_post_says_what_happened_in_its_own_words) {
    struct sproto_note n = note("{\"repo\":\"o/tool\",\"host\":\"forgejo.example\",\"url\":\"https://pr/9\","
                                "\"title\":\"Make it\",\"merged\":100}");
    struct sproto_delivery d = delivery(
        "{\"done\":true,\"targets\":["
        "{\"repo\":\"o/tool\",\"tag\":\"v1.0.2\",\"releaseURL\":\"https://rel\",\"tool\":\"tool\",\"released\":true,"
        "\"done\":true,\"pcs\":[{\"name\":\"nelsonpc\",\"version\":\"v1.0.2\"},{\"name\":\"upstairspc\","
        "\"failed\":\"Copy-Item: access denied: C:\\\\Program Files\\\\tool.exe (exit status 1)\\nmore\"}],"
        "\"steps\":[{\"stage\":\"" SPROTO_STAGE_RELEASE "\",\"at\":200,\"took\":100}]},"
        "{\"repo\":\"o/nas-backup\",\"applier\":\"homesvc/nas\",\"nasCommit\":\"4f2a9c1e0b7d55aa\",\"released\":true,"
        "\"deployed\":true,\"onNAS\":true,\"done\":true,\"steps\":[{\"stage\":\"" SPROTO_STAGE_APPLY "\",\"at\":300}]}]}");
    struct buf post = fresh();
    sproto_delivery_post(&d, &n, none, at(400), &post);
    EXPECT_CONTAINS(B(post), "| upstairspc | tool: failed |");
    EXPECT_CONTAINS(B(post), "| homesvc/nas | nas-backup "
                             "[applied](https://forgejo.example/o/nas-backup/commit/4f2a9c1e0b7d55aa) |");
    EXPECT_CONTAINS(B(post), "| upstairspc failed | Copy-Item: access denied: C:\\\\Program Files\\\\tool.exe (exit "
                             "status 1) |");
    struct sproto_rows rows = {0};
    sproto_delivery_carried(&d, &n, alloc_heap(), &rows);
    for (size_t i = 0; i < rows.len; i++) {
        EXPECT_NOT_CONTAINS(B(rows.items[i].value), "access denied");
    }
    sproto_rows_drop(&rows);
    buf_drop(&post);
    decl_drop(&sproto_delivery_decl, &d);
    decl_drop(&sproto_note_decl, &n);
}
