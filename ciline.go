package records

import (
	"slices"
	"strings"
)

// A PR's place in Forgejo's line for a runner (AGT-75): while its checks wait, the held post
// says how long they have waited, how many jobs Forgejo will hand out before them, and
// whether the runner that can take them is up. Forgejo hands a runner the waiting job of the
// highest-priority run, then the one waiting longest (its row's updated time), then the
// lowest id (GetAvailableJobsForRunner, models/actions/task.go); no home workflow sets a
// priority, and Seen, when the job's waiting event came, stands for its updated time.
//
// Forgejo sends no event when a runner goes offline or comes back, so the runners are read
// (owner/ciload.go's armRunners), and only while a job waits with nothing running on its
// platform: a runner running jobs is plainly up.

// CIRunner is a Forgejo Actions runner as strip-owner last read it.
type CIRunner struct {
	Name   string   `json:"name"`
	Status string   `json:"status"` // idle, active or offline
	Labels []string `json:"labels,omitempty"`
	// OfflineSince is when strip-owner first read it offline (Unix seconds), 0 while it is up.
	OfflineSince int64 `json:"offlineSince,omitempty"`
}

// Takes is whether a runner with labels is handed a job that runs on runsOn: it has every
// label runs-on names. A job naming none goes to no runner, nor does a runner with none take
// any job (Forgejo's ActionRunJob.ItRunsOn).
func Takes(labels, runsOn []string) bool {
	if len(runsOn) == 0 || len(labels) == 0 {
		return false
	}
	for _, l := range runsOn {
		if !slices.Contains(labels, l) {
			return false
		}
	}
	return true
}

// PlatformOf is which runners a job runs on, by its runs-on labels, as Nelson sees them
// named: "Linux" for the cluster's runner, "Windows" for upstairspc's, else its labels.
func PlatformOf(runsOn []string) string {
	for _, label := range runsOn {
		if strings.HasPrefix(strings.ToLower(label), "windows") {
			return "Windows"
		}
	}
	for _, label := range runsOn {
		l := strings.ToLower(label)
		if strings.HasPrefix(l, "ubuntu") || l == "linux" || l == "nas" {
			return "Linux"
		}
	}
	if len(runsOn) == 0 {
		return "Any runner"
	}
	return strings.Join(runsOn, ", ")
}

// WithRunners is l with the runners read at now, each offline one keeping when it was first
// read offline.
func (l CILoad) WithRunners(now int64, runners []CIRunner) CILoad {
	since := map[string]int64{}
	for _, r := range l.Runners {
		if r.OfflineSince > 0 {
			since[r.Name] = r.OfflineSince
		}
	}
	next := make([]CIRunner, 0, len(runners))
	for _, r := range runners {
		r.OfflineSince = 0
		if r.Status == "offline" {
			r.OfflineSince = now
			if s, ok := since[r.Name]; ok {
				r.OfflineSince = s
			}
		}
		next = append(next, r)
	}
	l.Runners, l.RunnersRead = next, now
	return l
}

// Stalled is when the earliest job began waiting with nothing running on its platform, 0
// for none: while one does, only a read of the runners says whether the one it needs is up.
func (l CILoad) Stalled() int64 {
	running := map[string]bool{}
	for _, j := range l.Jobs {
		if j.Status == "running" {
			running[PlatformOf(j.RunsOn)] = true
		}
	}
	var stalled int64
	for _, j := range l.Jobs {
		if j.Status == "waiting" && j.Seen > 0 && !running[PlatformOf(j.RunsOn)] && (stalled == 0 || j.Seen < stalled) {
			stalled = j.Seen
		}
	}
	return stalled
}

// QueuePlace is where a PR's waiting checks stand in Forgejo's line.
type QueuePlace struct {
	Platform string // the runners its first waiting job needs, as PlatformOf names them
	Since    int64  // when its first job was seen waiting
	Ahead    int    // jobs Forgejo hands out before it
	Running  int    // jobs running that the same runners could take
	// Offline is when every runner that can take it was first read offline, 0 when one is up
	// or the runners weren't read since it began waiting; NoRunner says none has its labels.
	Offline  int64
	NoRunner bool
}

// Place is the line for the PR whose checks are checks, matched to the jobs by their pages,
// and false when none of them waits for a runner. The jobs ahead are the other waiting jobs
// a runner able to take its first one could take, seen waiting before it.
func (l CILoad) Place(checks []Check) (QueuePlace, bool) {
	own := map[string]bool{}
	for _, c := range checks {
		if p := JobPath(c.URL); p != "" {
			own[p] = true
		}
	}
	var first *CIJob
	for i, j := range l.Jobs {
		if j.Status != "waiting" || j.Seen == 0 || !own[JobPath(j.URL)] {
			continue
		}
		if first == nil || before(j, *first) {
			first = &l.Jobs[i]
		}
	}
	if first == nil {
		return QueuePlace{}, false
	}
	p := QueuePlace{Platform: PlatformOf(first.RunsOn), Since: first.Seen}
	// The runners as read count only when read since it began waiting: an older read may
	// be from before the runner went down or came back.
	var able []CIRunner
	read := l.RunnersRead >= first.Seen && len(l.Runners) > 0
	if read {
		for _, r := range l.Runners {
			if Takes(r.Labels, first.RunsOn) {
				able = append(able, r)
			}
		}
		p.NoRunner = len(able) == 0
	}
	same := func(j CIJob) bool {
		if !read {
			return PlatformOf(j.RunsOn) == p.Platform
		}
		return slices.ContainsFunc(able, func(r CIRunner) bool { return Takes(r.Labels, j.RunsOn) })
	}
	for _, j := range l.Jobs {
		switch {
		case !same(j):
		case j.Status == "running":
			p.Running++
		case j.Status == "waiting" && !own[JobPath(j.URL)] && j.Seen > 0 && before(j, *first):
			p.Ahead++
		}
	}
	if read && !p.NoRunner && p.Running == 0 {
		var offline int64
		for _, r := range able {
			if r.OfflineSince == 0 {
				return p, true
			}
			offline = max(offline, r.OfflineSince)
		}
		// Every one is down: since the last of them went.
		p.Offline = offline
	}
	return p, true
}

// before is whether Forgejo hands out waiting job a before b.
func before(a, b CIJob) bool {
	if a.Seen != b.Seen {
		return a.Seen < b.Seen
	}
	return a.ID < b.ID
}
