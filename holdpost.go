package records

import (
	"cmp"
	"fmt"
	"path"
	"slices"
	"strings"
	"time"
)

// What at-claude's held block shows while strip-owner holds a session (ATC-183): for
// one PR, a post Nelson reads as the system's, the way Release complete is its finished
// form: a bold heading saying what is under way and the PR by its linked title, then
// the PR's steps from opening on, each with when, how long and how long it usually
// takes, and beside them its checks, both open for the whole wait. For more than one
// thing, a table of each; for a tool's hold on no PR, a sentence. No tool's name shows.

// SinceMark is a cell's time so far, which at-claude counts up each second while it
// holds the window: markdown has no clock, so strip-owner says when it began and the
// window says how long ago that was. Other renderers hide the comment.
func SinceMark(at int64) string { return fmt.Sprintf("<!-- since %d -->", at) }

// FoldMark, in a table row's first cell, makes it the row at-claude shows for the rows
// after it until a click opens them (ATC-223). Other renderers hide the comment, so they
// show it and every row after it.
const FoldMark = "<!-- fold -->"

// holdChecks is how many checks the post lists before folding the rest behind one row.
const holdChecks = 10

// holdPost is the post for one PR, n as the strip shows it and d its delivery; hide
// drops the head's checks that say nothing, such as a suite that runs only on main.
func holdPost(n Note, d Delivery, usual func(repo, stage string) int64, hide func(Check) bool, now time.Time) string {
	return HeadedHoldPost(HoldHeading(n), n, d, nil, usual, hide, now)
}

// remoteHolding is a remote wait's heading in the held block: a wait on another
// session's PR, then what is under way for it (wait.go, AGT-59).
func RemoteHolding(n Note) string { return "Remote wait · " + HoldHeading(n) }

// headedHoldPost is holdPost under head, with ci the CI load kept, nil for none: while
// the PR's checks wait for a runner, a line under the heading says where they stand in
// Forgejo's line and whether the runner is up, and the CI row how long they have waited
// (AGT-75).
func HeadedHoldPost(head string, n Note, d Delivery, ci *CILoad, usual func(repo, stage string) int64, hide func(Check) bool, now time.Time) string {
	var b strings.Builder
	b.WriteString("**" + head + "** · " + PRLink(n) + "\n\n")
	var place *QueuePlace
	if ci != nil && !n.Done() {
		if p, ok := ci.Place(n.Checks); ok {
			place = &p
			b.WriteString(placeLine(p, now) + "\n\n")
		}
	}
	b.WriteString("| step | at | took | usual |\n|---|---|---|---|\n")
	rows := liveSteps(n, d, place, usual)
	// The steps still to come, with no time yet (ATC-223, Nelson: "i want to know what
	// stages are coming up").
	for _, c := range n.ToCome {
		rows = append(rows, liveStep{step: c.Step, usual: c.Usual})
	}
	for _, r := range rows {
		at, took, use := "", "", ""
		if r.at > 0 {
			at = ClockAt(r.at, now)
		}
		switch {
		case r.since > 0:
			took = SinceMark(r.since)
		case r.took > 0:
			took = Took(r.took)
		}
		if r.usual > 0 {
			use = Took(r.usual)
		}
		b.WriteString("| " + r.step + " | " + at + " | " + took + " | " + use + " |\n")
	}
	checks := slices.Clone(n.Checks)
	if hide != nil {
		checks = slices.DeleteFunc(checks, hide)
	}
	if len(checks) > 0 {
		b.WriteString("\n<!-- side-by-side -->\n\n| check | | took | usual |\n|---|---|---|---|\n")
		slices.SortStableFunc(checks, func(a, b Check) int { return cmp.Compare(checkRank(a.State), checkRank(b.State)) })
		names := checkNames(checks)
		for i, c := range checks {
			if i == holdChecks && len(checks) > holdChecks+1 {
				// Every check is sent, the rest after this row, which at-claude shows in
				// their place until a click opens them (ATC-223, Nelson: opening the list
				// is how he confirms nothing hidden is running).
				b.WriteString("| " + fmt.Sprintf("+%d more", len(checks)-i) + " " + FoldMark + " | " + stateCounts(checks[i:]) + " | | |\n")
			}
			took, use := "", ""
			switch {
			case c.State == CheckRunning && c.Started > 0:
				took = SinceMark(c.Started)
			case c.Took > 0:
				took = Took(c.Took)
			}
			if c.Usual > 0 && c.State != CheckSkipped && c.State != CheckNeverRan {
				use = Took(c.Usual)
			}
			name := TableCell.Replace(names[i])
			if c.URL != "" {
				name = "[" + linkText.Replace(name) + "](" + c.URL + ")"
			}
			b.WriteString("| " + name + " | " + c.State + " | " + took + " | " + use + " |\n")
		}
	}
	return strings.TrimRight(b.String(), "\n")
}

