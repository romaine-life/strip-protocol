// The strip's protocol (ix/strip-protocol, ORD-129): what every program that talks to strip-owner
// shares. The records and their JSON, the notices and posts in strip-owner's words, and the
// client that calls strip-owner, in the one process. The C port of the Rust crate, which ported the Go
// package records; the Rust is in this repository's history.
//
// Strings are base's str; owned text is base's struct buf; a record's text fields are bufs a read
// or the caller filled, given back by decl_drop with the record's type. Text a function makes is
// appended to its struct buf *out.
#ifndef SPROTO_H
#define SPROTO_H

#include <base.h>
#include <decl.h>
#include <stdint.h>

// ---- the records (note.go, deliver.go, ciload.go, the requests)
//
// Every record reads as Go's encoding/json reads it (a missing field is empty, null is empty) and
// writes as Go's omitempty tags say, through decl.

// A check's state.
#define SPROTO_CHECK_PASSED "passed"
#define SPROTO_CHECK_FAILED "failed"
#define SPROTO_CHECK_WARNING "warning"
#define SPROTO_CHECK_RUNNING "running"
#define SPROTO_CHECK_WAITING "waiting"
#define SPROTO_CHECK_SKIPPED "skipped"
#define SPROTO_CHECK_NEVER_RAN "never ran"

// One CI check on a PR's head. usual is filled in when a conversation is read.
#define SPROTO_CHECK(X)                                                                                            \
    X(string, name, "name")                                                                                        \
    X(string, state, "state")                                                                                      \
    X(i64, started, "started", .flags = DECL_OMIT_EMPTY)                                                           \
    X(i64, took, "took", .flags = DECL_OMIT_EMPTY)                                                                 \
    X(i64, usual, "usual", .flags = DECL_OMIT_EMPTY)                                                               \
    X(string, url, "url", .flags = DECL_OMIT_EMPTY)
DECL_RECORD(sproto_check, SPROTO_CHECK);

// A step a PR has still to go through: its name as it shows once done, and how long it usually
// takes, 0 when unknown.
#define SPROTO_STEP_TO_COME(X)                                                                                     \
    X(string, step, "step")                                                                                        \
    X(i64, usual, "usual", .flags = DECL_OMIT_EMPTY)
DECL_RECORD(sproto_step_to_come, SPROTO_STEP_TO_COME);

// One PR's state as a tool decided it (note.go). host is "" for GitHub.
#define SPROTO_NOTE(X)                                                                                             \
    X(string, host, "host", .flags = DECL_OMIT_EMPTY)                                                              \
    X(string, repo, "repo")                                                                                        \
    X(i64, number, "number")                                                                                       \
    X(string, title, "title")                                                                                      \
    X(string, url, "url")                                                                                          \
    X(string, state, "state")                                                                                      \
    X(string, detail, "detail")                                                                                    \
    X(i64, updated, "updated")                                                                                     \
    X(string, pane, "pane")                                                                                        \
    X(string, session, "session")                                                                                  \
    X(string, head, "head", .flags = DECL_OMIT_EMPTY)                                                              \
    X(list(record(sproto_check)), checks, "checks", .flags = DECL_OMIT_EMPTY)                                      \
    X(i64, opened, "opened", .flags = DECL_OMIT_EMPTY)                                                             \
    X(i64, merged, "merged", .flags = DECL_OMIT_EMPTY)                                                             \
    X(i64, usual, "usual", .flags = DECL_OMIT_EMPTY)                                                               \
    X(string, queue, "queue", .flags = DECL_OMIT_EMPTY)                                                            \
    X(string, ahead, "ahead", .flags = DECL_OMIT_EMPTY)                                                            \
    X(i64, ci_started, "ciStarted", .flags = DECL_OMIT_EMPTY)                                                      \
    X(i64, ci_finished, "ciFinished", .flags = DECL_OMIT_EMPTY)                                                    \
    X(string, merge, "merge", .flags = DECL_OMIT_EMPTY)                                                            \
    X(string, release, "release", .flags = DECL_OMIT_EMPTY)                                                        \
    X(i64, release_started, "releaseStarted", .flags = DECL_OMIT_EMPTY)                                            \
    X(i64, released, "released", .flags = DECL_OMIT_EMPTY)                                                        \
    X(string, release_run, "releaseRun", .flags = DECL_OMIT_EMPTY)                                                 \
    X(i64, usual_ci, "usualCI", .flags = DECL_OMIT_EMPTY)                                                          \
    X(i64, usual_release, "usualRelease", .flags = DECL_OMIT_EMPTY)                                                \
    X(i64, usual_total, "usualTotal", .flags = DECL_OMIT_EMPTY)                                                    \
    X(string, delivery, "delivery", .flags = DECL_OMIT_EMPTY)                                                      \
    X(string, delivery_stage, "deliveryStage", .flags = DECL_OMIT_EMPTY)                                           \
    X(string, delivery_step, "deliveryStep", .flags = DECL_OMIT_EMPTY)                                             \
    X(string, delivery_subject, "deliverySubject", .flags = DECL_OMIT_EMPTY)                                       \
    X(i64, delivery_usual, "deliveryUsual", .flags = DECL_OMIT_EMPTY)                                              \
    X(i64, delivery_late, "deliveryLate", .flags = DECL_OMIT_EMPTY)                                                \
    X(string, problem, "problem", .flags = DECL_OMIT_EMPTY)                                                        \
    X(bool, delivered, "delivered", .flags = DECL_OMIT_EMPTY)                                                      \
    X(list(record(sproto_step_to_come)), to_come, "toCome", .flags = DECL_OMIT_EMPTY)
