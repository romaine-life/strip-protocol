// The Rust's unit tests of the strip's words (gostr.rs, notice.rs, approval.rs, apply.rs,
// gourl.rs and client.rs's durations), carried over.
#include "sproto.h"

#include <test_harness.h>

#include "../src/internal.h"

#define B(b) buf_str(&(b))

// The text a function appends, for the caller to drop.
static struct buf fresh(void) {
    struct buf b;
    buf_init(&b, alloc_heap());
    return b;
}

static void put(struct buf *b, const char *s) {
    sproto_set(b, alloc_heap(), str_from(s));
}

TEST(path_base_is_gos) {
    const char *cases[][2] = {{"", "."},      {"/", "/"}, {"///", "/"},           {"a/b", "b"},
                              {"a/b/", "b"}, {"o/r", "r"}, {"noslash", "noslash"}};
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        EXPECT_STR_EQ(sproto_path_base(str_from(cases[i][0])), str_from(cases[i][1]));
    }
}

TEST(a_cut_ends_in_an_ellipsis) {
    const char *cases[][3] = {{"abc", "3", "abc"}, {"abcd", "3", "ab\xE2\x80\xA6"}, {"a  cd", "4", "a\xE2\x80\xA6"}};
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        struct buf b = fresh();
        sproto_cut_width(str_from(cases[i][0]), (size_t)(cases[i][1][0] - '0'), &b);
        EXPECT_STR_EQ(B(b), str_from(cases[i][2]));
        buf_drop(&b);
    }
    struct buf b = fresh();
    sproto_one_line(STR(" a\r\n b \t c\xE2\x80\xA8"), &b);
    EXPECT_STR_EQ(B(b), STR("a b c"));
    buf_drop(&b);
}

// A notice is the system's report: a heading and a table of facts (AGT-45), with the PR named by
// its title, an empty value left out, and plain text kept from reading as markdown or breaking its
// row.
TEST(a_notice_is_a_heading_and_a_table) {
    struct sproto_notice n;
    sproto_notice_new(&n, alloc_heap(), STR("Release failed"), STR("Fix [the] box"), STR("https://pr/7"));
    sproto_notice_text(&n, STR("commit"), STR("m1"));
    sproto_notice_text(&n, STR("empty"), STR(""));
    sproto_notice_text(&n, STR("check"), STR("Suite go / check_test (pull_request)"));
    sproto_notice_text(&n, STR("error"), STR("first line\nsecond | line"));
    struct buf link = fresh();
    sproto_link(STR("run 19"), STR("https://run/19"), &link);
    sproto_notice_row(&n, STR("run"), B(link));
    buf_clear(&link);
    sproto_link(STR(""), STR("https://pulls/3"), &link);
    sproto_notice_row(&n, STR("untitled"), B(link));
    sproto_notice_claude(&n, STR("empty"), STR(" "));
    struct buf got = fresh();
    sproto_notice_write(&n, &got);
    EXPECT_STR_EQ(B(got), STR("**Release failed**\n\n"
                              "| | |\n|---|---|\n"
                              "| PR | [Fix \\[the\\] box](https://pr/7) |\n"
                              "| commit | m1 |\n"
                              "| check | Suite go / check\\_test (pull\\_request) |\n"
                              "| error | first line second \\| line |\n"
                              "| run | [run 19](https://run/19) |\n"
                              "| untitled | https://pulls/3 |"));
    buf_drop(&got);
    buf_drop(&link);
    sproto_notice_drop(&n);
}

// What only Claude needs follows the post, after the for-claude comment (ATC-178).
TEST(a_notices_claude_rows_follow_the_for_claude_comment) {
    struct sproto_notice n;
    sproto_notice_new(&n, alloc_heap(), STR("Release failed"), STR("Fix the box"), STR("https://pr/7"));
    struct buf code = fresh();
    sproto_code(STR("pull-request logs https://run/19"), &code);
    sproto_notice_claude(&n, STR("log"), B(code));
    sproto_notice_text(&n, STR("commit"), STR("m1"));
    buf_clear(&code);
    sproto_code(STR("strip-owner rerun https://pr/7"), &code);
    buf_put(&code, STR(",\nfor a fault | outside it"));
    sproto_notice_claude(&n, STR("rerun"), B(code));
    sproto_notice_claude(&n, STR("empty"), STR(""));
    sproto_notice_row(&n, STR("waiting for"), STR("a release"));
    struct buf got = fresh();
    sproto_notice_write(&n, &got);
    EXPECT_STR_EQ(B(got), STR("**Release failed**\n\n"
                              "| | |\n|---|---|\n"
                              "| PR | [Fix the box](https://pr/7) |\n"
                              "| commit | m1 |\n"
                              "| waiting for | a release |\n"
                              "\n<!-- for-claude -->\n\n"
                              "| | |\n|---|---|\n"
                              "| log | `pull-request logs https://run/19` |\n"
                              "| rerun | `strip-owner rerun https://pr/7`, for a fault \\| outside it |"));
    buf_drop(&got);
    buf_drop(&code);
    sproto_notice_drop(&n);
}

