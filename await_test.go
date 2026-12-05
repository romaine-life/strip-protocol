package records

import (
	"net"
	"slices"
	"strings"
	"testing"
	"time"

	at "forgejo.romaine.life/ordos/language/gen/go"
	"google.golang.org/protobuf/proto"
)

// A caller that finds no owner has the world start one and waits to be told it listens:
// it dials once the owner's signal comes, never before and never again and again (kb
// ordos-no-polling-between-our-pieces). Another channel's signal is not the owner's.
func TestACallerWaitsToBeToldTheOwnerListens(t *testing.T) {
	testSocket(t, 10*time.Second)
	started := make(chan *at.RoleStart, 1)
	fake := fakeOwnerWorld(t, func(m proto.Message, _ *at.CallerFacts) (proto.Message, error) {
		if s, ok := m.(*at.RoleStart); ok {
			started <- s
		}
		return nil, nil
	})
	done := make(chan error, 1)
	go func() { done <- Call("changed", nil, nil) }()
	var s *at.RoleStart
	select {
	case s = <-started:
	case <-time.After(10 * time.Second):
		t.Fatal("the caller never had the world start the owner")
	}
	if !s.GetRole() || s.GetReadiness() != at.RoleReadiness_ROLE_READINESS_TOLD || !slices.Equal(s.GetProgram().GetArgv(), []string{"strip-owner", "serve"}) {
		t.Fatalf("the world was asked %v, not the role strip-owner serve ready once it says so", s)
	}
	fake.Emit(&at.ChannelSignalled{Channel: "something-else"})
	select {
	case err := <-done:
		t.Fatalf("the call ended on another channel's signal: %v", err)
	case <-time.After(300 * time.Millisecond):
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

// A copy of the owner that ends as it starts fails the call at once with what it said,
// which the world kept (kb ordos-keeps-background-output), rather than at the deadline.
func TestAnOwnerThatEndsAsItStartsSaysWhy(t *testing.T) {
	testSocket(t, 10*time.Second)
	fakeOwnerWorld(t, func(m proto.Message, _ *at.CallerFacts) (proto.Message, error) {
		if _, ok := m.(*at.RoleWait); ok {
			return &at.RoleState{Ended: true, Exit: 1, How: "exited", Output: "strip-owner: the state database is locked\n"}, nil
		}
		return nil, nil
	})
	began := time.Now()
	err := Call("changed", nil, nil)
	if err == nil || !strings.Contains(err.Error(), "the state database is locked") {
		t.Fatalf("the call said %v, not the owner's own output", err)
	}
	if took := time.Since(began); took > 5*time.Second {
		t.Fatalf("it failed after %s, not once the owner ended", took)
	}
}

// A copy that ends with nothing wrong found another owner listening: the caller dials
// that one.
func TestACopyThatFindsAnOwnerListeningLeavesItToAnswer(t *testing.T) {
	testSocket(t, 10*time.Second)
	var o *fakeOwner
	fakeOwnerWorld(t, func(m proto.Message, _ *at.CallerFacts) (proto.Message, error) {
		if _, ok := m.(*at.RoleWait); ok {
			testWorld = nil // this owner came up before the caller's start: no signal now
			o = listenOwner(t, func(o *fakeOwner, c net.Conn, r Request) { reply(c, nil) })
			return &at.RoleState{Ended: true, Exit: 0, How: "exited"}, nil
		}
		return nil, nil
	})
	if err := Call("changed", nil, nil); err != nil {
		t.Fatal(err)
	}
	if n := o.count("changed"); n != 1 {
		t.Fatalf("the owner heard changed %d times", n)
	}
}
