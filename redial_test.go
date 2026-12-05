package records

import (
	"context"
	"encoding/json"
	"fmt"
	"io"
	"net"
	"os"
	"strings"
	"sync"
	"sync/atomic"
	"syscall"
	"testing"
	"time"

	at "forgejo.romaine.life/ordos/language/gen/go"
	"forgejo.romaine.life/ordos/language/gen/go/worldtest"
	"google.golang.org/protobuf/proto"
)

// fakeOwner is a strip-owner on the test's socket: answer decides what each request
// gets, and stop is a restart's first half, its listener and every connection gone.
type fakeOwner struct {
	t      *testing.T
	l      net.Listener
	answer func(o *fakeOwner, c net.Conn, r Request)
	mu     sync.Mutex
	asked  []Request
	conns  []net.Conn
	heard  chan Request
}

// testWorld is the fake world the test's owner signals in once it listens, as strip-owner
// serve does in at; testSocket makes it.
var testWorld *worldtest.Fake

var testWorlds atomic.Int32

// fakeOwnerWorld is a world of the test's own standing for the owner's, at: starting the
// owner answers with an instance and starts nothing (the test listens itself), and every
// request is answered by answer first when it isn't nil.
func fakeOwnerWorld(t *testing.T, answer worldtest.Answer) *worldtest.Fake {
	t.Helper()
	name := fmt.Sprintf("strip-protocol-test-%d-%d", os.Getpid(), testWorlds.Add(1))
	fake := worldtest.Listen(t, name, func(m proto.Message, c *at.CallerFacts) (proto.Message, error) {
		if answer != nil {
			if got, err := answer(m, c); got != nil || err != nil {
				return got, err
			}
		}
		if _, ok := m.(*at.RoleStart); ok {
			return &at.RoleInstance{Id: 1, Role: "strip-owner"}, nil
		}
		return nil, nil
	})
	before, world := ownerWorld, testWorld
	t.Cleanup(func() { ownerWorld, testWorld = before, world })
	ownerWorld, testWorld = namedWorld(name), fake
	return fake
}

// namedWorld is ownerWorld as the world named name, whatever world the caller runs in.
func namedWorld(name string) func(context.Context) (*at.World, string, error) {
	return func(ctx context.Context) (*at.World, string, error) {
		w, err := at.Connect(ctx, name)
		return w, name, err
	}
}

// testSocket points this test's calls at a socket of its own and the owner's world at a
// fake (fakeOwnerWorld), with a short restart allowance.
func testSocket(t *testing.T, within time.Duration) {
	t.Helper()
	base, err := os.MkdirTemp("", "rd")
	if err != nil {
		t.Fatal(err)
	}
	t.Cleanup(func() { os.RemoveAll(base) })
	t.Setenv("XDG_STATE_HOME", base)
	if err := os.MkdirAll(Dir(), 0o700); err != nil {
		t.Fatal(err)
	}
	fakeOwnerWorld(t, nil)
	restart := RestartWithin
	t.Cleanup(func() { RestartWithin = restart })
	RestartWithin = within
}

func listenOwner(t *testing.T, answer func(o *fakeOwner, c net.Conn, r Request)) *fakeOwner {
	t.Helper()
	os.Remove(SocketPath())
	l, err := net.Listen("unix", SocketPath())
	if err != nil {
		t.Fatal(err)
	}
	o := &fakeOwner{t: t, l: l, answer: answer, heard: make(chan Request, 16)}
	t.Cleanup(o.stop)
	// Listening, it says so in its world, as strip-owner serve does.
	if testWorld != nil {
		testWorld.Emit(&at.ChannelSignalled{Channel: OwnerChannel})
	}
	go func() {
		for {
			c, err := l.Accept()
			if err != nil {
				return
			}
			go func() {
				var r Request
				if json.NewDecoder(c).Decode(&r) != nil {
					c.Close()
					return
				}
				o.mu.Lock()
				o.asked = append(o.asked, r)
				o.conns = append(o.conns, c)
				o.mu.Unlock()
				o.heard <- r
				o.answer(o, c, r)
			}()
		}
	}()
	return o
}

// stop is strip-owner exiting: no listener, and every open connection closed under its
// caller.
func (o *fakeOwner) stop() {
	o.l.Close()
	o.mu.Lock()
	defer o.mu.Unlock()
	for _, c := range o.conns {
		c.Close()
	}
}