// holdHeading is what is under way for the PR, in the words of its phase.
func HoldHeading(n Note) string {
	switch n.Phase() {
	case PhaseCI:
		return "Checks running"
	case PhaseMerge:
		if place, _, _ := strings.Cut(n.Queue, ","); place != "" {
			return "Waiting to merge, " + place
		}
		return "Waiting to merge"
	case PhaseMainCI:
		if n.Commit() {
			return "Main CI running"
		}
		return "Release running"
	}
	if n.DeliveryStep != "" {
		return "Delivering: " + n.DeliveryStep + " " + n.DeliverySubject
	}
	return "Delivering"
}

// prLink is the PR by its title, cut to fit, linked to its page.
func PRLink(n Note) string {
	if n.Title == "" {
		return n.URL
	}
	return "[" + TableCell.Replace(linkText.Replace(cut(n.Title, prTitleWidth))) + "](" + n.URL + ")"
}

// liveStep is one step of a PR's way while it is under way: finished, with what it
// took, or running since a moment at-claude counts from. key names the step whatever
// it is called as it waits or once done, so steps to come can leave out those it has.
type liveStep struct {
	step, key       string
	at, took, since int64
	usual           int64
}

// stepKey names a stage of a PR's way on one repo: the same step waiting and done.
func stepKey(stage, repo string) string { return stage + " " + repo }

// The keys of the steps before a delivery's.
const (
	openedKey = "opened"
	mergeKey  = "merge"
)

// liveSteps are the PR's steps so far, the one under way last: opened, CI, its wait to
// merge, merged, its release run, then each delivery step done and the one it waits on.
func liveSteps(n Note, d Delivery, place *QueuePlace, usual func(repo, stage string) int64) []liveStep {
	var rows []liveStep
	if n.Opened > 0 {
		rows = append(rows, liveStep{step: "opened", key: openedKey, at: n.Opened})
	}
	switch {
	case n.CIStarted > 0 && n.CIFinished > n.CIStarted:
		rows = append(rows, liveStep{step: "CI", key: StageCI, at: n.CIStarted, took: n.CIFinished - n.CIStarted, usual: n.UsualCI})
	case n.CIStarted > 0 && !n.Done():
		rows = append(rows, liveStep{step: "CI", key: StageCI, at: n.CIStarted, since: n.CIStarted, usual: n.UsualCI})
	case !n.Done() && firstStarted(n.Checks) > 0:
		// A check's own event started it; CIStarted waits for a read (AGT-75).
		at := firstStarted(n.Checks)
		rows = append(rows, liveStep{step: "CI", key: StageCI, at: at, since: at, usual: n.UsualCI})
	case !n.Done() && place != nil:
		rows = append(rows, liveStep{step: "CI queued", key: StageCI, at: place.Since, since: place.Since, usual: n.UsualCI})
	case !n.Done():
		rows = append(rows, liveStep{step: "CI", key: StageCI, took: 0})
	}
	if n.Merged > 0 && n.Commit() {
		rows = append(rows, liveStep{step: "committed", key: mergeKey, at: n.Merged})
	} else if n.Merged > 0 {
		r := liveStep{step: "merged", key: mergeKey, at: n.Merged, usual: n.Usual}
		if n.Opened > 0 && n.Merged > n.Opened {
			r.took = n.Merged - n.Opened
		}
		rows = append(rows, r)
	} else if n.Phase() == PhaseMerge {
		r := liveStep{step: "merge", key: mergeKey, usual: n.Usual}
		if n.Opened > 0 {
			r.since = n.Opened
		}
		rows = append(rows, r)
	}
	if n.Release != "" {
		r := liveStep{step: "release", key: stepKey(StageRelease, n.Repo), at: n.ReleaseStarted, usual: n.UsualRelease}
		if n.Commit() {
			r.step = "main CI"
		}
		switch {
		case n.ReleaseStarted > 0 && n.Released > n.ReleaseStarted:
			r.took = n.Released - n.ReleaseStarted
		case n.ReleaseStarted > 0 && n.Releasing():
			r.since = n.ReleaseStarted
		}
		rows = append(rows, r)
	}
	if !n.Done() || n.Merged == 0 {
		return rows
	}
	// The delivery's steps done, in the order they finished, past the release row above.
	var done []liveStep
	last := max(n.Released, n.Merged)
	for _, t := range d.Targets {
		name := path.Base(t.Repo)
		for _, s := range t.stepsDone() {
			r := liveStep{key: stepKey(s.Stage, t.Repo), at: s.At, took: s.Took, usual: usual(t.Repo, s.Stage)}
			switch s.Stage {
			case StageRelease:
				if t.Needs == "" && n.Release != "" {
					continue // the release row above
				}
				r.step = "release " + name
			case StageDownstream:
				r.step = "release " + name
			case StageCluster:
				r.step = "cluster " + t.apps()
			case StageApply:
				r.step = t.applier() + " " + name
			case StageInstall:
				r.step = "install " + t.Tool
			default:
				continue
			}
			done = append(done, r)
			last = max(last, s.At)
		}
	}
	slices.SortStableFunc(done, func(a, b liveStep) int { return cmp.Compare(a.at, b.at) })
	rows = append(rows, done...)
	if n.Delivery != "" && n.DeliveryStep != "" {
		rows = append(rows, liveStep{step: n.DeliveryStep + " " + n.DeliverySubject, key: d.nowKey(), since: last, usual: n.DeliveryUsual})
	}
	return rows
}

