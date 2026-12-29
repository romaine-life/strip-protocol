// The strip's protocol (ix/strip-protocol, ORD-129): what every program that talks to strip-owner
// shares. The records and their JSON, and the client that calls strip-owner, in the one process. The C
// port of the Rust crate, which ported the Go package records; the Rust is in this repository's
// history.
//
// Strings are base's str; owned text is base's struct buf; a record's text fields are bufs a read
// or the caller filled, given back by decl_drop with the record's type. Text a function makes is
// appended to its struct buf *out.
#ifndef SPROTO_H
#define SPROTO_H

#include <base.h>
#include <language.h>
#include <decl.h>
#include <stdint.h>

// ---- the records
//
// Every record reads as Go's encoding/json reads it (a missing field is empty, null is empty) and
// writes as Go's omitempty tags say, through decl.

// A check's state.
#define SPROTO_CHECK_PASSED "passed"
#define SPROTO_CHECK_FAILED "failed"

// One check on a PR's head: what ix's build answered on it, and where its log is.
#define SPROTO_CHECK(X)                                                                                            \
    X(string, name, "name")                                                                                        \
    X(string, state, "state")                                                                                      \
    X(string, url, "url", .flags = DECL_OMIT_EMPTY)
DECL_RECORD(sproto_check, SPROTO_CHECK);

// One PR as the strip shows it: one of ix's own pull requests, read from its record (ix/pull-request).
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
    X(i64, merged, "merged", .flags = DECL_OMIT_EMPTY)
DECL_RECORD(sproto_note, SPROTO_NOTE);

// What strip-owner keeps for one conversation: the strip's own state, the strip package's bytes as
// Go's []byte is in JSON: base64 text (sproto_bytes_encode / _decode), none for Go's nil.
#define SPROTO_CONVERSATION(X)                                                                                     \
    X(i64, version, "Version")                                                                                     \
    X(opt(string), state, "State")
DECL_RECORD(sproto_conversation, SPROTO_CONVERSATION);

// ---- the requests strip-owner answers, as the JSON of a method's params

// Names a conversation by the store's key.
#define SPROTO_CONVERSATION_REF(X) X(string, id, "ID")
DECL_RECORD(sproto_conversation_ref, SPROTO_CONVERSATION_REF);

// Store.Save's; state as sproto_conversation's.
#define SPROTO_SAVE_REQUEST(X)                                                                                     \
    X(string, id, "ID")                                                                                            \
    X(i64, version, "Version")                                                                                     \
    X(opt(string), state, "State")
DECL_RECORD(sproto_save_request, SPROTO_SAVE_REQUEST);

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

// Go's []byte as its JSON holds it: bytes as standard base64 (sproto_bytes_encode), and base64
// text back to bytes, failing as Go's "illegal base64 data at input byte N".
void sproto_bytes_encode(str bytes, struct buf *out);
STATUS enum status sproto_bytes_decode(str text, struct buf *out, struct error *err);

// ---- a note's names and states

// Names a PR across hosts ("host/repo#12").
void sproto_note_key(const struct sproto_note *n, struct buf *out);
// How the strip names it: "#12".
void sproto_note_ref(const struct sproto_note *n, struct buf *out);
// A state that never changes again: merged or closed; of a change, live, failed or withdrawn.
bool sproto_note_done(const struct sproto_note *n);

// Where this user's state lives: $XDG_STATE_HOME, else ~/.local/state; and strip-owner's folder
// in it, with its log. Appended to out.
void sproto_base(struct buf *out);
void sproto_dir(struct buf *out);

// A moment in a zone: now (Unix seconds) and the zone's offset from UTC at any moment, in seconds
// east; nullptr for this PC's zone (platform_utc_offset).
struct sproto_clock {
    int64_t now;
    int32_t (*offset)(int64_t unix_seconds);
};

// Go's ClockAt: a moment as a post says it, "3:04 PM", with the date ("Jan 2 3:04 PM") on a day
// other than now's, both in now's zone. Appended to out.
void sproto_clock_at(int64_t at, struct sproto_clock now, struct buf *out);

