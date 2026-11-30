package records

import (
	"encoding/json"
	"errors"
	"time"
)

// A hold is a session waiting on something it will be resumed from, so its turn ending
// isn't the person's move: no done sound, no tab colour. strip-owner owns every hold,
// and puts it on the session's window as @claude-hold (owner.Push), which the Stop hook
// only reads. A session holds while a PR it handed over is landing or on its way
// (Store.Waiting), and while a tool of its holds a connection here (Hold): the hold
// lasts exactly as long as the connection, so a tool that exits, is interrupted or is
// killed lets go with nothing left behind (AHT-69).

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
	conn, err := connect()
	if err != nil {
		return nil, err
	}
	conn.SetDeadline(time.Now().Add(CallTimeout))
	var resp Response
	if err := json.NewEncoder(conn).Encode(Request{"hold", params}); err == nil {
		err = json.NewDecoder(conn).Decode(&resp)
	}
	if err == nil && resp.Error != "" {
		err = errors.New(resp.Error)
	}
	if err != nil {
		conn.Close()
		return nil, err
	}
	conn.SetDeadline(time.Time{})
	return func() { conn.Close() }, nil
}
