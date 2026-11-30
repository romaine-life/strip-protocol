package records

import (
	"encoding/json"
)

type Request struct {
	Method string          `json:"method"`
	Params json.RawMessage `json:"params,omitempty"`
}

type Response struct {
	Result json.RawMessage `json:"result,omitempty"`
	Error  string          `json:"error,omitempty"`
}

// ConversationRef names a conversation: ID is the store's key, Session what PRs link to.
type ConversationRef struct{ ID, Session string }

// SaveRequest is Store.Save over the wire.
type SaveRequest struct {
	ID      string
	Version int64
	State   []byte
}

// WorkPackages is the events "repo" OpenProject's work package changes bump, which
// wp wait waits on; a repo is owner/name, so it never collides.
const WorkPackages = "@openproject"

// WaitRequest asks for the next event on Repo after Seq, for at most Seconds.
type WaitRequest struct {
	Repo    string
	Seq     uint64
	Seconds int
}

// Mark is where a repo's events stand, and whether anything is listening for them.
type Mark struct {
	Seq       uint64
	Listening bool
}