DECL_RECORD(sproto_note, SPROTO_NOTE);

// Everything the strip keeps for one conversation. state is the strip package's own bytes, as Go's
// []byte is in JSON: base64 text (sproto_bytes_encode / _decode), none for Go's nil.
#define SPROTO_CONVERSATION(X)                                                                                     \
    X(i64, version, "Version")                                                                                     \
    X(opt(string), state, "State")                                                                                 \
    X(opt(list(record(sproto_note))), prs, "PRs")                                                                  \
    X(opt(list(record(sproto_note))), history, "History")
DECL_RECORD(sproto_conversation, SPROTO_CONVERSATION);

// The name a whole PR's time goes under, opened to merged, and the stages' names beside the
// checks'.
#define SPROTO_WHOLE_PR ""
#define SPROTO_STAGE_CI "@ci"
#define SPROTO_STAGE_RELEASE "@release"
#define SPROTO_STAGE_TOTAL "@ci-to-release"

// One finished thing's time. source says which run it was, so reading the same PR again counts
// once: a head for a check, a PR for a whole PR.
#define SPROTO_TIMING(X)                                                                                           \
    X(string, repo, "Repo")                                                                                        \
    X(string, name, "Name")                                                                                        \
    X(string, source, "Source")                                                                                    \
    X(i64, seconds, "Seconds")                                                                                     \
    X(i64, at, "At")
DECL_RECORD(sproto_timing, SPROTO_TIMING);

// A list of timings, as sproto_finished gives them.
struct sproto_timings {
    struct allocator *a;
    struct sproto_timing *items;
    size_t len;
    size_t cap;
};

// The workflow run and the job a pr-events message carries (FORGEJO-56). labels is none for Go's
// nil slice, written as null.
#define SPROTO_RUN_EVENT(X)                                                                                        \
    X(i64, id, "id")                                                                                               \
    X(i64, number, "number")                                                                                       \
    X(string, workflow, "workflow")                                                                                \
    X(string, event, "event")                                                                                      \
    X(string, status, "status")                                                                                    \
    X(string, url, "url")
DECL_RECORD(sproto_run_event, SPROTO_RUN_EVENT);

#define SPROTO_JOB_EVENT(X)                                                                                        \
    X(i64, id, "id")                                                                                               \
    X(i64, attempt, "attempt")                                                                                     \
    X(string, name, "name")                                                                                        \
    X(string, status, "status")                                                                                    \
    X(opt(list(string)), labels, "labels")                                                                         \
    X(string, url, "url")
DECL_RECORD(sproto_job_event, SPROTO_JOB_EVENT);

// ---- the requests strip-owner answers, as the JSON of a method's params

// Names a conversation: id is the store's key, session what PRs link to.
#define SPROTO_CONVERSATION_REF(X)                                                                                 \
    X(string, id, "ID")                                                                                            \
    X(string, session, "Session")
DECL_RECORD(sproto_conversation_ref, SPROTO_CONVERSATION_REF);

// Store.Save's; state as sproto_conversation's.
#define SPROTO_SAVE_REQUEST(X)                                                                                     \
    X(string, id, "ID")                                                                                            \
    X(i64, version, "Version")                                                                                     \
    X(opt(string), state, "State")
DECL_RECORD(sproto_save_request, SPROTO_SAVE_REQUEST);

// The events "repo" OpenProject's work package changes bump, which wp wait waits on.
#define SPROTO_WORK_PACKAGES "@openproject"

// Asks for the next event on repo after seq, for at most seconds.
#define SPROTO_WAIT_REQUEST(X)                                                                                     \
    X(string, repo, "Repo")                                                                                        \
    X(u64, seq, "Seq")                                                                                             \
    X(i64, seconds, "Seconds")
DECL_RECORD(sproto_wait_request, SPROTO_WAIT_REQUEST);

// Where a repo's events stand, and whether anything is listening for them.
#define SPROTO_MARK(X)                                                                                             \
    X(u64, seq, "Seq")                                                                                             \
    X(bool, listening, "Listening")
DECL_RECORD(sproto_mark, SPROTO_MARK);

// Names who holds, and what for.
#define SPROTO_HOLD_REQUEST(X)                                                                                     \
    X(string, session, "session")                                                                                  \
    X(string, label, "label")
DECL_RECORD(sproto_hold_request, SPROTO_HOLD_REQUEST);

// One account reading: who it is of, when it was read (Unix seconds) and what Claude answered
// (JSON, none for Go's nil, written as null).
#define SPROTO_ACCOUNT_READING(X)                                                                                  \
    X(string, provider, "provider")                                                                                \
    X(i64, observed, "observed")                                                                                   \
    X(opt(raw), reading, "reading")
DECL_RECORD(sproto_account_reading, SPROTO_ACCOUNT_READING);

// An ask.
#define SPROTO_ASK_REQUEST(X)                                                                                      \
    X(string, session, "session")                                                                                  \
    X(string, text, "text")
DECL_RECORD(sproto_ask_request, SPROTO_ASK_REQUEST);

// Asks strip-owner to run a merged PR's failed release again.
#define SPROTO_RERUN_REQUEST(X)                                                                                    \
    X(record(sproto_note), note, "note")                                                                           \
    X(string, reason, "reason")                                                                                    \
    X(string, session, "session", .flags = DECL_OMIT_EMPTY)
DECL_RECORD(sproto_rerun_request, SPROTO_RERUN_REQUEST);

// Names a PR and the session claiming it (own), going on once it lands (continue, ATC-295), or
// waiting on it from outside (remote-wait).
#define SPROTO_NOTE_SESSION(X)                                                                                     \
    X(record(sproto_note), note, "note")                                                                           \
    X(string, session, "session")
