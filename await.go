package records

import (
	"context"
	"errors"
	"fmt"
	"net"
	"strings"
	"time"

	at "forgejo.romaine.life/ordos/language/gen/go"
	"forgejo.romaine.life/ordos/language/gen/go/self"
)

// A caller that finds no owner listening waits to be told it is, and then dials once: our
// own pieces never poll each other (kb ordos-no-polling-between-our-pieces). strip-owner
// serve signals OwnerChannel in its world once it listens, and tells the world it is ready
// (RoleReady), which answers a RoleWait on the copy a caller started.

// OwnerChannel is the channel strip-owner serve signals in its world (Signal, wait-for -S)
// once it listens.
const OwnerChannel = "strip-owner"

var (
	// startOwner has w start the owner, strip-owner serve, as a role of its own, ready once
	// it says it listens; tests replace it.
	startOwner = func(ctx context.Context, w *at.World) (*at.RoleInstance, error) {
		return w.RoleStart(ctx, &at.RoleStart{
			Role:      true,
			Readiness: at.RoleReadiness_ROLE_READINESS_TOLD,
			Program:   &at.Program{Argv: []string{"strip-owner", "serve"}},
		})
	}
	// awaitByHost is how a caller below Medium integrity waits: the world's pipe refuses
	// it, so its own at-claude host, at Medium, waits on the world for it (awaitThroughHost);
	// tests replace it.
	awaitByHost = awaitThroughHost
)

// connect reaches the owner. When none answers it waits for one to listen, up to within
// (0: as long as it takes), then dials once. A caller at Medium integrity or above has the
// world start one (AwaitOwner). One below, a Claude session's tools on Windows, never
// starts one, which would run at Low too, unable to open its own records or start the
// releases it follows: it asks its own at-claude host to wait for it.
func connect(within time.Duration) (net.Conn, error) {
	conn, err := net.Dial("unix", SocketPath())
	if err == nil {
		return conn, nil
	}
	if OwnLevel() < LevelMedium {
		if err := awaitByHost(within); err != nil {
			return nil, fmt.Errorf("strip-owner isn't answering at %s: %w", SocketPath(), err)
		}
	} else if conn, err := awaitOwner(within); err != nil || conn != nil {
		return conn, err
	}
	if conn, err = net.Dial("unix", SocketPath()); err != nil {
		return nil, fmt.Errorf("strip-owner said it listens, yet isn't answering at %s: %w", SocketPath(), err)
	}
	return conn, nil
}

// AwaitOwner returns once strip-owner listens, having its world start it if none is
// running, or fails once within passes (0: as long as it takes). It is told, never asks
// again: it subscribes to the world's signals, starts the owner, and waits for the owner's
// signal, or for the copy it started to say it is ready or to end. The caller needs the
// world, so it runs at Medium integrity or above; at-claude's host waits this way for its
// Low session's tools.
func AwaitOwner(within time.Duration) error {
	conn, err := awaitOwner(within)
	if conn != nil {
		conn.Close()
	}
	return err
}

// awaitOwner is AwaitOwner, with the connection when the owner answered at once.
func awaitOwner(within time.Duration) (net.Conn, error) {
	ctx, cancel := context.WithCancel(context.Background())
	if within > 0 {
		ctx, cancel = context.WithTimeout(context.Background(), within)
	}
	defer cancel()
	w, world, err := ownerWorld(ctx)
	if err != nil {
		return nil, fmt.Errorf("strip-owner isn't answering at %s, and the world this runs in, which starts it, can't be reached: %w", SocketPath(), err)
	}
	defer w.Close()
	sub, err := w.Subscribe(ctx, &at.Subscribe{Events: []at.EventKind{at.EventKind_EVENT_CHANNEL_SIGNALLED}})
	if err != nil {
		return nil, fmt.Errorf("waiting for strip-owner in the world %s: %w", world, err)
	}
	// An owner that started listening before the world took the subscription signalled
	// already, so it is asked once now; one that hasn't will signal.
	if conn, err := net.Dial("unix", SocketPath()); err == nil {
		return conn, nil
	}
	started, err := startOwner(ctx, w)
	if err != nil {
		return nil, fmt.Errorf("starting strip-owner: %w", err)
	}
	state := make(chan *at.RoleState, 1)
	go func() {
		if s, err := w.RoleWait(ctx, &at.RoleWait{Instance: started.GetId()}); err == nil {
			state <- s
		}
	}()
	for {
		select {
		case e, ok := <-sub.Events:
			if !ok {
				return nil, fmt.Errorf("the world %s ended while strip-owner was awaited", world)
			}
			if e.GetChannelSignalled().GetChannel() == OwnerChannel {
				return nil, nil
			}
		case s := <-state:
			// The copy started says it listens, or ended: with nothing wrong when another
			// owner listened before it could, which it then answers; otherwise its exit
			// and the last of its output say why.
			switch {
			case s.GetReady(), s.GetEnded() && s.GetExit() == 0:
				return nil, nil
			case s.GetEnded():
				return nil, fmt.Errorf("strip-owner ended as it started (%s, exit %d): %s", s.GetHow(), s.GetExit(), strings.TrimSpace(s.GetOutput()))
			}
		case <-ctx.Done():
			return nil, fmt.Errorf("strip-owner, started by the world %s, didn't start listening within %s", world, within)
		}
	}
}

// awaitThroughHost asks this process's own at-claude host to wait for the owner within
// (at-claude await-owner): the host runs at Medium, reaches the world and starts the owner
// as AwaitOwner does, and answers once it listens. A process with no host of its own, as
// outside an at-claude window, fails at once.
func awaitThroughHost(within time.Duration) error {
	cmd, err := self.Command("at-claude", "await-owner", "-within", within.String())
	if err != nil {
		return fmt.Errorf("this process runs below Medium integrity, as a Claude session's tools do, so it can't have the world start the owner, and has no at-claude host to wait for it: %w", err)
	}
	out, err := cmd.CombinedOutput()
	if err != nil {
		said := strings.TrimSpace(string(out))
		if said == "" {
			said = err.Error()
		}
		return errors.New(said)
	}
	return nil
}
