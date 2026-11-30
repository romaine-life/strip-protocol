package records

import (
	"errors"
	"fmt"
	"slices"
	"strings"
)

// The kinds of approval, as auth names them.
const (
	ApprovalBreakGlass = "break-glass"
	ApprovalAzure      = "azure-access"
)

// ApprovalContinue asks to go on after the session's PRs land (AGT-83): approved, it is
// woken once they all have, with every release record together, and their work package
// is left open (land.go). It grants nothing past owner-guard, and lasts until that wake.
const ApprovalContinue = "continue"

// ApprovalKinds are the kinds a session may ask for.
var ApprovalKinds = []string{ApprovalBreakGlass, ApprovalAzure, ApprovalContinue}

// approvalReasonMost is the longest reason a session may give, which the approver reads:
// auth refuses a reason over 500 characters, and 500 bytes is never more than that.
const approvalReasonMost = 500

// ApprovalRequest is `strip-owner approval` over the wire: the session asking, the kind of
// grant, why, and for how long; 0 minutes is romaine-auth's default.
type ApprovalRequest struct {
	Session string `json:"session"`
	Kind    string `json:"kind"`
	Reason  string `json:"reason"`
	Minutes int    `json:"minutes,omitempty"`
}

// Check says what is wrong with r, nil for nothing: a session, a kind auth has, a reason
// of one paragraph the approver can read, and minutes romaine-auth takes.
func (r ApprovalRequest) Check() error {
	switch {
	case r.Session == "":
		return errors.New("an approval is a session's: run it in a Claude or Codex conversation")
	case !slices.Contains(ApprovalKinds, r.Kind):
		return fmt.Errorf("--kind is %s, not %q", strings.Join(ApprovalKinds, ", "), r.Kind)
	case strings.TrimSpace(r.Reason) == "":
		return errors.New("--reason says what the grant is for, shown to Nelson")
	case len(r.Reason) > approvalReasonMost:
		return fmt.Errorf("--reason is %d bytes; keep it under %d", len(r.Reason), approvalReasonMost)
	case r.Kind == ApprovalContinue && r.Minutes != 0:
		return errors.New("a continue request lasts until this session's PRs have all landed: it takes no --minutes")
	case r.Minutes < 0 || r.Minutes > 480:
		return fmt.Errorf("--minutes is 15 to 480, not %d", r.Minutes)
	}
	return nil
}