DECL_RECORD(sproto_own_request, SPROTO_NOTE_SESSION);
DECL_RECORD(sproto_continue_request, SPROTO_NOTE_SESSION);
DECL_RECORD(sproto_remote_wait_request, SPROTO_NOTE_SESSION);

// The owner, from, giving a PR's landing to to, "" to free it.
#define SPROTO_GIVE_REQUEST(X)                                                                                     \
    X(record(sproto_note), note, "note")                                                                           \
    X(string, from, "from")                                                                                        \
    X(string, to, "to", .flags = DECL_OMIT_EMPTY)
DECL_RECORD(sproto_give_request, SPROTO_GIVE_REQUEST);

// Go's []byte as its JSON holds it: bytes as standard base64 (sproto_bytes_encode), and base64
// text back to bytes, failing as Go's "illegal base64 data at input byte N".
void sproto_bytes_encode(str bytes, struct buf *out);
STATUS enum status sproto_bytes_decode(str text, struct buf *out, struct error *err);

// ---- a note's names and states (note.go)

// Names a PR across hosts ("host/repo#12"); a commit handed over is named by its sha
// ("host/repo@sha").
void sproto_note_key(const struct sproto_note *n, struct buf *out);
// The record is a commit made straight to a default branch and handed over with no PR (AGT-55).
bool sproto_note_commit(const struct sproto_note *n);
// How the strip names it: "#12" for a PR, a commit by its sha's first 7.
void sproto_note_ref(const struct sproto_note *n, struct buf *out);
// A state that never changes again: merged or closed.
bool sproto_note_done(const struct sproto_note *n);
// A merged PR whose release run hasn't finished.
bool sproto_note_releasing(const struct sproto_note *n);
// Something the panel shows as running time is still under way: its CI, its release or a check.
bool sproto_note_running(const struct sproto_note *n);

// The phases of a PR handed over, as claude-harness's "Waiting on ..." row names them (AGT-48).
#define SPROTO_PHASE_CI "CI"
#define SPROTO_PHASE_MERGE "merge"
#define SPROTO_PHASE_MAIN_CI "main CI"
#define SPROTO_PHASE_DELIVERY "delivery"

// Where a PR handed over stands on its way to delivered: one of the phases above.
str sproto_note_phase(const struct sproto_note *n);
// The PR as a post's row names it: its title cut to fit, linked to its page; its address alone
// when it has no title.
void sproto_note_cell(const struct sproto_note *n, struct buf *out);
// The PR as a notice's heading names it: its title cut to fit, as plain text, or its repo and
// number.
void sproto_head_title(const struct sproto_note *n, struct buf *out);

// The times a read of n adds, appended to out (its items the caller's to drop with
// sproto_timing_decl): each check that passed on its head, and the whole PR once it merged with
// every check through.
void sproto_finished(const struct sproto_note *n, struct allocator *a, struct sproto_timings *out);
void sproto_timings_drop(struct sproto_timings *t);

// Where this user's state lives: $XDG_STATE_HOME, else ~/.local/state; and strip-owner's folder
// in it, with its database, lock and log. Appended to out.
void sproto_base(struct buf *out);
void sproto_dir(struct buf *out);

// ---- notices (notice.go): a bold heading, then a table of facts, and what only the session
// needs after the for-claude comment (ATC-155, ATC-178)

#define SPROTO_FOR_CLAUDE "<!-- for-claude -->"

// A notice being built: its heading, its rows, and its rows for Claude.
struct sproto_notice {
    struct allocator *a;
    struct buf head;
    struct buf rows;   // "| key | value |\n" each
    struct buf claude; // the same, for Claude
};

// A notice headed head with no rows yet.
void sproto_notice_init(struct sproto_notice *n, struct allocator *a, str head);
// A notice headed head about the PR at url, named by its title where it has one.
void sproto_notice_new(struct sproto_notice *n, struct allocator *a, str head, str title, str url);
void sproto_notice_drop(struct sproto_notice *n);
// Adds key's row, unless value is empty once trimmed. value is markdown; a line break in it
// becomes a space, as a table row is one line.
void sproto_notice_row(struct sproto_notice *n, str key, str value);
// Adds key's row to the part only Claude needs, unless value is empty.
void sproto_notice_claude(struct sproto_notice *n, str key, str value);
// Adds key's row with value as plain text, escaped so nothing in it reads as markdown.
void sproto_notice_text(struct sproto_notice *n, str key, str value);
// Adds what another program said, source naming it, to the part only Claude needs, as plain text.
void sproto_notice_said(struct sproto_notice *n, str source, str text);
// The notice as markdown, appended to out: the heading and its table, then, where it has Claude
// rows, the for-claude comment and their table.
void sproto_notice_write(const struct sproto_notice *n, struct buf *out);

// One row of a table: a key and its value.
struct sproto_row {
    str key;
    str value;
};

// A notice's text with rows added to its Claude rows, which come last, appended to out. values
// are plain text.
void sproto_with_claude(str text, const struct sproto_row *rows, size_t count, struct buf *out);
// text linked to url, markdown that shows as the text; appended to out.
void sproto_link(str text, str url, struct buf *out);
// s as inline code, for a command a session runs; appended to out.
void sproto_code(str s, struct buf *out);
// Escapes what would end a table cell early (Go's TableCell); appended to out.
void sproto_table_cell(str s, struct buf *out);

// ---- deliveries (deliver.go): a PR handed over is followed until it is delivered (AHT-69)