// A step's facts join a notice's Claude rows, or start them (AHT-221).
TEST(with_claude_adds_to_the_claude_rows) {
    struct sproto_notice n;
    sproto_notice_new(&n, alloc_heap(), STR("Install failed"), STR(""), STR("https://pr/7"));
    sproto_notice_text(&n, STR("step"), STR("installing tool v1"));
    struct buf plain = fresh();
    sproto_notice_write(&n, &plain);
    sproto_notice_drop(&n);

    struct sproto_row rows[] = {{STR("this step"), STR("a *run*")}, {STR("then"), STR("")}};
    struct buf got = fresh();
    struct buf want = fresh();
    sproto_with_claude(B(plain), rows, 2, &got);
    buf_put(&want, B(plain));
    buf_put(&want, STR("\n\n" SPROTO_FOR_CLAUDE "\n\n| | |\n|---|---|\n| this step | a \\*run\\* |"));
    EXPECT_STR_EQ(B(got), B(want));

    sproto_notice_new(&n, alloc_heap(), STR("Release failed"), STR(""), STR("https://pr/7"));
    sproto_notice_claude(&n, STR("log"), STR("`pull-request logs x`"));
    struct buf with_rows = fresh();
    sproto_notice_write(&n, &with_rows);
    sproto_notice_drop(&n);
    struct sproto_row one[] = {{STR("this step"), STR("a run")}};
    buf_clear(&got);
    buf_clear(&want);
    sproto_with_claude(B(with_rows), one, 1, &got);
    buf_put(&want, B(with_rows));
    buf_put(&want, STR("\n| this step | a run |"));
    EXPECT_STR_EQ(B(got), B(want));

    buf_clear(&got);
    sproto_with_claude(B(plain), nullptr, 0, &got);
    EXPECT_STR_EQ(B(got), B(plain));
    buf_drop(&with_rows);
    buf_drop(&want);
    buf_drop(&got);
    buf_drop(&plain);
}

STATUS static enum status check(const char *session, const char *kind, const char *scope, const char *reason,
                         int64_t minutes, struct error *err) {
    struct sproto_approval_request r = {0};
    put(&r.session, session);
    put(&r.kind, kind);
    put(&r.scope, scope);
    put(&r.reason, reason);
    r.minutes = minutes;
    enum status s = sproto_approval_check(&r, err);
    decl_drop(&sproto_approval_request_decl, &r);
    return s;
}

TEST(an_approval_request_is_checked) {
    struct error err;
    EXPECT_EQ(check("s", SPROTO_APPROVAL_SCOPED, "ssh upstairspc", "why", 30, &err), status_ok);
    EXPECT_EQ(check("s", SPROTO_APPROVAL_AZURE, "", "why", 0, &err), status_ok);
    char long_reason[502];
    for (size_t i = 0; i < 501; i++) {
        long_reason[i] = 'x';
    }
    long_reason[501] = 0;
    EXPECT_NE(check("", SPROTO_APPROVAL_SCOPED, "cluster", "why", 0, &err), status_ok);
    EXPECT_NE(check("s", "root", "", "why", 0, &err), status_ok);
    // strip-owner continue now (ATC-295).
    EXPECT_NE(check("s", "continue", "", "why", 0, &err), status_ok);
    EXPECT_NE(check("s", SPROTO_APPROVAL_SCOPED, " ", "why", 0, &err), status_ok);
    EXPECT_NE(check("s", SPROTO_APPROVAL_AZURE, "cluster", "why", 0, &err), status_ok);
    EXPECT_NE(check("s", SPROTO_APPROVAL_AZURE, "", " ", 0, &err), status_ok);
    EXPECT_NE(check("s", SPROTO_APPROVAL_AZURE, "", long_reason, 0, &err), status_ok);
    EXPECT_NE(check("s", SPROTO_APPROVAL_AZURE, "", "why", 481, &err), status_ok);
}

