package records

import (
	"strings"
)

// RerunRequest asks strip-owner to run a merged PR's failed release again: Note names
// the PR, Reason is why the session reads the failure as outside the change, and Session
// is who asked.
type RerunRequest struct {
	Note    Note   `json:"note"`
	Reason  string `json:"reason"`
	Session string `json:"session,omitempty"`
}

// linkText escapes what would end a markdown link's text early.
var linkText = strings.NewReplacer(`\`, `\\`, `[`, `\[`, `]`, `\]`)