// A repo started on a bump, until its release carries it; a release published, until at-update
// installed it here; a release published, until the cluster runs it; the cluster done, until its
// applier applied it (named for the NAS, the first applier).
#define SPROTO_STAGE_DOWNSTREAM "@downstream"
#define SPROTO_STAGE_INSTALL "@install"
#define SPROTO_STAGE_CLUSTER "@cluster"
#define SPROTO_STAGE_APPLY "@nas"

// The steps of a delivery, each the verb of what a target waits for.
#define SPROTO_STEP_COPYING "copying"
#define SPROTO_STEP_TAKING "taking"
#define SPROTO_STEP_RELEASING "releasing"
#define SPROTO_STEP_ROLLING_OUT "rolling out"
#define SPROTO_STEP_READING "reading"
#define SPROTO_STEP_APPLYING "applying"
#define SPROTO_STEP_INSTALLING "installing"

// The release run's job that delivers a release to the home PCs.
#define SPROTO_JOB_DELIVER "deliver"

// A repo's usual seconds for a stage, 0 when unknown.
struct sproto_usual {
    int64_t (*seconds)(void *context, str repo, str stage);
    void *context;
};

// A moment in a zone: now (Unix seconds) and the zone's offset from UTC at any moment, in seconds
// east; nullptr for this PC's zone (platform_utc_offset).
struct sproto_clock {
    int64_t now;
    int32_t (*offset)(int64_t unix_seconds);
};

// Go's ClockAt: a moment as a post says it, "3:04 PM", with the date ("Jan 2 3:04 PM") on a day
// other than now's, both in now's zone. Appended to out.
void sproto_clock_at(int64_t at, struct sproto_clock now, struct buf *out);
// Go's Took: seconds as the strip says them, "45s", "12m", "1h05m". Appended to out.
void sproto_took(int64_t seconds, struct buf *out);

// A home PC's result of installing a release, as at-update there said it.
#define SPROTO_PC_RESULT(X)                                                                                        \
    X(string, name, "name")                                                                                        \
    X(string, version, "version", .flags = DECL_OMIT_EMPTY)                                                        \
    X(string, failed, "failed", .flags = DECL_OMIT_EMPTY)                                                          \
    X(bool, away, "away", .flags = DECL_OMIT_EMPTY)                                                                \
    X(string, runs, "runs", .flags = DECL_OMIT_EMPTY)                                                              \
    X(i64, at, "at", .flags = DECL_OMIT_EMPTY)
DECL_RECORD(sproto_pc_result, SPROTO_PC_RESULT);

// The PC's result as the delivered post says it, appended to out.
void sproto_pc_result_text(const struct sproto_pc_result *r, str tool, struct buf *out);

// A step of a target's delivery that finished: its stage, when strip-owner saw it finish, and how
// long it took, 0 when it took none of ours.
#define SPROTO_STEP_DONE(X)                                                                                        \
    X(string, stage, "stage")                                                                                      \
    X(i64, at, "at")                                                                                               \
    X(i64, took, "took", .flags = DECL_OMIT_EMPTY)
DECL_RECORD(sproto_step_done, SPROTO_STEP_DONE);

// A refresh strip-owner asked of Argo CD on the home cluster for an app still before the change
// (ORD-1091): the app, when Argo CD had last compared it as it was asked ("" when the answer
// didn't say), and, once the refresh came and went with the app still before the change, Argo
// CD's events about it then, kept so what the session hears stays the same. One is asked an app,
// never again.
#define SPROTO_REFRESH(X)                                                                                          \
    X(string, app, "app")                                                                                          \
    X(string, before, "before", .flags = DECL_OMIT_EMPTY)                                                          \
    X(bool, failed, "failed", .flags = DECL_OMIT_EMPTY)                                                            \
    X(string, events, "events", .flags = DECL_OMIT_EMPTY)
DECL_RECORD(sproto_refresh, SPROTO_REFRESH);

// One repo the change has to reach: the PR's own, or one that takes it up (deliver.go). Their
// JSON names are kept from records written before them.
#define SPROTO_TARGET(X)                                                                                           \
    X(string, repo, "repo")                                                                                        \
    X(string, needs, "needs", .flags = DECL_OMIT_EMPTY)                                                            \
    X(string, mod_path, "modPath", .flags = DECL_OMIT_EMPTY)                                                       \
    X(bool, queue_bumps, "queueBumps", .flags = DECL_OMIT_EMPTY)                                                   \
    X(string, tag, "tag", .flags = DECL_OMIT_EMPTY)                                                                \
    X(string, release_url, "releaseURL", .flags = DECL_OMIT_EMPTY)                                                 \
    X(list(record(sproto_step_done)), steps, "steps", .flags = DECL_OMIT_EMPTY)                                    \
    X(i64, since, "since")                                                                                         \
    X(i64, started, "started", .flags = DECL_OMIT_EMPTY)                                                           \
    X(string, run, "run", .flags = DECL_OMIT_EMPTY)                                                                \
    X(string, retried, "retried", .flags = DECL_OMIT_EMPTY)                                                        \
    X(i64, reran, "reran", .flags = DECL_OMIT_EMPTY)                                                               \
    X(string, rerun_why, "rerunWhy", .flags = DECL_OMIT_EMPTY)                                                     \
    X(string, held, "held", .flags = DECL_OMIT_EMPTY)                                                              \
    X(string, delivered, "delivered", .flags = DECL_OMIT_EMPTY)                                                    \
    X(string, delivered_run, "deliveredRun", .flags = DECL_OMIT_EMPTY)                                             \
    X(string, retook, "retook", .flags = DECL_OMIT_EMPTY)                                                          \
    X(string, updated, "updated", .flags = DECL_OMIT_EMPTY)                                                        \
    X(string, unreleased, "unreleased", .flags = DECL_OMIT_EMPTY)                                                  \
    X(bool, released, "released", .flags = DECL_OMIT_EMPTY)                                                        \
    X(bool, followed, "followed", .flags = DECL_OMIT_EMPTY)                                                        \
    X(bool, deployed, "deployed", .flags = DECL_OMIT_EMPTY)                                                        \
    X(list(string), apps, "apps", .flags = DECL_OMIT_EMPTY)                                                        \
    X(string, cluster, "cluster", .flags = DECL_OMIT_EMPTY)                                                        \
    X(list(record(sproto_refresh)), refreshes, "refreshes", .flags = DECL_OMIT_EMPTY)                              \
    X(string, applier, "applier", .flags = DECL_OMIT_EMPTY)                                                        \
    X(bool, applied, "onNAS", .flags = DECL_OMIT_EMPTY)                                                            \
    X(string, applied_commit, "nasCommit", .flags = DECL_OMIT_EMPTY)                                               \
    X(string, applying, "nas", .flags = DECL_OMIT_EMPTY)                                                           \
    X(string, tool, "tool", .flags = DECL_OMIT_EMPTY)                                                              \
    X(list(record(sproto_pc_result)), pcs, "pcs", .flags = DECL_OMIT_EMPTY)                                        \
    X(bool, delivers, "homeSync", .flags = DECL_OMIT_EMPTY)                                                        \
    X(string, job, "deliveryJob", .flags = DECL_OMIT_EMPTY)                                                        \
    X(i64, late, "late", .flags = DECL_OMIT_EMPTY)                                                                 \
    X(bool, done, "done", .flags = DECL_OMIT_EMPTY)
