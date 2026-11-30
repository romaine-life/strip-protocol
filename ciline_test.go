package records

import (
	"fmt"
	"strings"
	"testing"
	"time"
)

// lineJob is a Linux job waiting since seen, on run run of o/r.
func lineJob(id int64, run int, status string, seen int64) CIJob {
	return CIJob{ID: id, Repo: "o/r", Name: "scope", Status: status, RunsOn: []string{"ubuntu-latest"},
		URL: fmt.Sprintf("https://f/o/r/actions/runs/%d/jobs/0/attempt/1", run), Seen: seen}
}

// prChecks are the checks of a PR whose CI is run run.
func prChecks(run int) []Check {
	return []Check{{Name: "Suite default / scope", State: CheckWaiting, URL: fmt.Sprintf("/o/r/actions/runs/%d/jobs/0", run)}}
}

var linux = CIRunner{Name: "cluster", Status: "idle", Labels: []string{"cluster", "linux", "ubuntu-latest"}}

// AGT-75: a PR's waiting checks are placed behind the jobs Forgejo hands its runner first,
// the ones waiting longer, not its own, nor jobs another runner takes.
func TestAPRsPlaceCountsTheJobsAheadForItsRunner(t *testing.T) {
	windows := CIJob{ID: 9, Status: "waiting", RunsOn: []string{"windows-latest"}, URL: "https://f/o/w/actions/runs/1/jobs/0", Seen: 10}
	l := CILoad{Jobs: []CIJob{
		lineJob(1, 1, "waiting", 100),
		lineJob(2, 2, "waiting", 150),
		lineJob(3, 3, "running", 0),
		lineJob(4, 5, "waiting", 200), // the PR's
		lineJob(5, 5, "waiting", 200), // the PR's, its id later
		lineJob(6, 6, "waiting", 300), // behind it
		windows,
	}}
	p, ok := l.Place(prChecks(5))
	if !ok {
		t.Fatal("no place for a PR whose checks wait")
	}
	if p.Ahead != 2 || p.Running != 1 || p.Since != 200 || p.Platform != "Linux" || p.Offline != 0 || p.NoRunner {
		t.Fatalf("place %+v", p)
	}
	if _, ok := l.Place(prChecks(3)); ok {
		t.Fatal("a PR whose check runs was placed in line")
	}
}

// AGT-75: with the runners read since its wait began, every runner able to take it being
// offline is said with when it went; a read from before the wait says nothing of them.
func TestAPRsPlaceSaysItsRunnerIsOffline(t *testing.T) {
	down := linux
	down.Status = "offline"
	l := CILoad{Jobs: []CIJob{lineJob(1, 1, "waiting", 100), lineJob(2, 5, "waiting", 200)}}
	l = l.WithRunners(250, []CIRunner{down})
	l = l.WithRunners(310, []CIRunner{down}) // still down: keeps when it went
	p, _ := l.Place(prChecks(5))
	if p.Offline != 250 || p.Ahead != 1 {
		t.Fatalf("place %+v", p)
	}
	now := time.Date(2026, 11, 28, 13, 0, 0, 0, time.Local)
	p.Offline = time.Date(2026, 11, 28, 12, 28, 0, 0, time.Local).Unix()
	if got := placeLine(p, now); got != "The Linux runner has been offline since 12:28 PM: 1 job ahead." {
		t.Fatalf("line %q", got)
	}

	l.RunnersRead = 150 // before the PR's job began waiting
	if p, _ := l.Place(prChecks(5)); p.Offline != 0 {
		t.Fatalf("a read from before the wait said the runner is offline: %+v", p)
	}

	l = l.WithRunners(400, []CIRunner{linux}) // back up
	if p, _ := l.Place(prChecks(5)); p.Offline != 0 || l.Runners[0].OfflineSince != 0 {
		t.Fatalf("a runner back up still offline: %+v", p)
	}

	l = l.WithRunners(500, []CIRunner{{Name: "upstairspc", Status: "idle", Labels: []string{"windows-latest"}}})
	if p, _ := l.Place(prChecks(5)); !p.NoRunner || !strings.HasPrefix(placeLine(p, now), "No runner can take") {
		t.Fatalf("no runner with its labels: %+v", p)
	}
}

// AGT-75: the runners are read only while a job waits with nothing running on its
// platform, since a runner running jobs is plainly up.
func TestTheRunnersAreReadOnlyWhileAJobIsStalled(t *testing.T) {
	l := CILoad{Jobs: []CIJob{lineJob(1, 1, "waiting", 100), lineJob(2, 2, "running", 0)}}
	if got := l.Stalled(); got != 0 {
		t.Fatalf("stalled at %d with a Linux job running", got)
	}
	l.Jobs[1].Status, l.Jobs[1].Seen = "waiting", 90
	if got := l.Stalled(); got != 90 {
		t.Fatalf("stalled at %d, want the earliest wait", got)
	}
	if got := (CILoad{}).Stalled(); got != 0 {
		t.Fatalf("stalled at %d with nothing waiting", got)
	}
}

// AGT-75: the held post says where the PR's waiting checks stand and how long they have
// waited, and a check's own event starting it moves the CI row on with no read.
func TestTheHoldPostSaysThePlaceInLineAndTheWait(t *testing.T) {
	n := Note{Repo: "o/r", Number: 1, Title: "t", URL: "u", State: "CI running", Opened: 50, Checks: prChecks(5)}
	l := CILoad{Jobs: []CIJob{lineJob(1, 1, "waiting", 100), lineJob(2, 3, "running", 0), lineJob(4, 5, "waiting", 200)}}
	now := time.Unix(1000, 0)
	post := HeadedHoldPost(HoldHeading(n), n, Delivery{}, &l, func(string, string) int64 { return 0 }, nil, now)
	if !strings.Contains(post, "\n\nWaiting for the Linux runner: 1 job ahead, 1 running.\n\n") {
		t.Fatalf("no place line:\n%s", post)
	}
	if !strings.Contains(post, "| CI queued | "+ClockAt(200, now)+" | "+SinceMark(200)+" |") {
		t.Fatalf("no queued row counting from the wait:\n%s", post)
	}

	n.Checks[0].State, n.Checks[0].Started = CheckRunning, 600
	l.Jobs[2].Status, l.Jobs[2].Seen = "running", 0
	post = HeadedHoldPost(HoldHeading(n), n, Delivery{}, &l, func(string, string) int64 { return 0 }, nil, now)
	if strings.Contains(post, "Waiting for") || !strings.Contains(post, "| CI | "+ClockAt(600, now)+" | "+SinceMark(600)+" |") {
		t.Fatalf("a started check still queued:\n%s", post)
	}
}
