package records

import (
	"encoding/json"
	"io"
	"net"
	"sync"
	"time"
)

// A hold is a session waiting on something it will be resumed from, so its turn ending
// isn't the person's move: no done sound, no tab colour. strip-owner owns every hold,
// and puts it on the session's window as @claude-hold (owner.Push), which the Stop hook
// only reads. A session holds while a PR it handed over is landing or on its way
// (Store.Waiting), and while a tool of its holds a connection here (Hold): the hold
// lasts exactly as long as the connection, so a tool that exits, is interrupted or is
// killed lets go with nothing left behind (AHT-69). A strip-owner that restarts takes
// the connection with it, so the tool holds again on the new one (AGT-88).

// HoldRequest names who holds, and what for.
type HoldRequest struct {
	Session string `json:"session"`
	Label   string `json:"label"`
}

// Hold holds session's window while the caller runs: until release, or until the
// process ends however it ends.
func Hold(session, label string) (release func(), err error) {
	params, err := json.Marshal(HoldRequest{session, label})
	if err != nil {
		return nil, err
	}
	if local != nil {
		var h HoldRequest
		json.Unmarshal(params, &h)
		return local.Hold(h), nil
	}
	_, conn, err := dial(CallTimeout, "hold", params, false)
	if err != nil {
		return nil, err
	}
	conn.SetDeadline(time.Time{})
	h := &held{conn: conn}
	go h.keep(params)
	return h.release, nil
}

// held is a hold over the socket: the connection that holds it now, and whether its
// caller let it go.
type held struct {
	mu   sync.Mutex
	conn net.Conn
	let  bool
}

// keep holds again each time the connection ends while the caller still holds, as
// strip-owner restarting ends it, until a hold fails: a hold is the window's colour,
// never worth stopping the tool for.
func (h *held) keep(params json.RawMessage) {
	for {
		h.mu.Lock()
		conn := h.conn
		h.mu.Unlock()
		io.Copy(io.Discard, conn)
		h.mu.Lock()
		let := h.let
		h.mu.Unlock()
		if let {
			return
		}
		_, next, err := dial(CallTimeout, "hold", params, true)
		if err != nil {
			return
		}
		next.SetDeadline(time.Time{})
		h.mu.Lock()
		if h.let {
			h.mu.Unlock()
			next.Close()
			return
		}
		h.conn = next
		h.mu.Unlock()
	}
}

func (h *held) release() {
	h.mu.Lock()
	h.let = true
	conn := h.conn
	h.mu.Unlock()
	conn.Close()
}
