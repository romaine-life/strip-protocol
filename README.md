# strip-protocol

> A library of [ordos](https://forgejo.romaine.life/ix/ix): ordos is its first consumer,
> and what ordos needs decides a change here. Repositories outside ordos use it too, from
> `forgejo.romaine.life/ix/strip-protocol`; what they need comes second.

The strip's protocol: what every program that talks to strip-owner shares. strip-owner holds
each conversation's saved strip, the account's readings and the lines waiting for a session; a
conversation's pull requests are ix's own records (ix/pull-request), which the strip reads itself.
strip-owner is an app in ix's one process, as strip and claude-pane are, and they reach it with
`sproto_call`, a call in the process: there is no socket or port.

In C (ported from Rust in ORD-129), the world component `ix/strip-protocol`, prefix `sproto_`,
its API in [`include/sproto.h`](include/sproto.h). The Rust is in this repository's history.

- The records and their JSON, through [ix/decl](https://forgejo.romaine.life/ix/decl):
  `sproto_note` (one PR as the strip shows it), `sproto_check` and its `SPROTO_CHECK_*` states,
  `sproto_conversation`, and every request (`sproto_conversation_ref`, `sproto_save_request`,
  `sproto_account_reading`, `sproto_ask_request`). Each reads as Go's encoding/json read it and
  writes as its omitempty tags said.
- The client: `sproto_call` / `sproto_call_for` / `sproto_call_json`, `sproto_wait_wake` for a
  pr-wake hook's wait, `sproto_await_owner` to have the world start strip-owner if none serves and
  wait for it to serve, and `sproto_app_start` to have the caller's world start a run of an app, typed (an AppRun).
- How a call reaches strip-owner: its serve registers its server with `sproto_use_local`, and a
  call finds it there. The method runs on a thread of strip-owner's own, in strip-owner's heap,
  while the caller waits; the answer is copied into the caller's. A caller whose time runs out
  goes, and the method finishes.
- Waiting for the owner: a call that finds no owner waits to be told one serves, then calls once;
  our pieces never poll each other (kb ordos-no-polling-between-our-pieces). strip-owner serve
  signals the channel `strip-owner` (`SPROTO_OWNER_CHANNEL`) in its world once it is registered,
  and says it is ready. A caller subscribes to the world's signals, has the world start
  strip-owner serving, a run of its own started typed (ready once told), and waits for the signal, or for the copy it
  started to be ready or to end (failing at once with that copy's exit and output), within its
  call's own timeout (a wake's wait: as long as it takes, which ix/retry's wait with no limit
  allows, ended by the world's end or the caller's World's end). A thread with no World, as claude-harness's
  host's and a hook's, can start none: it waits up to 5 s for one to come to serve, and then says none does.
- Restarts: an owner that stops answers the calls inside it first (`sproto_local_end`), and
  `sproto_use_local(nullptr)` returns when the last is out. A call that comes meanwhile waits for
  the next owner. A wait for a wake is kept here, taken off the owner that goes and put on the one
  that comes, until its caller lets it go or its World ends (`sproto_world_end_start`).

The store and the server are [strip-store](https://forgejo.romaine.life/ix/strip-store),
which only strip-owner needs, and tests.

| File | What it is |
| --- | --- |
| `src/records.c` | The records, a note's names and states (note.go), the state folder |
| `src/text.c` | A literal compared, and a moment as the strip says it |
| `src/client.c` | The owner serving here, calls on it, and wakes |
| `src/awaiting.c` | The owner, awaited and started through the world (ix/language) |
| `src/worldend.c` | An app hearing its World end |

## Using it

Name `ix/strip-protocol` in a component's `uses`, and include `<sproto.h>`:

```c
struct sproto_account_reading r = {0};
struct error err;
if (sproto_call(STR("account-reading"), STR("\"claude\""), &sproto_account_reading_decl, &r, alloc_heap(), &err) != status_ok) {
    // err says why
}
decl_drop(&sproto_account_reading_decl, &r);
```

| Rust | C |
| --- | --- |
| `call`, `call_for`, `call_discard` | `sproto_call`, `sproto_call_for` (a null out_type lets the answer go) |
| `call_json` | `sproto_call_json` |
| `Release` | `sproto_release_call` |
| `wait_wake` | `sproto_wait_wake` |
| `await_owner`, `start`, `role_start`, `start_beside` | `sproto_await_owner`, `sproto_app_start` |
| `use_local`, `Local` | `sproto_use_local`, `struct sproto_local` |
| the test seams | `sproto_set_settings` |
| `dir`, `base` | `sproto_dir`, `sproto_base` |
| `Note::key`, `ref_`, `done` | `sproto_note_key`, `_ref`, `_done` |
| `clock_at` | `sproto_clock_at` |

## What differs from the Rust

- Not ported (ORD-166): finding a house program where at-update installed it (`find`,
  `find_in`, `look_path`, `listed_paths`); the caller has its world start it instead
  (`sproto_app_start`). `Process` (a
  process's image, parent and creation time by its id) is ix/platform's to give.
- JSON is written as serde_json wrote it (Go's HTML escaping isn't kept), and keys match exactly,
  not case-insensitively as Go's did. Go's `[]byte` is its base64 text in the record.
- Paths aren't cleaned as Go's `filepath.Join` cleaned them.
- No socket: the Rust and the Go dialled `owner.sock`, and asked again after a connection dropped.
  Here a call is never cut off under its caller, so nothing is asked twice.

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
