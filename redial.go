package records

import (
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"net"
	"syscall"
	"time"
)

// A call's connection drops when strip-owner restarts under it, as each of its own
// releases restarts it: the old process exits with every connection still open, and the
// caller reads EOF, a reset ("forcibly closed by the remote host") or a broken pipe. The
// client then dials again, starting strip-owner as connect does when none answers, and
// asks again, for RestartWithin after the first drop (AGT-88). Only a drop is asked
// again: an answer, a refusal or an error answer included, is the call's result, and a
// timeout is the caller's limit.

// RestartWithin is how long a call whose connection dropped keeps dialing for strip-owner
// to answer again before it fails. A restart takes well under a second; this leaves room
// for one that waits on its install.
var RestartWithin = 2 * time.Minute

// redialPause is how long a call waits after a drop before it dials again, so a
// strip-owner that keeps dropping it isn't asked in a tight loop.
var redialPause = 50 * time.Millisecond

// repeatable is every method strip-owner takes a second time as it took the first, so a
// call whose connection dropped after the request went is asked again. The rest change
// something a second request would change again or refuse: give (the giver no longer
// owns the PR, so a second is refused), save (refused as stale, and its caller would
// redo its change over its own), ask (each is kept as a message of its own), approval
// (files a second request with Nelson), rerun (runs CI or a release again) and stop (the
// drop is the stop).
var repeatable = map[string]bool{
	// Reads, and waits that ask again from where they were.
	"mark": true, "wait": true, "wake": true, "landing": true, "conversation": true, "pr": true, "ci": true,
	"account-reading": true,
	// Keyed, so a second finds the first's work done: note writes the PR's row as read,
	// land marks a PR for landing once and claims it only if nobody owns it, own claims
	// only a PR nobody owns, remote-wait adds the session to the PR's waiters once,
	// continue marks the session as going on once, and account keeps a reading only if it
	// is newer than the one held.
	"note": true, "land": true, "own": true, "remote-wait": true, "continue": true, "account": true,
	// Asks strip-owner to look again.
	"changed": true, "check-hold": true,
	// A hold lasts as long as its connection, so it went with the one that dropped.
	"hold": true,
}

// dropped says whether err is the connection ending under a call, not an answer or the
// call's own deadline.
func dropped(err error) bool {
	if errors.Is(err, io.EOF) || errors.Is(err, io.ErrUnexpectedEOF) {
		return true
	}
	var errno syscall.Errno
	if !errors.As(err, &errno) {
		return false
	}
	switch errno {
	case syscall.ECONNRESET, syscall.ECONNABORTED, syscall.EPIPE:
		return true
	}
	return droppedErrno(errno)
}

// exchange sends one request on conn and reads its answer, within timeout when it isn't
// 0. sent says whether strip-owner can have read the whole request, and so acted on it:
// without its closing brace it can't decode one.
func exchange(conn net.Conn, timeout time.Duration, method string, params json.RawMessage) (resp Response, sent bool, err error) {
	if timeout > 0 {
		conn.SetDeadline(time.Now().Add(timeout))
	}
	b, err := json.Marshal(Request{method, params})
	if err != nil {
		return resp, false, err
	}
	b = append(b, '\n')
	if n, err := conn.Write(b); err != nil {
		return resp, n >= len(b)-1, err
	}
	return resp, true, json.NewDecoder(conn).Decode(&resp)
}

// dial asks strip-owner method over its socket and returns its answer with the
// connection still open, for a hold; afterDrop is a caller whose connection has already
// dropped, which dials within RestartWithin rather than connect's own wait. A connection
// that drops before the answer is dialled again and asked again while the method is
// repeatable or strip-owner can't have read it. A wait asked again is asked as mark:
// a restarted strip-owner counts its events from nothing, so the seq the caller waits
// past means nothing to it, and anything may have happened while none was listening, so
// the wait is over with the new count, and the caller reads and waits again.
func dial(timeout time.Duration, method string, params json.RawMessage, afterDrop bool) (Response, net.Conn, error) {
	var (
		conn  net.Conn
		err   error
		until time.Time
		drop  error
	)
	if afterDrop {
		until = time.Now().Add(RestartWithin)
		drop = errors.New("its connection had dropped")
	}
	ask, askParams := method, params
	for {
		if drop == nil {
			conn, err = connect()
		} else {
			conn, err = redial(until)
		}
		if err != nil {
			if drop != nil {
				return Response{}, nil, fmt.Errorf("strip-owner's connection dropped during %s (%v), and it didn't answer again within %s, as it does after a restart: %w", method, drop, RestartWithin, err)
			}
			return Response{}, nil, err
		}
		resp, sent, err := exchange(conn, timeout, ask, askParams)
		if err == nil {
			if resp.Error != "" {
				conn.Close()
				return resp, nil, errors.New(resp.Error)
			}
			if ask != method {
				resp.Result, err = markAsWait(resp.Result)
			}
			return resp, conn, err
		}
		conn.Close()
		if !dropped(err) {
			return resp, nil, fmt.Errorf("strip-owner didn't answer %s: %w", method, err)
		}
		if sent && !repeatable[method] {
			return resp, nil, fmt.Errorf("strip-owner's connection dropped after it was asked %s (%v), as when it restarts, so whether it did it is unknown; %s isn't asked twice, since a second could do it again or be refused: look at what it was for before running it again", method, err, method)
		}
		if drop == nil {
			until = time.Now().Add(RestartWithin)
		}
		drop = err
		if sent && method == "wait" {
			ask, askParams = waitAsMark(params)
		}
	}
}

// redial dials until strip-owner answers or until passes, a pause apart; connect starts
// it where this process may.
func redial(until time.Time) (net.Conn, error) {
	for {
		time.Sleep(redialPause)
		conn, err := connect()
		if err == nil || !time.Now().Before(until) {
			return conn, err
		}
	}
}

// waitAsMark is the mark request for a wait's repo.
func waitAsMark(params json.RawMessage) (string, json.RawMessage) {
	var w WaitRequest
	json.Unmarshal(params, &w)
	repo, _ := json.Marshal(w.Repo)
	return "mark", repo
}

// markAsWait is a mark's answer as a wait's: the repo's seq.
func markAsWait(result json.RawMessage) (json.RawMessage, error) {
	var m Mark
	if err := json.Unmarshal(result, &m); err != nil {
		return nil, err
	}
	return json.Marshal(m.Seq)
}
