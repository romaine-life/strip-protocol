package records

import (
	"fmt"
	"net"
	"os"
	"slices"
	"testing"
	"time"

	at "forgejo.romaine.life/ordos/language/gen/go"
	"forgejo.romaine.life/ordos/language/gen/go/worldtest"
	"google.golang.org/protobuf/proto"
)

// callersWorld is a world named for the test, never at, that counts every process as its
// own, as a world counts its panes' programs and the roles it started: the owner's world is
// found by asking (ownerWorld as it is), not named. Starting the owner answers with an
// instance and starts nothing; each start asked is sent on started.
func callersWorld(t *testing.T) (fake *worldtest.Fake, started chan *at.RoleStart) {
	t.Helper()
	name := fmt.Sprintf("strip-protocol-caller-test-%d-%d", os.Getpid(), testWorlds.Add(1))
	started = make(chan *at.RoleStart, 4)
	fake = worldtest.Listen(t, name, func(m proto.Message, _ *at.CallerFacts) (proto.Message, error) {
		switch r := m.(type) {
		case *at.Query:
			if r.GetTarget().GetCaller() != nil {
				return at.NewRecord(), nil
			}
		case *at.RoleStart:
			started <- r
			return &at.RoleInstance{Id: 1, Role: "strip-owner"}, nil
		}
		return nil, nil
	})
	before, world := ownerWorld, testWorld
	t.Cleanup(func() { ownerWorld, testWorld = before, world })
	ownerWorld, testWorld = callersLookup, fake
	return fake, started
}

// callersLookup is ownerWorld as the package has it, before any test names a world of its
// own (testSocket does).
var callersLookup = ownerWorld

func isOwnersStart(s *at.RoleStart) bool {
	return s.GetRole() && s.GetReadiness() == at.RoleReadiness_ROLE_READINESS_TOLD && slices.Equal(s.GetProgram().GetArgv(), []string{"strip-owner", "serve"})
}

// Start has the world the caller runs in start the owner, though it isn't named at (p2's
// throwaway world, where strip-owner restart found it reaching for at).
func TestStartIsInTheWorldTheCallerRunsIn(t *testing.T) {
	_, started := callersWorld(t)
	if err := Start(); err != nil {
		t.Fatalf("start in a world not named at: %v", err)
	}
	select {
	case s := <-started:
		if !isOwnersStart(s) {
			t.Fatalf("the world was asked %v, not the role strip-owner serve", s)
		}
	default:
		t.Fatal("the world the caller runs in wasn't asked to start the owner")
	}
}

// A call that finds no owner has the world it runs in start one, and waits there to be told
// it listens: at-claude's host, strip and claude-pane in a world not named at.
func TestACallInAWorldNotNamedAtHasTheOwnerStartedThere(t *testing.T) {
	// The test's own socket folder, without testSocket's fake world: that one counts every
	// process as its own too, and two worlds claiming one process is an error.
	t.Setenv("XDG_STATE_HOME", t.TempDir())
	if err := os.MkdirAll(Dir(), 0o700); err != nil {
		t.Fatal(err)
	}
	_, started := callersWorld(t)
	done := make(chan error, 1)
	go func() { done <- Call("changed", nil, nil) }()
	select {
	case s := <-started:
		if !isOwnersStart(s) {
			t.Fatalf("the world was asked %v, not the role strip-owner serve", s)
		}
	case err := <-done:
		t.Fatalf("the call ended before its world started the owner: %v", err)
	case <-time.After(10 * time.Second):
		t.Fatal("the world the caller runs in was never asked to start the owner")
	}
	o := listenOwner(t, func(o *fakeOwner, c net.Conn, r Request) { reply(c, nil) })
	select {
	case err := <-done:
		if err != nil {
			t.Fatalf("the call failed once the owner listened: %v", err)
		}
	case <-time.After(10 * time.Second):
		t.Fatal("the call never ended after the owner said it listens")
	}
	if n := o.count("changed"); n != 1 {
		t.Fatalf("the owner heard changed %d times", n)
	}
}