func (o *fakeOwner) count(method string) int {
	o.mu.Lock()
	defer o.mu.Unlock()
	n := 0
	for _, r := range o.asked {
		if r.Method == method {
			n++
		}
	}
	return n
}

// await is the next request the owner hears.
func (o *fakeOwner) await(t *testing.T) Request {
	t.Helper()
	select {
	case r := <-o.heard:
		return r
	case <-time.After(10 * time.Second):
		t.Fatal("the owner heard nothing")
		return Request{}
	}
}

func reply(c net.Conn, result any) {
	b, _ := json.Marshal(result)
	json.NewEncoder(c).Encode(Response{Result: b})
}

// hang keeps the request open, as a wait does, until the owner stops.
func hang(*fakeOwner, net.Conn, Request) {}

// A watch's wait survives strip-owner restarting under it: the owner answers, drops the
// wait as it exits, comes back, and the wait ends with the new owner's count, so the
// watch reads the PR again and waits from there.
func TestAWaitSurvivesARestart(t *testing.T) {
	testSocket(t, 10*time.Second)
	first := listenOwner(t, func(o *fakeOwner, c net.Conn, r Request) {
		if r.Method == "mark" {
			reply(c, Mark{Seq: 7, Listening: true})
		}
	})
	var m Mark
	if err := Call("mark", "ordos/pr", &m); err != nil || m.Seq != 7 {
		t.Fatalf("mark: %v %v", m, err)
	}
	first.await(t)
	type result struct {
		seq uint64
		err error
	}
	done := make(chan result, 1)
	go func() {
		var seq uint64
		err := CallFor(time.Minute, "wait", WaitRequest{Repo: "ordos/pr", Seq: 7, Seconds: 60}, &seq)
		done <- result{seq, err}
	}()
	if r := first.await(t); r.Method != "wait" {
		t.Fatalf("the owner heard %q, not the wait", r.Method)
	}
	first.stop()
	time.Sleep(300 * time.Millisecond)
	second := listenOwner(t, func(o *fakeOwner, c net.Conn, r Request) {
		if r.Method == "mark" {
			reply(c, Mark{Seq: 2, Listening: true})
		}
	})
	select {
	case got := <-done:
		if got.err != nil {
			t.Fatalf("the wait failed across the restart: %v", got.err)
		}
		if got.seq != 2 {
			t.Fatalf("the wait ended with seq %d, not the new owner's 2", got.seq)
		}
	case <-time.After(10 * time.Second):
		t.Fatal("the wait never ended after strip-owner came back")
	}
	r := second.await(t)
	var repo string
	if r.Method != "mark" || json.Unmarshal(r.Params, &repo) != nil || repo != "ordos/pr" {
		t.Fatalf("the new owner was asked %s %s, not the repo's mark", r.Method, r.Params)
	}
}

// A pr-wake hook's wait is waited again on the owner that comes back.
func TestAWakeWaitSurvivesARestart(t *testing.T) {
	testSocket(t, 10*time.Second)
	first := listenOwner(t, hang)
	done := make(chan string, 1)
	go func() {
		text, err := WaitWake("s1")
		if err != nil {
			text = "error: " + err.Error()
		}
		done <- text
	}()
	first.await(t)
	first.stop()
	listenOwner(t, func(o *fakeOwner, c net.Conn, r Request) { reply(c, "wake up") })
	select {
	case text := <-done:
		if text != "wake up" {
			t.Fatalf("the wake wait ended with %q", text)
		}
	case <-time.After(10 * time.Second):
		t.Fatal("the wake wait never ended after strip-owner came back")
	}
}

// A tool's hold is held again on the owner that comes back, and let go there.
func TestAHoldIsHeldAgainAfterARestart(t *testing.T) {
	testSocket(t, 10*time.Second)
	holding := func(o *fakeOwner, c net.Conn, r Request) { reply(c, true) }
	first := listenOwner(t, holding)
	release, err := Hold("s1", "pull-request watch r#1")
	if err != nil {
		t.Fatal(err)
	}
	first.await(t)
	first.stop()
	second := listenOwner(t, holding)
	r := second.await(t)
	var h HoldRequest
	if r.Method != "hold" || json.Unmarshal(r.Params, &h) != nil || h != (HoldRequest{"s1", "pull-request watch r#1"}) {
		t.Fatalf("the new owner heard %s %s, not the hold", r.Method, r.Params)
	}
	release()
	second.mu.Lock()
	c := second.conns[0]
	second.mu.Unlock()
	c.SetReadDeadline(time.Now().Add(5 * time.Second))
	if _, err := c.Read(make([]byte, 1)); err == nil || strings.Contains(err.Error(), "timeout") {
		t.Fatalf("release left the new hold open: %v", err)
	}
}

