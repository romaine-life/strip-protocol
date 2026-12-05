# strip-protocol

> A library of [ordos](https://forgejo.romaine.life/ordos/ordos): ordos is its first consumer,
> and what ordos needs decides a change here. Repositories outside ordos use it too, from
> `forgejo.romaine.life/ordos/strip-protocol`; what they need comes second.

The strip's protocol: what every program that talks to strip-owner shares. strip-owner holds
the strip's records (which conversation owns which PR, each PR's state and delivery, each
conversation's work packages) and answers over its socket; strip, work-item-management,
claude-pane, the PR engine and the rest reach it with `Call`.

- The message and state types: `Note`, `Target`, `Delivery`, `Timing`, the `Check` states,
  `CIJob`/`CILoad`/`QueuedPR`, the stages and steps, and every request (`WaitRequest`,
  `OwnRequest`, `GiveRequest`, `ContinueRequest`, `ApprovalRequest`, `RerunRequest`...).
- Notices: `Notice`, `NewNotice`, `Code`, `WithClaude`, `Link`, the form every strip message
  takes. The post, what Nelson reads, is in strip-owner's own words: another program's words go
  in the Claude rows with `Said`, as do hashes, ids and commands, and `Leaks` finds what breaks
  that, for the tests of every library that words a post (SO-12).
- The client: `Call`/`CallFor` over the socket at `SocketPath()`, `Hold` for a live hold,
  `Start` to have the world start strip-owner, `AwaitOwner` to wait for it to listen,
  `Find`/`RoleStart` to find and start
  any house program where at-update installed it (its records in
  `%LOCALAPPDATA%\at-update\registered`, the app named for the program first, then PATH),
  never beside the caller, and
  `Level`/`OwnLevel` for the integrity a caller runs at.
- Waiting for the owner: a call that finds no owner listening waits to be told it is, then
  dials once; our pieces never poll each other (kb ordos-no-polling-between-our-pieces).
  strip-owner serve signals the channel `strip-owner` (`OwnerChannel`) in its world once it
  listens, and says it is ready (RoleReady). A caller at Medium integrity subscribes to the
  world's signals, has the world start `strip-owner serve` as a role (ready once told), and
  waits for the signal, or for the copy it started to be ready or to end (failing at once
  with that copy's exit and output), within its call's own timeout (a wake's wait: as long
  as it takes). A caller below Medium, a Claude session's tools, can't reach the world: it
  runs `at-claude await-owner`, whose host waits the same way for it, and fails at once
  with no host.
- Restarts: a call whose connection drops before its answer, as when strip-owner restarts
  under it, waits for the owner as above and asks again, for up to `RestartWithin`
  (2 minutes) after the drop. Reads, waits (`wait`, `WaitWake`), holds and
  the keyed writes (`note`, `land`, `own`, `remote-wait`, `continue`, `account`, `changed`,
  `check-hold`) are asked again; `give`, `save`, `ask`, `approval`, `rerun` and `stop` fail
  instead, saying whether they happened is unknown. A wait asked again ends with the new
  strip-owner's count, so its caller reads and waits again. An answer, an error answer
  included, is never asked again.
- The in-process hook: inside strip-owner, `UseLocal` hands `Call` and `Hold` to its own
  server (any `Local`), so it answers itself without the socket.

The package is named `records`, so a program moving off agent-tools changes only its import
path. The SQLite store and the server are
[strip-store](https://forgejo.romaine.life/ordos/strip-store), which only strip-owner
and claude-pane need. The two were agent-tools' `records` package until the split
([AGT-85](https://openproject.home.romaine.life/wp/AGT-85),
[AHT-258](https://openproject.home.romaine.life/wp/AHT-258)); the socket's methods and JSON are
unchanged by it, so old and new programs talk over the same socket.

## Using it

```text
require forgejo.romaine.life/ordos/strip-protocol v0.1.0
```

```go
import "forgejo.romaine.life/ordos/strip-protocol"

var m records.Mark
err := records.Call("wait", records.WaitRequest{Repo: "ordos/pr"}, &m)
```

## Testing

`go test ./...`. The client tests start no strip-owner and never reach the live socket or a
live world (the owner's world is a fake of the test's own); the
integrity tests run a copy of the test binary at Low integrity on Windows.

## Shipping

A library: the `release-module` topic in
[pipeline-templates](https://forgejo.romaine.life/romaine-life/pipeline-templates)' `fleet.json`
tags each merge that changes the code, and every fleet repository whose `go.mod` requires it
gets a take-up. Forgejo pushes it to its public GitHub copy, which `proxy.golang.org` serves to
builds outside CI.

## Rust

The same package as a Rust crate, in `rust/` beside the Go
([ATT-100](https://openproject.home.romaine.life/wp/ATT-100)): every type with the same JSON,
read and written through [gojson](https://forgejo.romaine.life/ordos/gojson) so Go and
Rust programs share the socket and the records; notices and posts in the same words, byte for
byte; the client with the same redial, hold and start rules. The Go stays until its last Go
user has converted.

```toml
strip-protocol = { git = "https://forgejo.romaine.life/ordos/strip-protocol", tag = "v0.1.8" }
```

```rust
let mut m = strip_protocol::Mark::default();
strip_protocol::call("wait", &strip_protocol::WaitRequest { repo: "ordos/pr".into(), ..Default::default() }, &mut m)?;
```

`cargo test` runs the Go's tests carried over. The comparison with the Go runs both on the same
cases and fails on any difference it doesn't explain:

```text
mkdir cmp
CMP_DIR=$PWD/cmp go test ./compare/ -run TestCompare
CMP_DIR=$PWD/cmp cargo test --release --test compare -- --nocapture
```

The one known difference, counted by the comparison: a non-ASCII commit cut mid-character is
held as U+FFFD where Go holds the broken bytes. Socket
failures are worded as Go's net errors are, but not byte for byte; a detached start uses no
`SW_HIDE`, which only a GUI program would show.