// ---- the changes that sessions handed in to genesis (src/changes.c)

// Where one is, as genesis told this ix last: stage is waiting, testing, building, releasing, live, failed, stuck or withdrawn.
struct sproto_change {
    int64_t change;
    str session, stage, title, words;
    int64_t since; // milliseconds since 1970
    bool over;
};
void sproto_change_put(const struct sproto_change *c); // in place of what was told of it before
// Each of the session's, the one told of last first. each calls nothing of these.
void sproto_changes_of(str session, void (*each)(void *context, const struct sproto_change *c), void *context);
// Asked as a turn of the session ends: whether it ended only to wait for a change it handed in, so nobody is called with a sound. Once for each
// change: a later turn, begun by its person say, ends as any does.
bool sproto_turn_waits(str session);

// ---- the client: calls on strip-owner, which serves in this process

// How long a call waits for an owner, and then for its answer.
#define SPROTO_CALL_TIMEOUT_MS 15000u

// What lets a wake go.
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
// registered it. wake tells to of session's next wake, "" when a newer waiter takes over, until its
// release is called, after which told isn't. end has whatever waits inside return now. wake and end
// may be nullptr, for what answers calls alone.
struct sproto_local {
    enum status (*dispatch)(void *context, str method, str params, struct buf *result, struct error *err);
    struct sproto_release (*wake)(void *context, str session, const struct sproto_wake_to *to);
    void (*end)(void *context);
    void *context;
};
// Makes local (copied) what answers this process's calls, the wakes its callers keep put on it
// first. nullptr: none answers, as strip-owner's serve ends. It returns once every call inside the
// one before has finished, so what that one answered from may then be freed; never from a method.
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
// timeout_ms, and then for the answer at most timeout_ms (0: as long as it takes, which only an app
// of ix may wait, until its World ends: ix/retry's wait with no limit). A call whose time runs out
// may still be done. A call inside an owner that stops is answered; one that comes after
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
// strip-owner restarts, and fails when the calling app's World ends, or at once on a thread with no World.
STATUS enum status sproto_wait_wake(str session, struct buf *text, struct error *err);
// Lets a wake go, once: its release called, and *release emptied.
void sproto_release_call(struct sproto_release *release);

// ---- the owner, started by the world (await.go, find.go)

// The channel strip-owner serve signals in its world once it answers calls.
#define SPROTO_OWNER_CHANNEL "strip-owner"
// The PC's one world, which a thread with no World asked for the owner (strip-owner names it too).
#define SPROTO_PC_WORLD "at"

// Returns once strip-owner serves, having ix start it if none is running, or fails once within_ms passes (0: as long
// as it takes, until the world ends). It is told, never asks again: it subscribes to the world's signals, starts
// the owner by a call on the core, and waits for the owner's signal, or for the app table's word that the copy
// it started is ready or ended (a wait this app owns and ends: sessions/calls_wait.h). A copy that doesn't serve
// within_ms is asked to end. Only an app of ix, on its run thread (its World and line), can:
// nothing outside ix dials in (ORD-1004).
STATUS enum status sproto_await_owner(uint64_t within_ms, struct error *err);
// Has ix start a run of an app of its table, typed (run, the caller's, an AppRun of the app's own: kb
// ix-names-concepts-not-words), on a thread of its own, by a call on the core through this run's line, its caller
// this app's pane, and doesn't wait for it.
STATUS enum status sproto_app_start(const struct lang_app_run *run, struct error *err);


// On an app's run thread: calls ended(context), on a thread of its own, once the app's World ends
// (the world ending, or the app asked to end as its pane's close asks), which is what ends an app
// that otherwise waits on nothing of the world's, as strip-owner's serve does (ORD-1004). nullptr on
// a thread with no World, or when the World can't be heard. sproto_world_end_stop lets go of it
// without calling ended, and waits for its thread; nullptr does nothing.
struct sproto_world_end;
struct sproto_world_end *sproto_world_end_start(void (*ended)(void *context), void *context);
void sproto_world_end_stop(struct sproto_world_end *e);

#endif
