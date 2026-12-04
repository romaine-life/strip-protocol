package records

import (
	"strings"
	"testing"
)

func TestAnApprovalRequestIsChecked(t *testing.T) {
	for _, ok := range []ApprovalRequest{
		{Session: "s", Kind: ApprovalScoped, Scope: "ssh upstairspc", Reason: "why", Minutes: 30},
		{Session: "s", Kind: ApprovalAzure, Reason: "why"},
	} {
		if err := ok.Check(); err != nil {
			t.Errorf("%+v: %v", ok, err)
		}
	}
	for name, r := range map[string]ApprovalRequest{
		"no session":        {Kind: ApprovalScoped, Scope: "cluster", Reason: "why"},
		"another kind":      {Session: "s", Kind: "root", Reason: "why"},
		"continue":          {Session: "s", Kind: "continue", Reason: "why"}, // strip-owner continue now (ATC-295)
		"no scope":          {Session: "s", Kind: ApprovalScoped, Scope: " ", Reason: "why"},
		"a scope elsewhere": {Session: "s", Kind: ApprovalAzure, Scope: "cluster", Reason: "why"},
		"no reason":         {Session: "s", Kind: ApprovalAzure, Reason: " "},
		"a long reason":     {Session: "s", Kind: ApprovalAzure, Reason: strings.Repeat("x", approvalReasonMost+1)},
		"too long":          {Session: "s", Kind: ApprovalAzure, Reason: "why", Minutes: 481},
	} {
		if r.Check() == nil {
			t.Errorf("%s was taken", name)
		}
	}
}

// A session asking for break-glass is told it is Nelson's to give, and the scoped route
// (ATC-293).
func TestBreakGlassIsNelsonsToGive(t *testing.T) {
	err := ApprovalRequest{Session: "s", Kind: ApprovalBreakGlass, Reason: "why"}.Check()
	if err == nil || err.Error() != BreakGlassRefused {
		t.Fatalf("break-glass asked: %v, want %q", err, BreakGlassRefused)
	}
}
