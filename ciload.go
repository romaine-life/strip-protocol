package records

import (
	"slices"
	"strconv"
	"strings"
)

// CIJob is one job Forgejo has waiting for a runner or running on one.
type CIJob struct {
	ID     int64    `json:"id"`
	Repo   string   `json:"repo"` // owner/name
	Name   string   `json:"name"`
	Status string   `json:"status"` // "waiting" or "running"
	RunsOn []string `json:"runsOn,omitempty"`
	URL    string   `json:"url,omitempty"`
	// Seen is when strip-owner first saw the job waiting (Unix seconds), kept across reads
	// and restarts; 0 for a job it has only seen running.
	Seen int64 `json:"seen,omitempty"`
}

// QueuedPR is a pull request in merge-queue's line: it carries the `queue` label. Since is
// when the label was last added (Unix seconds), which is its place in its repo's line.
type QueuedPR struct {
	Repo   string `json:"repo"`
	Number int    `json:"number"`
	Title  string `json:"title"`
	URL    string `json:"url"`
	Since  int64  `json:"since,omitempty"`
}

// CILoad is the CI load as kept. Observed is when the jobs and the line were last read whole
// from Forgejo; Failed and Error, when set, say the last such read failed, so what is kept
// may be missing what happened before it.
type CILoad struct {
	Observed int64      `json:"observed"`
	Jobs     []CIJob    `json:"jobs,omitempty"`
	Queue    []QueuedPR `json:"queue,omitempty"`
	Failed   int64      `json:"failed,omitempty"`
	Error    string     `json:"error,omitempty"`
	// Runners are the runners as last read, at RunnersRead, which happens only while a job
	// waits with nothing running beside it (ciline.go).
	Runners     []CIRunner `json:"runners,omitempty"`
	RunnersRead int64      `json:"runnersRead,omitempty"`
}

// Count is how many jobs run and wait.
func (l CILoad) Count() (running, waiting int) {
	for _, j := range l.Jobs {
		switch j.Status {
		case "running":
			running++
		case "waiting":
			waiting++
		}
	}
	return running, waiting
}

// OldestWait is when the longest-waiting job was first seen waiting, or 0 with none.
func (l CILoad) OldestWait() int64 {
	var oldest int64
	for _, j := range l.Jobs {
		if j.Status == "waiting" && j.Seen > 0 && (oldest == 0 || j.Seen < oldest) {
			oldest = j.Seen
		}
	}
	return oldest
}

// Busy says whether anything runs or waits, which is when the reading ages by itself.
func (l CILoad) Busy() bool { return len(l.Jobs) > 0 }

// Next is the reading read at now: jobs keep the time they were first seen waiting from
// held, and queued PRs the place held knew, unless the read found one.
func (held CILoad) Next(now int64, jobs []CIJob, queue []QueuedPR) CILoad {
	seen := map[int64]int64{}
	for _, j := range held.Jobs {
		if j.Seen > 0 {
			seen[j.ID] = j.Seen
		}
	}
	since := map[string]int64{}
	for _, q := range held.Queue {
		since[q.URL] = q.Since
	}
	next := CILoad{Observed: now, Runners: held.Runners, RunnersRead: held.RunnersRead}
	for _, j := range jobs {
		j.Seen = 0
		if j.Status == "waiting" {
			j.Seen = now
			if s, ok := seen[j.ID]; ok {
				j.Seen = s
			}
		}
		next.Jobs = append(next.Jobs, j)
	}
	for _, q := range queue {
		if q.Since == 0 {
			q.Since = since[q.URL]
		}
		next.Queue = append(next.Queue, q)
	}
	sortQueue(next.Queue)
	return next
}

// sortQueue puts a line in order: by repo, then each repo's in the order merge-queue lands
// them, by when the label was last added, ties to the lower number.
func sortQueue(queue []QueuedPR) {
	slices.SortStableFunc(queue, func(a, b QueuedPR) int {
		switch {
		case a.Repo != b.Repo:
			if a.Repo < b.Repo {
				return -1
			}
			return 1
		case a.Since != b.Since:
			if a.Since < b.Since {
				return -1
			}
			return 1
		default:
			return a.Number - b.Number
		}
	})
}

// Known says which queued PRs held already knows the place of, so a read needs only the
// timelines of the PRs new to the line.
func (held CILoad) Known() map[string]int64 {
	known := map[string]int64{}
	for _, q := range held.Queue {
		if q.Since > 0 {
			known[q.URL] = q.Since
		}
	}
	return known
}

// WithJob is l with a job's event, sent at at, applied: a job waiting for a runner or
// running is in the set, by its id, waiting since the event that first said it waits; one
// blocked on its needs, or over, is not.
func (l CILoad) WithJob(repo string, j JobEvent, at int64) CILoad {
	jobs := make([]CIJob, 0, len(l.Jobs)+1)
	var held *CIJob
	for i, c := range l.Jobs {
		if c.ID == j.ID {
			held = &l.Jobs[i]
			continue
		}
		jobs = append(jobs, c)
	}
	// Forgejo can send a job's running and waiting events in the same second, delivered
	// in either order; a job running on an attempt doesn't wait again on that attempt
	// (its page names the attempt), so a waiting event for it is the earlier one, late.
	if held != nil && held.Status == "running" && j.Status == "waiting" && j.URL != "" && j.URL == held.URL {
		l.Jobs = append(jobs, *held)
		return l
	}
	if j.Status == "waiting" || j.Status == "running" {
		c := CIJob{ID: j.ID, Repo: repo, Name: j.Name, Status: j.Status, RunsOn: j.Labels, URL: j.URL}
		if j.Status == "waiting" {
			c.Seen = at
			if held != nil && held.Status == "waiting" && held.Seen > 0 {
				c.Seen = held.Seen
			}
		}
		jobs = append(jobs, c)
	}
	l.Jobs = jobs
	return l
}

// WithoutRun is l with none of run number's jobs in repo: the run is over, so they are
// too, even one whose own finishing event Forgejo never sent.
func (l CILoad) WithoutRun(repo string, number int) CILoad {
	jobs := make([]CIJob, 0, len(l.Jobs))
	for _, c := range l.Jobs {
		if c.Repo == repo && c.Run() == number {
			continue
		}
		jobs = append(jobs, c)
	}
	l.Jobs = jobs
	return l
}

// Run is the number of the run the job belongs to, read from its page
// (/{owner}/{repo}/actions/runs/{number}/jobs/...), or 0 when the page doesn't say.
func (c CIJob) Run() int {
	_, rest, ok := strings.Cut(c.URL, "/actions/runs/")
	if !ok {
		return 0
	}
	number, _, _ := strings.Cut(rest, "/")
	n, err := strconv.Atoi(number)
	if err != nil {
		return 0
	}
	return n
}

// WithQueued is l with q in merge-queue's line, in its place.
func (l CILoad) WithQueued(q QueuedPR) CILoad {
	l = l.WithoutQueued(q.URL)
	l.Queue = append(l.Queue, q)
	sortQueue(l.Queue)
	return l
}

// WithoutQueued is l with the PR at url out of the line.
func (l CILoad) WithoutQueued(url string) CILoad {
	queue := make([]QueuedPR, 0, len(l.Queue))
	for _, q := range l.Queue {
		if q.URL != url {
			queue = append(queue, q)
		}
	}
	l.Queue = queue
	return l
}