// A request that changes something a second time is never asked twice: a give that
// drops reports that whether it happened is unknown, and the owner, still there, hears
// it once.
func TestAStateChangeThatDropsIsNotAskedTwice(t *testing.T) {
	testSocket(t, 10*time.Second)
	o := listenOwner(t, func(o *fakeOwner, c net.Conn, r Request) { c.Close() })
	err := Call("give", GiveRequest{Note: Note{Repo: "ordos/pr", Number: 1}, From: "a", To: "b"}, nil)
	if err == nil {
		t.Fatal("a give whose connection dropped worked")
	}
	if !strings.Contains(err.Error(), "give isn't asked twice") {
		t.Fatalf("the error doesn't say the give wasn't asked again: %v", err)
	}
	time.Sleep(200 * time.Millisecond)
	if n := o.count("give"); n != 1 {
		t.Fatalf("the owner heard give %d times", n)
	}
}

// A strip-owner that never comes back fails the call once RestartWithin has passed,
// naming it, not at once and not never.
func TestAnOwnerThatNeverComesBackFailsAtTheDeadline(t *testing.T) {
	testSocket(t, time.Second)
	o := listenOwner(t, hang)
	errs := make(chan error, 1)
	began := time.Now()
	go func() {
		errs <- CallFor(time.Minute, "wait", WaitRequest{Repo: "ordos/pr", Seq: 1, Seconds: 60}, nil)
	}()
	o.await(t)
	o.stop()
	select {
	case err := <-errs:
		took := time.Since(began)
		if err == nil {
			t.Fatal("the wait worked with no owner")
		}
		if !strings.Contains(err.Error(), "within 1s") {
			t.Fatalf("the error doesn't name the deadline: %v", err)
		}
		if took < time.Second {
			t.Fatalf("it gave up after %s, before the deadline", took)
		}
	case <-time.After(10 * time.Second):
		t.Fatal("the wait outlived its deadline by far")
	}
}

// An answer is the call's result, an error answer included: after a drop, the refusal
// the owner answers with is returned, and not asked again.
func TestAnErrorAnswerIsNotAskedAgain(t *testing.T) {
	testSocket(t, 10*time.Second)
	var once sync.Once
	o := listenOwner(t, func(o *fakeOwner, c net.Conn, r Request) {
		dropped := false
		once.Do(func() { dropped = true; c.Close() })
		if !dropped {
			json.NewEncoder(c).Encode(Response{Error: "a PR record needs its URL"})
		}
	})
	err := Call("note", Note{Repo: "ordos/pr", Number: 1}, nil)
	if err == nil || err.Error() != "a PR record needs its URL" {
		t.Fatalf("the call said %v, not the owner's answer", err)
	}
	time.Sleep(200 * time.Millisecond)
	if n := o.count("note"); n != 2 {
		t.Fatalf("the owner heard note %d times: once dropped, once answered", n)
	}
}

// A drop is the connection ending under the call; the call's own deadline and anything
// else are not, and fail as they did.
func TestWhatCountsAsADrop(t *testing.T) {
	read := func(err error) error { return &net.OpError{Op: "read", Net: "unix", Err: err} }
	for _, c := range []struct {
		name string
		err  error
		drop bool
	}{
		{"EOF", io.EOF, true},
		{"cut mid-answer", io.ErrUnexpectedEOF, true},
		{"reset", read(os.NewSyscallError("read", syscall.ECONNRESET)), true},
		{"broken pipe", &net.OpError{Op: "write", Net: "unix", Err: os.NewSyscallError("write", syscall.EPIPE)}, true},
		{"the call's deadline", read(os.ErrDeadlineExceeded), false},
		{"a bad answer", &json.SyntaxError{}, false},
	} {
		if got := dropped(c.err); got != c.drop {
			t.Errorf("%s: dropped is %v", c.name, got)
		}
	}
}
