package records

import (
	"encoding/json"
	"errors"
	"fmt"
	"net"
	"os/exec"
	"path/filepath"
	"time"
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

// CallFor is Call for a request that takes as long as it takes, such as a wait.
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
		conn, err := connect()
		if err != nil {
			return err
		}
		defer conn.Close()
		conn.SetDeadline(time.Now().Add(timeout))
		if err := json.NewEncoder(conn).Encode(Request{method, params}); err != nil {
			return err
		}
		var resp Response
		if err := json.NewDecoder(conn).Decode(&resp); err != nil {
			return fmt.Errorf("strip-owner didn't answer %s: %w", method, err)
		}
		if resp.Error != "" {
			return errors.New(resp.Error)
		}
		result = resp.Result
	}
	if out == nil {
		return nil
	}
	return json.Unmarshal(result, out)
}

// startOwner starts the owner when connect finds none; dialAttempts is how many times
// connect tries the socket, 50ms apart, before it gives up.
var (
	startOwner   = Start
	dialAttempts = 100
)

// connect reaches the owner. A process below Medium integrity, a Claude session's tools on
// Windows, never starts one: it would run at Low too, unable to open its own records or
// start the releases it follows. It waits the same while out for one that is starting,
// as across strip-owner restart, then says who starts it.
func connect() (net.Conn, error) {
	conn, err := net.Dial("unix", SocketPath())
	if err == nil {
		return conn, nil
	}
	mayStart := OwnLevel() >= LevelMedium
	for attempt := range dialAttempts {
		// Asked again now and then: one started while another was still leaving exits.
		if mayStart && attempt%10 == 0 {
			if err := startOwner(); err != nil {
				return nil, err
			}
		}
		if conn, err = net.Dial("unix", SocketPath()); err == nil {
			return conn, nil
		}
		time.Sleep(50 * time.Millisecond)
	}
	if !mayStart {
		return nil, fmt.Errorf("strip-owner isn't answering at %s, and this process runs at Low integrity, as a Claude session's tools do, so it doesn't start one (it couldn't open its records): at's server starts strip-owner as it starts, and at-claude's host and any tool Nelson runs start it whenever they find none (%w)", SocketPath(), err)
	}
	return nil, fmt.Errorf("strip-owner isn't answering at %s: %w", SocketPath(), err)
}

// Start runs the owner, detached so it outlives what started it, from where the house
// says strip-owner is installed (Find). It exits at once if one is already running.
func Start() error { return StartProgram("strip-owner", "serve") }

// StartProgram starts the house program name, found by Find, detached, and doesn't wait
// for it.
func StartProgram(name string, args ...string) error {
	path, err := Find(name)
	if err != nil {
		return fmt.Errorf("starting %s: %w", name, err)
	}
	return Spawn(path, args...)
}

// StartBeside is StartProgram, by the name it had while every program shipped beside
// strip-owner.
//
// Deprecated: use StartProgram for another program, or Spawn with os.Executable for the
// caller itself.
func StartBeside(name string, args ...string) error { return StartProgram(name, args...) }

// Spawn starts the program at path, detached so it outlives what started it, and doesn't
// wait for it.
func Spawn(path string, args ...string) error {
	cmd := exec.Command(path, args...)
	detach(cmd)
	if cmd.Start() != nil {
		cmd = exec.Command(path, args...)
		detach(cmd)
		stayInJob(cmd)
		if err := cmd.Start(); err != nil {
			return fmt.Errorf("starting %s: %w", path, err)
		}
	}
	return cmd.Process.Release()
}
