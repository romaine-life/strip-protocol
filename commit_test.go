package records

import (
	"strings"
	"testing"
	"time"
)

// A commit handed over has no number: it is keyed and named by its sha, and while held
// its post names its run as main CI (AGT-55).
func TestACommitIsKeyedAndShownByItsSHA(t *testing.T) {
	sha := "7520489aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
	n := Note{Host: "h", Repo: "o/at", Title: "Update menu to v66", URL: "https://h/o/at/commit/" + sha, State: "merged",
		Head: sha, Merge: sha, Merged: 1000, Release: CheckRunning, ReleaseStarted: 1010}
	if !n.Commit() || n.Key() != "h/o/at@"+sha || n.Ref() != "7520489" {
		t.Fatalf("%v %q %q", n.Commit(), n.Key(), n.Ref())
	}
	pr := Note{Host: "h", Repo: "o/at", Number: 3, Merge: sha}
	if pr.Commit() || pr.Key() != "h/o/at#3" || pr.Ref() != "#3" {
		t.Fatalf("a PR read as a commit: %q %q", pr.Key(), pr.Ref())
	}
	post := holdPost(n, Delivery{}, func(string, string) int64 { return 0 }, nil, time.Unix(1100, 0))
	for _, want := range []string{"**Main CI running**", "| committed |", "| main CI |"} {
		if !strings.Contains(post, want) {
			t.Errorf("post lacks %q:\n%s", want, post)
		}
	}
	if strings.Contains(post, "| merged |") || strings.Contains(post, "| CI |") {
		t.Errorf("post shows a PR's steps:\n%s", post)
	}
}