// A session asking for break-glass is told it is Nelson's to give, and the scoped route (ATC-293).
TEST(break_glass_is_nelsons_to_give) {
    struct error err;
    CHECK_NE(check("s", SPROTO_APPROVAL_BREAK_GLASS, "", "why", 0, &err), status_ok);
    EXPECT_STR_EQ(error_text(&err), STR(SPROTO_BREAK_GLASS_REFUSED));
}

TEST(a_job_page_is_its_path) {
    const char *cases[][2] = {
        {"/o/r/actions/runs/1336/jobs/13", "/o/r/actions/runs/1336/jobs/13"},
        {"https://forgejo.romaine.life/o/r/actions/runs/1336/jobs/13/attempt/1", "/o/r/actions/runs/1336/jobs/13"},
        {"/o/r/actions/runs/1336/jobs/13/", "/o/r/actions/runs/1336/jobs/13"},
        {"/o/r/actions/runs/x/jobs/13", ""},
        {"/o/r/actions/runs/1/jobs/2/attempt/", ""},
        {"", ""},
    };
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        struct buf b = fresh();
        sproto_job_path(str_from(cases[i][0]), &b);
        EXPECT_STR_EQ(B(b), str_from(cases[i][1]));
        buf_drop(&b);
    }
}

// gourl.rs's paths_are_gos, through a job page: a URL Go parses gives its path (so a job page
// behind a host is found), and one it refuses is read as a path itself.
TEST(paths_are_gos) {
    const char *cases[][2] = {
        {"https://h/o/r/actions/runs/1/jobs/2", "/o/r/actions/runs/1/jobs/2"},
        {"/o/r/actions/runs/1/jobs/2%2F", "/o/r/actions/runs/1/jobs/2"},
        {"//h/o/r/actions/runs/1/jobs/2", "/o/r/actions/runs/1/jobs/2"},
        {"https://h:80/o/r/actions/runs/1/jobs/2", "/o/r/actions/runs/1/jobs/2"},
        {"https://u@h/o/r/actions/runs/1/jobs/2#f", "/o/r/actions/runs/1/jobs/2"},
        {"/o/r/actions/runs/1/jobs/2?q", "/o/r/actions/runs/1/jobs/2"},
        {"/o/r/actions/runs/1/jobs/2?", "/o/r/actions/runs/1/jobs/2"},
        // Refused by Go, so read as the text it is: none of them a job page.
        {"https://h:x/o/r/actions/runs/1/jobs/2", ""},
        {"https://h/o/r/actions/runs/1/jobs/2#%zz", ""},
        {"/o/r/actions/runs/1/jobs/2%zz", ""},
        // A scheme with no slash after it has an empty path.
        {"a:/o/r/actions/runs/1/jobs/2", "/o/r/actions/runs/1/jobs/2"},
        {"a:o/r/actions/runs/1/jobs/2", ""},
        {"/a%20b/r/actions/runs/1/jobs/2", "/a b/r/actions/runs/1/jobs/2"},
        {"///o/r/actions/runs/1/jobs/2", ""},
    };
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        struct buf b = fresh();
        sproto_job_path(str_from(cases[i][0]), &b);
        EXPECT_STR_EQ(B(b), str_from(cases[i][1]));
        buf_drop(&b);
    }
}

TEST(durations_are_said_as_go_says_them) {
    const struct {
        int64_t ns;
        const char *want;
    } cases[] = {
        {INT64_C(120000000000), "2m0s"}, {INT64_C(1000000000), "1s"},   {INT64_C(500000000), "500ms"},
        {INT64_C(1500000000), "1.5s"},   {INT64_C(3661000000000), "1h1m1s"}, {0, "0s"},
        {1500, "1.5\xC2\xB5s"},           {7, "7ns"},                     {-INT64_C(2000000000), "-2s"},
    };
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        struct buf b = fresh();
        sproto_go_duration(cases[i].ns, &b);
        EXPECT_STR_EQ(B(b), str_from(cases[i].want));
        buf_drop(&b);
    }
}

TEST(bytes_are_base64_as_go_holds_them) {
    struct buf b = fresh();
    sproto_bytes_encode(STR("strip state"), &b);
    EXPECT_STR_EQ(B(b), STR("c3RyaXAgc3RhdGU="));
    struct buf back = fresh();
    struct error err;
    CHECK_EQ(sproto_bytes_decode(B(b), &back, &err), status_ok);
    EXPECT_STR_EQ(B(back), STR("strip state"));
    buf_clear(&back);
    CHECK_NE(sproto_bytes_decode(STR("c3R!"), &back, &err), status_ok);
    EXPECT_STR_EQ(error_text(&err), STR("illegal base64 data at input byte 3"));
    buf_drop(&back);
    buf_drop(&b);
}