// The fields' order is the JSON's, which decl writes in declared order, so the padding stays.
DECL_RECORD(sproto_target, SPROTO_TARGET);

// A merged PR's way to delivered. applied: a GitHub merge's Terraform apply passed. ticket: the
// work package the PR's description links. quiet: delivered without waking its session.
// continues: its session chose to go on after landing (ATC-295).
#define SPROTO_DELIVERY(X)                                                                                         \
    X(list(record(sproto_target)), targets, "targets", .flags = DECL_OMIT_EMPTY)                                   \
    X(bool, done, "done", .flags = DECL_OMIT_EMPTY)                                                                \
    X(bool, applied, "applied", .flags = DECL_OMIT_EMPTY)                                                          \
    X(string, ticket, "ticket", .flags = DECL_OMIT_EMPTY)                                                          \
    X(bool, quiet, "quiet", .flags = DECL_OMIT_EMPTY)                                                              \
    X(bool, continues, "continues", .flags = DECL_OMIT_EMPTY)
DECL_RECORD(sproto_delivery, SPROTO_DELIVERY);

// What the target is waiting for, in words (doing), and the stage it is measured by; both
// appended. Empty when it waits for nothing.
void sproto_target_step(const struct sproto_target *t, struct buf *doing, struct buf *stage);
// What the target's current step does, "" when it waits for nothing; what its step of stage
// does; what installs its release on a home PC ("at-update", AHT-231), whose list is where a PC's
// installs are read (AU-11): the steps' words name it only from here (ORD-952). Appended to out.
void sproto_target_does(const struct sproto_target *t, struct buf *out);
void sproto_target_does_stage(const struct sproto_target *t, str stage, struct buf *out);
str sproto_target_installer(const struct sproto_target *t);
// What the target's finished step of stage did, as the delivered post's Claude rows say it.
void sproto_target_did(const struct sproto_target *t, str stage, struct buf *out);
// What follows the target's current step, in order, ending at the delivered post.
void sproto_target_ahead(const struct sproto_target *t, struct buf *out);
// The Claude rows a notice about the target's current step carries: "this step" (does) and
// "then" (ahead), into does and then.
void sproto_target_facts(const struct sproto_target *t, struct buf *does, struct buf *then);

// The delivery is still being followed.
bool sproto_delivery_open(const struct sproto_delivery *d);
// What it waits for, with its usual time when known ("delivering" when it waits for none).
void sproto_delivery_doing(const struct sproto_delivery *d, struct sproto_usual usual, struct buf *out);
// The stage of what it waits for, "" when it waits for none.
str sproto_delivery_stage(const struct sproto_delivery *d);

// What it waits for as the strip draws it: its step, the step's subject, the step's usual seconds,
// and the limit it is late past; all empty when it waits for none.
struct sproto_now {
    str step;
    struct buf subject;
    int64_t usual;
    int64_t late;
};
void sproto_delivery_now(const struct sproto_delivery *d, struct sproto_usual usual, struct allocator *a,
                         struct sproto_now *out);
// The step sproto_delivery_now names, as the post keys a step done ("<stage> <repo>"), "" with
// none waiting; appended to out.
void sproto_delivery_now_key(const struct sproto_delivery *d, struct buf *out);
// What the session hears when the delivery is done (ATC-155): the releases, the PR and its work
// package, then each step's time, then what each step did, for Claude. Appended to out.
void sproto_delivery_post(const struct sproto_delivery *d, const struct sproto_note *n, struct sproto_usual usual,
                          struct sproto_clock now, struct buf *out);

// The rows the delivered post's first table keys what carries the change by; keys and values are
// the list's own (sproto_rows_drop).
struct sproto_rows {
    struct allocator *a;
    struct sproto_owned_row {
        struct buf key;
        struct buf value;
    } *items;
    size_t len;
    size_t cap;
};
void sproto_delivery_carried(const struct sproto_delivery *d, const struct sproto_note *n, struct allocator *a,
                             struct sproto_rows *out);
