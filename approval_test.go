package records

import (
	"strings"
	"testing"
)

func TestAnApprovalRequestIsChecked(t *testing.T) {
	ok := ApprovalRequest{Session: "s", Kind: ApprovalBreakGlass, Reason: "why", Minutes: 30}
	if err := ok.Check(); err != nil {
		t.Fatal(err)
	}
	for name, r := range map[string]ApprovalRequest{
		"no session":    {Kind: ApprovalBreakGlass, Reason: "why"},
		"another kind":  {Session: "s", Kind: "root", Reason: "why"},
		"no reason":     {Session: "s", Kind: ApprovalAzure, Reason: " "},
		"a long reason": {Session: "s", Kind: ApprovalAzure, Reason: strings.Repeat("x", approvalReasonMost+1)},
		"too long":      {Session: "s", Kind: ApprovalAzure, Reason: "why", Minutes: 481},
	} {
		if r.Check() == nil {
			t.Errorf("%s was taken", name)
		}
	}
}
