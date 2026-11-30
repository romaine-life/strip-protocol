# strip-protocol

The strip's protocol: what every program that talks to strip-owner shares. strip-owner holds
the strip's records (which conversation owns which PR, each PR's state and delivery, each
conversation's work packages) and answers over its socket; tmux-strip, work-item-management,
claude-pane, the PR engine and the rest reach it with `Call`.

- The message and state types: `Note`, `Target`, `Delivery`, `Timing`, the `Check` states,
  `CIJob`/`CILoad`/`QueuedPR`, the stages and steps, and every request (`WaitRequest`,
  `OwnRequest`, `GiveRequest`, `ApprovalRequest`, `RerunRequest`...).
- Notices: `Notice`, `NewNotice`, `Code`, `WithClaude`, `Link`, the form every strip message
  takes.
- The client: `Call`/`CallFor` over the socket at `SocketPath()`, `Hold` for a live hold,
  `Start` to start strip-owner when none answers, `Find`/`StartProgram` to find and start
  any house program where at-update installed it (its records in
  `%LOCALAPPDATA%\at-update\registered`, the app named for the program first, then PATH),
  never beside the caller, and
  `Level`/`OwnLevel` for the integrity a caller runs at.
- Restarts: a call whose connection drops before its answer, as when strip-owner restarts
  under it, dials again (starting strip-owner where the caller may) and asks again, for up
  to `RestartWithin` (2 minutes) after the drop. Reads, waits (`wait`, `WaitWake`), holds and
  the keyed writes (`note`, `land`, `own`, `remote-wait`, `account`, `changed`,
  `check-hold`) are asked again; `give`, `save`, `ask`, `approval`, `rerun` and `stop` fail
  instead, saying whether they happened is unknown. A wait asked again ends with the new
  strip-owner's count, so its caller reads and waits again. An answer, an error answer
  included, is never asked again.
- The in-process hook: inside strip-owner, `UseLocal` hands `Call` and `Hold` to its own
  server (any `Local`), so it answers itself without the socket.

The package is named `records`, so a program moving off agent-tools changes only its import
path. The SQLite store and the server are
[strip-store](https://forgejo.romaine.life/romaine-life/strip-store), which only strip-owner
and claude-pane need. The two were agent-tools' `records` package until the split
([AGT-85](https://openproject.home.romaine.life/wp/AGT-85),
[AHT-258](https://openproject.home.romaine.life/wp/AHT-258)); the socket's methods and JSON are
unchanged by it, so old and new programs talk over the same socket.

## Using it

```text
require forgejo.romaine.life/romaine-life/strip-protocol v0.1.0
```

```go
import "forgejo.romaine.life/romaine-life/strip-protocol"

var m records.Mark
err := records.Call("wait", records.WaitRequest{Repo: "romaine-life/pr"}, &m)
```

## Testing

`go test ./...`. The client tests start no strip-owner and never reach the live socket; the
integrity tests run a copy of the test binary at Low integrity on Windows.

## Shipping

A library: the `release-module` topic in
[pipeline-templates](https://forgejo.romaine.life/romaine-life/pipeline-templates)' `fleet.json`
tags each merge that changes the code, and every fleet repository whose `go.mod` requires it
gets a take-up. Forgejo pushes it to its public GitHub copy, which `proxy.golang.org` serves to
builds outside CI.