void sproto_rows_drop(struct sproto_rows *rows);

// ---- the held post (holdpost.go, ATC-183)

// In a table row's first cell, makes it the row claude-harness shows for the rows after it until a
// click opens them (ATC-223).
#define SPROTO_FOLD_MARK "<!-- fold -->"

// A cell's time so far, which claude-harness counts up each second ("<!-- since N -->").
void sproto_since_mark(int64_t at, struct buf *out);

// Drops the head's checks that say nothing from the held post.
struct sproto_hide {
    bool (*check)(void *context, const struct sproto_check *c);
    void *context;
};

// The CI load as strip-owner keeps it; below.
struct sproto_ci_load;

// The post for one PR, n as the strip shows it and d its delivery, headed by sproto_hold_heading.
void sproto_hold_post(const struct sproto_note *n, const struct sproto_delivery *d, struct sproto_usual usual,
                      struct sproto_hide hide, struct sproto_clock now, struct buf *out);
// The same post under head, with ci the CI load kept, nullptr for none (AGT-75).
void sproto_headed_hold_post(str head, const struct sproto_note *n, const struct sproto_delivery *d,
                             const struct sproto_ci_load *ci, struct sproto_usual usual, struct sproto_hide hide,
                             struct sproto_clock now, struct buf *out);
// What is under way for the PR, in the words of its phase.
void sproto_hold_heading(const struct sproto_note *n, struct buf *out);
// A remote wait's heading in the held block (AGT-59).
void sproto_remote_holding(const struct sproto_note *n, struct buf *out);
// The PR by its title, cut to fit, linked to its page.
void sproto_pr_link(const struct sproto_note *n, struct buf *out);

struct sproto_steps_to_come {
    struct allocator *a;
    struct sproto_step_to_come *items;
    size_t len;
    size_t cap;
};
// The steps n, with delivery d, has still to go through, read off last with delivery last_d, the
// last PR of its kind delivered on its repo; appended to out (drop each item with
// sproto_step_to_come_decl).
void sproto_steps_to_come(const struct sproto_note *n, const struct sproto_delivery *d, const struct sproto_note *last,
                          const struct sproto_delivery *last_d, struct sproto_usual usual, struct allocator *a,
                          struct sproto_steps_to_come *out);

// ---- the CI load (ciload.go and ciline.go)

// One job Forgejo has waiting for a runner or running on one. repo is owner/name; status
// "waiting" or "running"; seen when strip-owner first saw it waiting, 0 for a job only seen
// running.
#define SPROTO_CI_JOB(X)                                                                                           \
    X(i64, id, "id")                                                                                               \
    X(string, repo, "repo")                                                                                        \
    X(string, name, "name")                                                                                        \
    X(string, status, "status")                                                                                    \
    X(list(string), runs_on, "runsOn", .flags = DECL_OMIT_EMPTY)                                                   \
    X(string, url, "url", .flags = DECL_OMIT_EMPTY)                                                                \
    X(i64, seen, "seen", .flags = DECL_OMIT_EMPTY)
DECL_RECORD(sproto_ci_job, SPROTO_CI_JOB);

// A pull request in anvil's line: it carries the queue label.
#define SPROTO_QUEUED_PR(X)                                                                                        \
    X(string, repo, "repo")                                                                                        \
    X(i64, number, "number")                                                                                       \
    X(string, title, "title")                                                                                      \
    X(string, url, "url")                                                                                          \
    X(i64, since, "since", .flags = DECL_OMIT_EMPTY)
DECL_RECORD(sproto_queued_pr, SPROTO_QUEUED_PR);

// A Forgejo Actions runner as strip-owner last read it: idle, active or offline, and when it was
// first read offline, 0 while it is up.
#define SPROTO_CI_RUNNER(X)                                                                                        \
    X(string, name, "name")                                                                                        \
    X(string, status, "status")                                                                                    \
    X(list(string), labels, "labels", .flags = DECL_OMIT_EMPTY)                                                    \
    X(i64, offline_since, "offlineSince", .flags = DECL_OMIT_EMPTY)
DECL_RECORD(sproto_ci_runner, SPROTO_CI_RUNNER);

#define SPROTO_CI_LOAD(X)                                                                                          \
    X(i64, observed, "observed")                                                                                   \
    X(list(record(sproto_ci_job)), jobs, "jobs", .flags = DECL_OMIT_EMPTY)                                         \
    X(list(record(sproto_queued_pr)), queue, "queue", .flags = DECL_OMIT_EMPTY)                                    \
    X(i64, failed, "failed", .flags = DECL_OMIT_EMPTY)                                                             \
    X(string, error, "error", .flags = DECL_OMIT_EMPTY)                                                            \
    X(list(record(sproto_ci_runner)), runners, "runners", .flags = DECL_OMIT_EMPTY)                                \
    X(i64, runners_read, "runnersRead", .flags = DECL_OMIT_EMPTY)
DECL_RECORD(sproto_ci_load, SPROTO_CI_LOAD);

// Where a PR's waiting checks stand in Forgejo's line: the runners its first waiting job needs (as
// sproto_platform_of names them), when it was seen waiting, the jobs handed out before it, the
// jobs running that the same runners could take, when every runner able to take it was first read
// offline (0 when one is up), and whether no runner has its labels.
struct sproto_queue_place {
    struct buf platform;
    int64_t since;
    int64_t ahead;
    int64_t running;
    int64_t offline;
    bool no_runner;
};

