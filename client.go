package records

import (
	"context"
	"encoding/json"
	"fmt"
	"path/filepath"
	"time"

	at "forgejo.romaine.life/ordos/language/gen/go"
)

// Local is what answers Call and Hold inside this process instead of over the socket:
// strip-owner's own server (stripstore.Server), and tests.
type Local interface {
	Dispatch(method string, params json.RawMessage) (any, error)
	Hold(HoldRequest) (release func())
}

// local answers Call inside this process: strip-owner's own calls, and tests.
var local Local

// UseLocal makes this process answer its own calls; nil goes back to the socket.
func UseLocal(s Local) { local = s }

// SocketPath is the one place a tool reaches the owner.
func SocketPath() string { return filepath.Join(Dir(), "owner.sock") }

const CallTimeout = 15 * time.Second

// Call runs method on the owner, starting it if it isn't running and this process runs at
// Medium integrity or above.
func Call(method string, in, out any) error { return CallFor(CallTimeout, method, in, out) }

// CallFor is Call for a request that takes as long as it takes, such as a wait: timeout
// bounds each answer. A connection that drops before the answer, as when strip-owner
// restarts, is dialled and asked again (dial, redial.go).
func CallFor(timeout time.Duration, method string, in, out any) error {
	params, err := json.Marshal(in)
	if err != nil {
		return err
	}
	var result json.RawMessage
	if local != nil {
		answer, err := local.Dispatch(method, params)
		if err != nil {
			return err
		}
		if result, err = json.Marshal(answer); err != nil {
			return err
		}
	} else {
		resp, conn, err := dial(timeout, method, params, false)
		if err != nil {
			return err
		}
		conn.Close()
		result = resp.Result
	}
	if out == nil {
		return nil
	}
	return json.Unmarshal(result, out)
}

// pcWorld is the PC's one world, Nelson's, which a caller outside every world reaches the
// owner through, as every caller did before worlds told a process it is theirs.
const pcWorld = "at"

// ownerWorld connects to the world that starts the owner for this caller, and names it: the
// world the caller runs in, which counts it as its own (ConnectCaller), so a caller in a world
// not named at has the owner started there. A caller no world counts as its own, with every
// world asked (a command over SSH, a scheduled task, a hook of a Claude outside the world),
// reaches the PC's world; one that a world couldn't be asked about is an error, never a guess.
// Tests name a fake one.
var ownerWorld = func(ctx context.Context) (*at.World, string, error) {
	mine, err := at.ConnectCaller(ctx)
	switch {
	case err == nil:
		return mine.World, mine.Name, nil
	case err != at.ErrNoWorld:
		return nil, "", err
	}
	w, err := at.Connect(ctx, pcWorld)
	if err != nil {
		return nil, "", fmt.Errorf("this process is in no world, and the PC's world %s can't be reached: %w", pcWorld, err)
	}
	return w, pcWorld, nil
}

// Start has the world this caller runs in (ownerWorld) start the owner, strip-owner serve,
// as a role of its own, ready once it says it listens (startOwner), and doesn't wait for it.
// One started while another runs ends at once; while another is leaving, it waits to take
// its place (strip-owner's serve). A caller that needs the owner up waits for it with
// AwaitOwner instead.
func Start() error {
	ctx, cancel := context.WithTimeout(context.Background(), CallTimeout)
	defer cancel()
	w, _, err := ownerWorld(ctx)
	if err != nil {
		return fmt.Errorf("starting strip-owner: %w", err)
	}
	defer w.Close()
	if _, err := startOwner(ctx, w); err != nil {
		return fmt.Errorf("starting strip-owner: %w", err)
	}
	return nil
}

// RoleStart has the world this process is in start its role name with args, and
// doesn't wait for it (startIn).
func RoleStart(name string, args ...string) error {
	return startIn(func(ctx context.Context) (*at.World, error) {
		mine, err := at.ConnectCaller(ctx)
		if err != nil {
			return nil, err
		}
		return mine.World, nil
	}, name, args...)
}

// StartBeside is RoleStart, by the name it had while every program shipped beside
// strip-owner.
//
// Deprecated: use RoleStart.
func StartBeside(name string, args ...string) error { return RoleStart(name, args...) }

// startIn asks a world to start role name with args (StartRole). Every program that
// reaches strip-owner is a role of the world's one executable, so the world runs the role
// from its own build's ordos.exe, never a program found by name (ordos.md 2.1). And the
// world starts it, in a container of its own the world owns, rather than this process
// starting it detached: a process that must outlive its starter asks the world to start
// it as a role, and never leaves its starter's job or console (kb
// ordos-container-is-lifetime).
func startIn(world func(context.Context) (*at.World, error), name string, args ...string) error {
	ctx, cancel := context.WithTimeout(context.Background(), CallTimeout)
	defer cancel()
	w, err := world(ctx)
	if err != nil {
		return fmt.Errorf("starting %s: %w", name, err)
	}
	defer w.Close()
	if _, err := w.StartRole(ctx, name, args...); err != nil {
		return fmt.Errorf("starting %s: %w", name, err)
	}
	return nil
}
