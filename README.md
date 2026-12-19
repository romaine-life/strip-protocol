# strip-protocol

> A library of [ordos](https://forgejo.romaine.life/ix/ix): ordos is its first consumer,
> and what ordos needs decides a change here. Repositories outside ordos use it too, from
> `forgejo.romaine.life/ix/strip-protocol`; what they need comes second.

The strip's protocol: what every program that talks to strip-owner shares. strip-owner holds
the strip's records (which conversation owns which PR, each PR's state and delivery, each
conversation's work packages). It is an app in ix's one process, as strip, work-item-management,
claude-pane, the PR engine and the rest are, and they reach it with `sproto_call`, a call in the
process: there is no socket or port.

In C (ported from Rust in ORD-129), the world component `ix/strip-protocol`, prefix `sproto_`,
its API in [`include/sproto.h`](include/sproto.h). The Rust is in this repository's history.

- The records and their JSON, through [ix/decl](https://forgejo.romaine.life/ix/decl):
  `sproto_note`, `sproto_target`, `sproto_delivery`, `sproto_timing`, the `SPROTO_CHECK_*`
  states, `sproto_ci_job`/`sproto_ci_load`/`sproto_queued_pr`, the stages and steps, and every
  request (`sproto_wait_request`, `sproto_own_request`, `sproto_give_request`,
  `sproto_approval_request`, `sproto_rerun_request`...). Each reads as Go's encoding/json read
  it and writes as its omitempty tags said.
- Notices: `sproto_notice_*`, `sproto_code`, `sproto_with_claude`, `sproto_link`, the form every
  strip message takes. The post, what Nelson reads, is in strip-owner's own words: another
  program's words go in the Claude rows with `sproto_notice_said`, as do hashes, ids and
  commands. The delivered post, the held post and the CI line are here in the same words, byte
  for byte.
- The client: `sproto_call` / `sproto_call_for` / `sproto_call_json`, `sproto_hold` for a live hold,
  `sproto_wait_wake` for a pr-wake hook's wait, `sproto_start` to have the world start strip-owner,
  `sproto_await_owner` to wait for it to serve, and `sproto_role_start` to have the caller's world
  start an app (`role start -R`; in the one process an app asks through its thread's World, a command
  typed outside dials its world).
- How a call reaches strip-owner: its serve registers its server with `sproto_use_local`, and a
  call finds it there. The method runs on a thread of strip-owner's own, in strip-owner's heap,
  while the caller waits; the answer is copied into the caller's. A caller whose time runs out
  goes, and the method finishes.
- Waiting for the owner: a call that finds no owner waits to be told one serves, then calls once;
  our pieces never poll each other (kb ordos-no-polling-between-our-pieces). strip-owner serve
  signals the channel `strip-owner` (`SPROTO_OWNER_CHANNEL`) in its world once it is registered,
  and says it is ready. A caller subscribes to the world's signals, has the world start
  `strip-owner serve` as a role (ready once told), and waits for the signal, or for the copy it
  started to be ready or to end (failing at once with that copy's exit and output), within its
  call's own timeout (a wake's wait: as long as it takes, which ix/retry's wait with no limit
  allows, ended by the world's end or the caller's World's end).
- Restarts: an owner that stops answers the calls inside it first, a `wait` among them returning at
  once with the count it has (`sproto_local_end`), and `sproto_use_local(nullptr)` returns when the
  last is out. A call that comes meanwhile waits for the next owner. A hold and a wait for a wake are
  kept here, taken off the owner that goes and put on the one that comes, until their caller lets
  them go or its World ends (`sproto_world_end_start`).

The SQLite store and the server are [strip-store](https://forgejo.romaine.life/ix/strip-store),
which only strip-owner needs, and tests.

| File | What it is |
| --- | --- |
| `src/records.c` | The records' names and states (note.go), the timings, the state folder |
| `src/notice.c`, `src/text.c` | Notices and markdown; Go's strings, paths and quoting |
| `src/deliver.c` | Deliveries: each target's steps, the delivered post |
| `src/holdpost.c`, `src/ciload.c` | The held post, its checks table and steps to come; the CI load and a PR's place in line |
| `src/apply.c` | A job event applied to a PR's checks, a job page's path (Go's net/url) |
| `src/client.c` | The owner serving here, calls on it, holds and wakes |
| `src/awaiting.c` | The owner, awaited and started through the world (ix/language) |
| `src/worldend.c` | An app hearing its World end |

## Using it

Name `ix/strip-protocol` in a component's `uses`, and include `<sproto.h>`:

```c
struct sproto_mark m = {0};
struct error err;
if (sproto_call(STR("mark"), STR("\"ordos/pr\""), &sproto_mark_decl, &m, alloc_heap(), &err) != status_ok) {
    // err says why
}
decl_drop(&sproto_mark_decl, &m);
```

| Rust | C |
| --- | --- |
| `call`, `call_for`, `call_discard` | `sproto_call`, `sproto_call_for` (a null out_type lets the answer go) |
| `call_json` | `sproto_call_json` |
| `hold`, `Release` | `sproto_hold`, `sproto_release_call` |
| `wait_wake` | `sproto_wait_wake` |
| `await_owner`, `start`, `role_start`, `start_beside` | `sproto_await_owner`, `sproto_start`, `sproto_role_start` |
| `use_local`, `Local` | `sproto_use_local`, `struct sproto_local` |
| the test seams | `sproto_set_settings` |
| `dir`, `base` | `sproto_dir`, `sproto_base` |
| `Note::key`, `ref_`, `commit`, `done`, `releasing`, `running`, `phase`, `cell` | `sproto_note_key`, `_ref`, `_commit`, `_done`, `_releasing`, `_running`, `_phase`, `_cell` |
| `Target::step`, `does`, `did`, `ahead`, `facts`, `installer` | `sproto_target_step`, `_does`, `_did`, `_ahead`, `_facts`, `_installer` |
| `Delivery::open`, `doing`, `stage`, `now`, `now_key`, `post`, `carried` | `sproto_delivery_open`, `_doing`, `_stage`, `_now`, `_now_key`, `_post`, `_carried` |
| `CILoad::next`, `with_job`, `without_run`, `with_queued`, `without_queued`, `with_runners`, `count`, `oldest_wait`, `busy`, `stalled`, `place` | `sproto_ci_load_` and the same name |
| `hold_post`, `headed_hold_post`, `steps_to_come`, `place_line` | `sproto_hold_post`, `sproto_headed_hold_post`, `sproto_steps_to_come`, `sproto_place_line` |
| `Notice`, `new_notice`, `row`, `claude`, `text`, `said` | `struct sproto_notice`, `sproto_notice_new`, `_row`, `_claude`, `_text`, `_said` |
| `apply_job`, `job_path`, `ci_state` | `sproto_apply_job`, `sproto_job_path`, `sproto_ci_state` |
| `clock_at`, `took` | `sproto_clock_at`, `sproto_took` |

## What differs from the Rust

- Not ported (ORD-166): finding a house program where at-update installed it (`find`,
  `find_in`, `look_path`, `listed_paths`); the caller has its world start it instead
  (`sproto_role_start`). `Process` (a
  process's image, parent and creation time by its id) is ix/platform's to give.
- JSON is written as serde_json wrote it (Go's HTML escaping isn't kept), and keys match exactly,
  not case-insensitively as Go's did. Go's `[]byte` is its base64 text in the record.
- Paths aren't cleaned as Go's `filepath.Join` cleaned them. A job page's URL path keeps the
  bytes its escapes decode to, where the Rust made them UTF-8 lossily.
- No socket: the Rust and the Go dialled `owner.sock`, and asked again after a connection dropped.
  Here a call is never cut off under its caller, so nothing is asked twice.
- `sproto_apply_job` changes the note it is given, where the Rust returned a new one.

## Testing

ix/builder builds it and runs its tests under ASan and UBSan, with a leak check at exit:

```powershell
bootstrap test ix/strip-protocol=<this checkout>   # in an ix/ix checkout (ix.md §8.1)
```

The tests are the Go's, carried over as the Rust had them. The client tests start no strip-owner
and never reach a live world: each registers a fake owner in its own process, and where the Rust
slept for the fake to turn they wait on what it does. Windows
and Linux CI run the C suite: the build and tests under the sanitizers, clang-tidy and c-checker.

## Shipping

Until the C world is born no release is published from this repository (kb
`c-world-birth-playbook`); Rust users keep the last Rust tag.
