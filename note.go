// Package records is the strip's data: which conversation holds which pull request,
// each PR's last known state, and each conversation's focus and work packages. One
// process, strip-owner, holds it in memory and writes every change through to SQLite;
// everything else reaches it through Call. This package is the protocol every program
// shares: the types, notices, holds and the client. The store and the server that
// answers Call are strip-store's (forgejo.romaine.life/romaine-life/strip-store).
package records

import (
	"fmt"
	"os"
	"path/filepath"
)

// A check's state.
const (
	CheckPassed   = "passed"
	CheckFailed   = "failed"
	CheckWarning  = "warning"
	CheckRunning  = "running"
	CheckWaiting  = "waiting"
	CheckSkipped  = "skipped"
	CheckNeverRan = "never ran"
)

// Check is one CI check on a PR's head. Usual is filled in when a conversation is read.
type Check struct {
	Name    string `json:"name"`
	State   string `json:"state"`
	Started int64  `json:"started,omitempty"` // when it began, while it runs
	Took    int64  `json:"took,omitempty"`    // its seconds, once it finished
	Usual   int64  `json:"usual,omitempty"`
	URL     string `json:"url,omitempty"`
}

// Note is one PR's state as a tool decided it. Session and Pane say who decided: a
// tool run from a session links the PR to it, and one with no session changes no link.
type Note struct {
	Host    string `json:"host,omitempty"` // "" for GitHub
	Repo    string `json:"repo"`
	Number  int    `json:"number"`
	Title   string `json:"title"`
	URL     string `json:"url"`
	State   string `json:"state"`
	Detail  string `json:"detail"`
	Updated int64  `json:"updated"`
	Pane    string `json:"pane"`
	Session string `json:"session"`

	// What a read of the whole PR found. Head is empty from a tool that didn't make one,
	// which leaves what the record holds. Usual is the PR's usual time, opened to merged,
	// filled in when a conversation is read.
	Head   string  `json:"head,omitempty"`
	Checks []Check `json:"checks,omitempty"`
	Opened int64   `json:"opened,omitempty"`
	Merged int64   `json:"merged,omitempty"`
	Usual  int64   `json:"usual,omitempty"`
	// Queue is where merge-queue has a Forgejo PR waiting ("2nd in line, behind #41: its
	// title"), and Ahead the URL of the PR that status links, the one ahead of it in line.
	// Both are from a read of the whole PR, empty when it isn't waiting in line.
	Queue string `json:"queue,omitempty"`
	Ahead string `json:"ahead,omitempty"`

	// The head's CI run, and once merged the run on the merge commit, which releases it.
	// Release is that run's state as a check's, empty when the base runs nothing, and
	// ReleaseRun its page.
	CIStarted      int64  `json:"ciStarted,omitempty"`
	CIFinished     int64  `json:"ciFinished,omitempty"`
	Merge          string `json:"merge,omitempty"`
	Release        string `json:"release,omitempty"`
	ReleaseStarted int64  `json:"releaseStarted,omitempty"`
	Released       int64  `json:"released,omitempty"`
	ReleaseRun     string `json:"releaseRun,omitempty"`
	UsualCI        int64  `json:"usualCI,omitempty"`
	UsualRelease   int64  `json:"usualRelease,omitempty"`
	UsualTotal     int64  `json:"usualTotal,omitempty"`

	// Delivery is what a merged PR handed over still waits for on its way to delivered,
	// filled in when a conversation is read; empty once delivered.
	Delivery string `json:"delivery,omitempty"`
	// DeliveryStage is the stage Delivery waits on (StageRelease, StageDownstream,
	// StageCluster, StageApply or StageInstall), and Problem what stops a PR handed over landing or
	// reaching delivered; both are filled in when a conversation is read.
	DeliveryStage string `json:"deliveryStage,omitempty"`
	// DeliveryStep, DeliverySubject, DeliveryUsual and DeliveryLate are Delivery in parts
	// (Delivery.Now), for the strip to draw the step as its icon and, once it is late, the
	// limit it passed (AGT-83).
	DeliveryStep    string `json:"deliveryStep,omitempty"`
	DeliverySubject string `json:"deliverySubject,omitempty"`
	DeliveryUsual   int64  `json:"deliveryUsual,omitempty"`
	DeliveryLate    int64  `json:"deliveryLate,omitempty"`
	Problem         string `json:"problem,omitempty"`
	// Delivered says strip-owner followed it to delivered, filled in when a conversation is
	// read: a release that failed on its merge commit and a later one carried (AGT-19).
	Delivered bool `json:"delivered,omitempty"`
	// ToCome is the steps the PR has still to go through, as the last PR delivered on
	// its repo went through them, each with how long it usually takes, filled in when a
	// conversation is read (ATC-223, Nelson: "i want to know what stages are coming up").
	ToCome []StepToCome `json:"toCome,omitempty"`
}