// Whether a runner with labels is handed a job that runs on runs_on (a list(string)'s items).
bool sproto_takes(const struct buf *labels, size_t label_count, const struct buf *runs_on, size_t runs_on_count);
// Which runners a job runs on, by its runs-on labels, as Nelson sees them named; appended.
void sproto_platform_of(const struct buf *runs_on, size_t count, struct buf *out);
// The number of the run the job belongs to, read from its page, or 0.
int64_t sproto_ci_job_run(const struct sproto_ci_job *j);

// How many jobs run and wait; when the longest-waiting job was first seen waiting, 0 with none;
// whether anything runs or waits; when the earliest job began waiting with nothing running on its
// platform, 0 for none.
void sproto_ci_load_count(const struct sproto_ci_load *l, int64_t *running, int64_t *waiting);
int64_t sproto_ci_load_oldest_wait(const struct sproto_ci_load *l);
bool sproto_ci_load_busy(const struct sproto_ci_load *l);
int64_t sproto_ci_load_stalled(const struct sproto_ci_load *l);

// Each of these makes *out, a new load (owning nothing yet, its lists from a), from l:
// the reading read at now, jobs keeping the time they were first seen waiting and queued PRs
// the place l knew, unless the read found one;
void sproto_ci_load_next(const struct sproto_ci_load *l, int64_t now, const struct sproto_ci_job *jobs, size_t job_count,
                         const struct sproto_queued_pr *queue, size_t queue_count, struct allocator *a,
                         struct sproto_ci_load *out);
// l with a job's event, sent at at, applied;
void sproto_ci_load_with_job(const struct sproto_ci_load *l, str repo, const struct sproto_job_event *j, int64_t at,
                             struct allocator *a, struct sproto_ci_load *out);
// l with none of run number's jobs in repo;
void sproto_ci_load_without_run(const struct sproto_ci_load *l, str repo, int64_t number, struct allocator *a,
                                struct sproto_ci_load *out);
// l with q in anvil's line, in its place; l with the PR at url out of the line;
void sproto_ci_load_with_queued(const struct sproto_ci_load *l, const struct sproto_queued_pr *q, struct allocator *a,
                                struct sproto_ci_load *out);
void sproto_ci_load_without_queued(const struct sproto_ci_load *l, str url, struct allocator *a,
                                   struct sproto_ci_load *out);
// l with the runners read at now, each offline one keeping when it was first read offline.
void sproto_ci_load_with_runners(const struct sproto_ci_load *l, int64_t now, const struct sproto_ci_runner *runners,
                                 size_t count, struct allocator *a, struct sproto_ci_load *out);
// The queued PRs l already knows the place of (since > 0): their url and since, into out (a's).
struct sproto_known {
    struct allocator *a;
    struct sproto_known_pr {
        struct buf url;
        int64_t since;
    } *items;
    size_t len;
    size_t cap;
};
void sproto_ci_load_known(const struct sproto_ci_load *l, struct allocator *a, struct sproto_known *out);
void sproto_known_drop(struct sproto_known *k);
// The line for the PR whose checks are checks; false when none of them waits for a runner. *out
// is the caller's to drop (sproto_queue_place_drop).
bool sproto_ci_load_place(const struct sproto_ci_load *l, const struct sproto_check *checks, size_t count,
                          struct allocator *a, struct sproto_queue_place *out);
void sproto_queue_place_drop(struct sproto_queue_place *p);
// Where a PR's waiting checks stand, as the held post's line says it; appended to out.
void sproto_place_line(const struct sproto_queue_place *p, struct sproto_clock now, struct buf *out);

// ---- applying a job's event (AGT-44)

// A job page's path with no host or attempt, which names one job of one run, appended to out;
// nothing for what isn't a job's page (Go's regexp
// ^(/[^/]+/[^/]+/actions/runs/\d+/jobs/\d+)(?:/attempt/\d+)?/?$ over the URL's path).
void sproto_job_path(str page, struct buf *out);
// Applies the job's event, sent at at, to n's check row of the same job page; whether one matched
// (n is unchanged when none did).
bool sproto_apply_job(struct sproto_note *n, const struct sproto_job_event *j, int64_t at);
// The state and detail an open PR's checks give it (appended to state and detail), and whether it
// is settled: none pending or failing. Whatever the detail said after its first " · " is kept.
bool sproto_ci_state(const struct sproto_note *n, struct buf *state, struct buf *detail);

// ---- approvals (strip-owner approval)

#define SPROTO_APPROVAL_BREAK_GLASS "break-glass"
#define SPROTO_APPROVAL_AZURE "azure-access"
// A scoped grant (ATC-293): past owner-guard for one group of service clients and, for most, one
// target.
#define SPROTO_APPROVAL_SCOPED "scoped"
// What a session asking for break-glass hears.
#define SPROTO_BREAK_GLASS_REFUSED                                                                                 \
    "break-glass is Nelson's to give; ask for the scope owner-guard's refusal names: --kind scoped --scope ..."

// The session asking, the kind of grant, its scope for a scoped one, why, and for how long; 0
// minutes is romaine-auth's default.
#define SPROTO_APPROVAL_REQUEST(X)                                                                                 \
    X(string, session, "session")                                                                                  \
    X(string, kind, "kind")                                                                                        \
    X(string, scope, "scope", .flags = DECL_OMIT_EMPTY)                                                            \
    X(string, reason, "reason")                                                                                    \
    X(i64, minutes, "minutes", .flags = DECL_OMIT_EMPTY)
DECL_RECORD(sproto_approval_request, SPROTO_APPROVAL_REQUEST);

// What is wrong with the request, in err; status_ok for nothing.
STATUS enum status sproto_approval_check(const struct sproto_approval_request *r, struct error *err);

// ---- the client: calls on strip-owner, which serves in this process

// How long a call waits for an owner, and then for its answer.
#define SPROTO_CALL_TIMEOUT_MS 15000u

