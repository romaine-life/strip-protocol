package records

import (
	"fmt"
	"net/url"
	"regexp"
	"strings"
)

// Applying a job's event to the PR whose head it ran on (AGT-44): the check row it is moves
// with no read of Forgejo.

// jobPage matches a job's page, as a commit status's target_url names it
// ("/o/r/actions/runs/1336/jobs/13") and as the job's own url does with its host and
// attempt ("https://forgejo.romaine.life/o/r/actions/runs/1336/jobs/13/attempt/1").
var jobPage = regexp.MustCompile(`^(/[^/]+/[^/]+/actions/runs/\d+/jobs/\d+)(?:/attempt/\d+)?/?$`)

// JobPath is a job page's path with no host or attempt, which names one job of one run, or
// "" for what isn't a job's page.
func JobPath(page string) string {
	if u, err := url.Parse(page); err == nil {
		page = u.Path
	}
	if m := jobPage.FindStringSubmatch(page); m != nil {
		return m[1]
	}
	return ""
}

// ApplyJob is n with the job's event, sent at at, applied to the check row of the same job
// page, and whether one matched. A check that starts running starts its clock at at; one
// that finishes takes its time from then, as Forgejo's own "in 1m11s" counts from the
// job's start. Forgejo reports a cancelled job's status as a failure, and one cancelled
// before it ran as a pending status that never moves (markAbandoned's "never ran").
func ApplyJob(n Note, j JobEvent, at int64) (Note, bool) {
	path := JobPath(j.URL)
	if path == "" {
		return n, false
	}
	checks := append([]Check(nil), n.Checks...)
	for i, c := range checks {
		if JobPath(c.URL) != path {
			continue
		}
		switch j.Status {
		case "waiting", "blocked":
			c.State, c.Started, c.Took = CheckWaiting, 0, 0
		case "running":
			if c.State != CheckRunning || c.Started == 0 {
				c.State, c.Started, c.Took = CheckRunning, at, 0
			}
		case "success", "failure", "cancelled":
			switch {
			case j.Status == "success":
				c.State = CheckPassed
			case j.Status == "cancelled" && c.Started == 0:
				c.State = CheckNeverRan
			default:
				c.State = CheckFailed
			}
			if c.Started > 0 && at >= c.Started {
				c.Took = at - c.Started
			}
			c.Started = 0
		case "skipped":
			c.State, c.Started, c.Took = CheckSkipped, 0, 0
		default:
			return n, false
		}
		checks[i] = c
		n.Checks = checks
		return n, true
	}
	return n, false
}

// CIState is the state and detail an open PR's checks give it, as a read would decide
// them, and settled when none is pending or failing: then what the PR's state is depends
// on what only a read of the PR says (a conflict, a draft, its reviews). Whatever the
// detail said after its first " · " (how far behind, merge-queue's place) is kept.
func CIState(n Note) (state, detail string, settled bool) {
	pending, failing := 0, 0
	for _, c := range n.Checks {
		switch c.State {
		case CheckWaiting, CheckRunning:
			pending++
		case CheckFailed, CheckNeverRan:
			failing++
		}
	}
	rest := ""
	if i := strings.Index(n.Detail, " · "); i >= 0 {
		rest = n.Detail[i:]
	}
	switch {
	case pending > 0:
		return "CI running", fmt.Sprintf("%d check(s) pending", pending) + rest, false
	case failing > 0:
		return "CI failed", fmt.Sprintf("%d check(s) failed", failing) + rest, false
	}
	return n.State, n.Detail, true
}