// Key names a PR across hosts; GitHub and Forgejo can both have owner/repo #1. A commit
// handed over is named by its sha.
func (n Note) Key() string {
	if n.Commit() {
		return fmt.Sprintf("%s/%s@%s", n.Host, n.Repo, n.Merge)
	}
	return fmt.Sprintf("%s/%s#%d", n.Host, n.Repo, n.Number)
}

// Commit says the record is a commit made straight to a default branch and handed over
// with no PR, such as an at menu edit fzt-frontend commits (AGT-55): it has no number,
// its merge commit is itself, and it is followed from merged to delivered like a PR.
func (n Note) Commit() bool { return n.Number == 0 && n.Merge != "" }

// Ref is how the strip and the records name it: "#12" for a PR, a commit by its sha.
func (n Note) Ref() string {
	if n.Commit() {
		if len(n.Merge) > 7 {
			return n.Merge[:7]
		}
		return n.Merge
	}
	return fmt.Sprintf("#%d", n.Number)
}

// Done is a state that never changes again, so a saved one can be believed.
func (n Note) Done() bool { return n.State == "merged" || n.State == "closed" }

// Releasing is a merged PR whose release run hasn't finished, still followed for the
// panel's times though nothing about the PR itself can change.
func (n Note) Releasing() bool {
	return n.State == "merged" && (n.Release == CheckRunning || n.Release == CheckWaiting)
}

// Running says something of the PR the panel shows as running time is still under way:
// its CI, its release or a check. While it is, the panel's view of it is redrawn each
// second, so that time counts up.
func (n Note) Running() bool {
	if n.CIStarted > 0 && n.CIFinished == 0 && !n.Done() || n.Releasing() && n.ReleaseStarted > 0 {
		return true
	}
	if n.Done() {
		return false
	}
	for _, c := range n.Checks {
		if c.State == CheckRunning && c.Started > 0 {
			return true
		}
	}
	return false
}

// Conversation is everything the strip keeps for one conversation. State is the strip
// package's own, kept whole; Version is what Save compares.
type Conversation struct {
	Version int64
	State   []byte
	PRs     []Note
	History []Note
}

// Base is where this user's state lives: $XDG_STATE_HOME, else ~/.local/state. It is
// always local disk: SQLite's locking isn't reliable on a network share.
func Base() string {
	if base := os.Getenv("XDG_STATE_HOME"); base != "" {
		return base
	}
	home, _ := os.UserHomeDir()
	return filepath.Join(home, ".local", "state")
}

// Dir is strip-owner's folder: its database, socket, lock and log.
func Dir() string { return filepath.Join(Base(), "strip-owner") }

// StepToCome is a step a PR has still to go through: its name as it shows once done,
// and how long it usually takes, 0 when unknown.
type StepToCome struct {
	Step  string `json:"step"`
	Usual int64  `json:"usual,omitempty"`
}