// What lets a hold go.
struct sproto_release {
    void (*release)(void *context);
    void *context;
};
// Who hears a session's wake: told takes text and says whether its waiter still waited. It only
// takes it in, so it may be called under the server's lock.
struct sproto_wake_to {
    bool (*told)(void *context, str text);
    void *context;
};
// What answers this process's calls: strip-owner's server, or a test's. dispatch answers method with
// params, appending the answer's JSON to result, or fails with the error it is; each runs on a
// thread of its own, so it is called by many at once, and allocates from the heap of the app that
// registered it. hold holds h's session until its release is called. wake tells to of session's next
// wake, "" when a newer waiter takes over, until its release is called, after which told isn't. end
// has whatever waits inside return now. hold, wake and end may be nullptr, for what answers calls
// alone.
struct sproto_local {
    enum status (*dispatch)(void *context, str method, str params, struct buf *result, struct error *err);
    struct sproto_release (*hold)(void *context, const struct sproto_hold_request *h);
    struct sproto_release (*wake)(void *context, str session, const struct sproto_wake_to *to);
    void (*end)(void *context);
    void *context;
};
// Makes local (copied) what answers this process's calls, the holds and wakes its callers keep put
// on it first. nullptr: none answers, as strip-owner's serve ends. It returns once every call inside
// the one before has finished, so what that one answered from may then be freed; never from a method.
void sproto_use_local(const struct sproto_local *local);
// From now on a call finds no owner here and waits for the next, while those inside finish (but for
// the calls of the owner's own app, which it answers to the end). From any thread, a method's too.
void sproto_local_end(void);
// Whether an owner answers calls here now.
bool sproto_owner_serves(void);

// What tests change of the client: how a caller waits for the owner to serve (sproto_await_owner).
// nullptr restores it.
struct sproto_settings {
    enum status (*await_owner)(uint64_t within_ms, struct error *err);
};
void sproto_set_settings(const struct sproto_settings *s);

// Go's %v of a Duration in nanoseconds: "2m0s", "1s", "500ms", "1.5s"; appended to out.
void sproto_go_duration(int64_t nanoseconds, struct buf *out);

// Runs method on the owner with params (JSON; empty for none) and appends its answer's JSON to
// result; *has_result says it answered. When no owner serves it waits for one to, at most
// timeout_ms, and then for the answer at most timeout_ms (0: as long as it takes). A call whose time
// runs out may still be done. A call inside an owner that stops is answered; one that comes after
// waits for the next owner.
STATUS enum status sproto_call_json(uint64_t timeout_ms, str method, str params, struct buf *result,
                                    bool *has_result, struct error *err);
// sproto_call_json, then its answer read into out as out_type (a's), Go's json.Unmarshal; with
// out_type nullptr the answer is let go.
STATUS enum status sproto_call_for(uint64_t timeout_ms, str method, str params, const struct decl_type *out_type,
                                   void *out, struct allocator *a, struct error *err);
// sproto_call_for within SPROTO_CALL_TIMEOUT_MS.
STATUS enum status sproto_call(str method, str params, const struct decl_type *out_type, void *out,
                               struct allocator *a, struct error *err);
// Waits for session's next wake, appended to text: "" when a newer hook took over. It lasts while
// strip-owner restarts, and fails when the calling app's World ends.
STATUS enum status sproto_wait_wake(str session, struct buf *text, struct error *err);
// Holds session's window while the caller runs: until sproto_release_call(*release), or until the
// calling app's World ends. An owner that comes back holds it again.
STATUS enum status sproto_hold(str session, str label, struct sproto_release *release, struct error *err);
void sproto_release_call(struct sproto_release *release);

// ---- the owner, started by the world (await.go, find.go)

// The channel strip-owner serve signals in its world once it answers calls.
#define SPROTO_OWNER_CHANNEL "strip-owner"
// The PC's one world, which a thread with no World asks for the owner.
#define SPROTO_PC_WORLD "at"

// Returns once strip-owner serves, having its world start it if none is running, or fails once
// within_ms passes (0: as long as it takes). It is told, never asks again: it subscribes to the
// world's signals, starts the owner, and waits for the owner's signal, or for the copy it started
// to say it is ready or to end. An app in the world's own process asks on its run thread's World
// (lang_world_current), which it never closes: a copy it started that
// doesn't serve within_ms is ended (ORD-1004).
STATUS enum status sproto_await_owner(uint64_t within_ms, struct error *err);
// Has the world this caller runs in (or the PC's world, for a caller in none) start the owner,
// strip-owner serve, as a role of its own, and doesn't wait for it. An app in the world's own
// process asks through its run thread's World (lang_world_current).
STATUS enum status sproto_start(struct error *err);
// Has the world this caller is in start its app name with args (role start -R: in the one process,
// an app of the table on a thread of its own), and doesn't wait for it. An app of the world asks
// through its thread's World (lang_world_current); a command typed outside dials the world it runs in.
STATUS enum status sproto_role_start(str name, const str *args, size_t count, struct error *err);


// On an app's run thread: calls ended(context), on a thread of its own, once the app's World ends
// (the world ending, or the app asked to end as its pane's close asks), which is what ends an app
// that otherwise waits on nothing of the world's, as strip-owner's serve does (ORD-1004). nullptr on
// a thread with no World, or when the World can't be heard. sproto_world_end_stop lets go of it
// without calling ended, and waits for its thread; nullptr does nothing.
struct sproto_world_end;
struct sproto_world_end *sproto_world_end_start(void (*ended)(void *context), void *context);
void sproto_world_end_stop(struct sproto_world_end *e);

#endif