// StepsToCome is the steps n, with delivery d, has still to go through, read off last
// with delivery lastD, the last PR of its kind delivered on its repo (Store.toCome): the
// ones last went through after the furthest n has reached, in the order they came, each
// with how long it usually takes.
func StepsToCome(n Note, d Delivery, last Note, lastD Delivery, usual func(repo, stage string) int64) []StepToCome {
	have := map[string]bool{openedKey: true}
	for _, h := range liveSteps(n, d, nil, usual) {
		have[h.key] = true
	}
	// Only what comes after the furthest step n has reached: one it passed with nothing
	// to show, such as a merged PR's CI never read, is behind it, not ahead.
	steps := liveSteps(last, lastD, nil, usual)
	from := 0
	for i, p := range steps {
		if have[p.key] {
			from = i + 1
		}
	}
	var ahead []StepToCome
	for _, p := range steps[from:] {
		if p.key == "" || have[p.key] {
			continue
		}
		have[p.key] = true
		ahead = append(ahead, StepToCome{Step: p.step, Usual: p.usual})
	}
	return ahead
}

// firstStarted is when the first of checks that runs began, 0 for none running.
func firstStarted(checks []Check) int64 {
	var first int64
	for _, c := range checks {
		if c.State == CheckRunning && c.Started > 0 && (first == 0 || c.Started < first) {
			first = c.Started
		}
	}
	return first
}

// placeLine says where a PR's waiting checks stand: the runner they need and whether it is
// up, and how many jobs Forgejo hands it before them.
func placeLine(p QueuePlace, now time.Time) string {
	ahead := "next in line"
	switch {
	case p.Ahead == 1:
		ahead = "1 job ahead"
	case p.Ahead > 1:
		ahead = fmt.Sprintf("%d jobs ahead", p.Ahead)
	}
	runner := "the " + p.Platform + " runner"
	if p.Platform == "Any runner" {
		runner = "a runner"
	}
	switch {
	case p.NoRunner:
		return "No runner can take these checks: none has every label they run on."
	case p.Offline > 0:
		return strings.ToUpper(runner[:1]) + runner[1:] + " has been offline since " + ClockAt(p.Offline, now) + ": " + ahead + "."
	case p.Running > 0:
		return fmt.Sprintf("Waiting for %s: %s, %d running.", runner, ahead, p.Running)
	}
	return "Waiting for " + runner + ": " + ahead + "."
}

// checkRank puts what needs looking at first, as the panel lists checks.
func checkRank(state string) int {
	return slices.Index([]string{CheckFailed, CheckNeverRan, CheckRunning, CheckWaiting, CheckWarning, CheckPassed, CheckSkipped}, state)
}

// checkNames are the checks' names without their workflow, when they all share one.
func checkNames(checks []Check) []string {
	names := make([]string, len(checks))
	workflow, _, _ := strings.Cut(checks[0].Name, " / ")
	for i, c := range checks {
		w, name, found := strings.Cut(c.Name, " / ")
		if !found || w != workflow {
			for j, c := range checks {
				names[j] = c.Name
			}
			return names
		}
		names[i] = name
	}
	return names
}

// stateCounts says how many checks are in each state, in the order checks are listed.
func stateCounts(checks []Check) string {
	counts := map[string]int{}
	var states []string
	for _, c := range checks {
		if counts[c.State] == 0 {
			states = append(states, c.State)
		}
		counts[c.State]++
	}
	parts := make([]string, len(states))
	for i, s := range states {
		parts[i] = fmt.Sprintf("%d %s", counts[s], s)
	}
	return strings.Join(parts, ", ")
}
