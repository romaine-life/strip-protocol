package records

import (
	"fmt"
	"strings"
	"testing"
	"time"
)

// ATC-183: the post lists ten checks, what needs looking at first, then a row counting
// the rest, which follow it for at-claude to open (ATC-223); a running one's time is the
// window's to count.
func TestTheHoldPostListsTenChecks(t *testing.T) {
	n := Note{Title: "t", URL: "u", State: "CI running", Opened: 100, CIStarted: 100}
	for i := range 12 {
		n.Checks = append(n.Checks, Check{Name: fmt.Sprintf("ci / c%02d", i), State: CheckPassed, Took: 60})
	}
	n.Checks = append(n.Checks, Check{Name: "ci / slow", State: CheckRunning, Started: 200})
	post := holdPost(n, Delivery{}, func(string, string) int64 { return 0 }, nil, time.Unix(300, 0))
	checks := post[strings.Index(post, "| check |"):]
	if rows := strings.Count(checks, "\n| "); rows != 14 {
		t.Fatalf("%d check rows:\n%s", rows, checks)
	}
	if !strings.Contains(checks, "| slow | running | "+SinceMark(200)+" |") {
		t.Fatalf("the running check isn't first, counted by the window:\n%s", checks)
	}
	if !strings.Contains(checks, "| +3 more "+FoldMark+" | 3 passed | | |\n| c09 | passed | 1m |") {
		t.Fatalf("the rest don't follow their fold row:\n%s", checks)
	}
	if !strings.Contains(post, "| CI | ") || !strings.Contains(post, SinceMark(100)) {
		t.Fatalf("the CI step isn't running:\n%s", post)
	}
}
