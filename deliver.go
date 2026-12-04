package records

import (
	"cmp"
	"fmt"
	"path"
	"slices"
	"strings"
	"time"
)

// A PR handed over isn't finished when it merges: strip-owner follows it until it is
// delivered, released, taken up by every repo that bumps it, run by the home cluster
// wherever an Argo CD app is built from one of those repos, applied by whatever applies one
// of them where it runs (homesvc on the NAS, avatars/home), and installed on this PC,
// starting any workflow that would otherwise wait for an agent to start it by hand. Its
// session waits through all of it, held, and hears once: when it is delivered, or when
// something on the way needs it (AHT-69).

// Timings of the delivery's steps, beside the checks' and stages'.
const (
	StageDownstream = "@downstream" // a repo started on a bump, until its release carries it
	StageInstall    = "@install"    // a release published, until at-update or home-sync installed it here
	StageCluster    = "@cluster"    // a release published, until the cluster runs it
	// The cluster done, until its applier applied it: named for the NAS, the first applier
	// (AHT-177), so the usual times already kept for it still count.
	StageApply = "@nas"
)

// Target is one repo the change has to reach: the PR's own, or one that takes it up.
type Target struct {
	Repo string `json:"repo"`
	// Needs is what a downstream repo's release has to carry: "<module> <version>".
	// The PR's own repo has none: its release is the one holding the merge commit.
	Needs string `json:"needs,omitempty"`
	// ModPath is the folder of the go.mod a downstream repo bumps.
	ModPath string `json:"modPath,omitempty"`
	// QueueBumps says merge-queue writes a downstream repo's bump onto its main, one commit
	// once the release it needs is tagged: a repo on pipeline-templates' suites (MQ-8).
	// strip-owner starts nothing for it. Off them, false, its take-up run (dispatch.yml)
	// opens a PR, which a record kept before the field was also reads as.
	QueueBumps bool   `json:"queueBumps,omitempty"`
	Tag        string `json:"tag,omitempty"` // its release that carries the change
	// ReleaseURL is that release's page on Forgejo, which the delivered post links.
	ReleaseURL string `json:"releaseURL,omitempty"`
	// Steps are the steps it finished, in order, which the delivered post lists (ATC-155).
	Steps []StepDone `json:"steps,omitempty"`
	// Since is when its current step began, which its usual time is measured against.
	Since int64 `json:"since"`
	// Started is when strip-owner started its bump or release, so it is started once.
	Started int64  `json:"started,omitempty"`
	Run     string `json:"run,omitempty"` // the workflow strip-owner started: dispatch.yml or release.yml
	// Retried is the failed run of Run that strip-owner started once more.
	Retried string `json:"retried,omitempty"`
	// Reran is when strip-owner ran the failed runs on the merge commit again, which the
	// session asks for when it reads the failure as outside the change (AHT-139), and
	// RerunWhy is the reason it gave.
	Reran    int64  `json:"reran,omitempty"`
	RerunWhy string `json:"rerunWhy,omitempty"`
	// Held is what holds the change where a run on the merge commit failed: a later run of
	// the same workflow on its branch, on a commit holding the merge, that delivered or, for a
	// workflow that reports no delivery, passed (AGT-19, SO-4). A record from before SO-4 may
	// name the cluster running such a commit, which no longer counts.
	Held string `json:"held,omitempty"`
	// Delivered is what the runs on the merge commit said they delivered, where no release
	// carries the change: "applied" (a tofu apply ran), "none" (nothing in the change was
	// theirs to deliver), or "" where they passed and reported nothing (a workflow that only
	// checks); DeliveredRun is the page of the run that said it (pipeline-templates' delivered
	// job output, SO-4).
	Delivered    string `json:"delivered,omitempty"`
	DeliveredRun string `json:"deliveredRun,omitempty"`
	// Retook is the take-up PR that conflicted with main, which strip-owner started a
	// new take-up over (PIPT-3).
	Retook string `json:"retook,omitempty"`
	// Updated is the head of the take-up PR strip-owner brought level with a main that
	// refuses an outdated branch, so it is updated once per head (FORGEJO-5).
	Updated string `json:"updated,omitempty"`
	// Unreleased is the release run strip-owner started that passed without releasing the
	// change: the repo made no release of it (AGT-20).
	Unreleased string `json:"unreleased,omitempty"`
	Released   bool   `json:"released,omitempty"`
	Followed   bool   `json:"followed,omitempty"` // the repos that take its release up are listed
	// Deployed says every Argo CD app built from its repo runs the change, or none is.
	Deployed bool `json:"deployed,omitempty"`
	// Apps are the Argo CD apps built from its repo, and Cluster what the cluster last
	// showed while it waited for them.
	Apps    []string `json:"apps,omitempty"`
	Cluster string   `json:"cluster,omitempty"`
	// Applier is what applies its repo where it runs, as it reports on ntfy's activity
	// topic: homesvc/nas (AHT-177), or the source its fleet entry names, such as
	// avatars/home for avatar-pack (AVATARS-6); "" where nothing is waited for.
	Applier string `json:"applier,omitempty"`
	// Applied says its applier runs the change, or there is none to wait for;
	// AppliedCommit is the commit it applied that holds the change, and Applying what it
	// last showed while it waited. Their names in JSON are the NAS's, the first applier's,
	// so a delivery in flight reads the same.
	Applied       bool   `json:"onNAS,omitempty"`
	AppliedCommit string `json:"nasCommit,omitempty"`
	Applying      string `json:"nas,omitempty"`
	Tool          string `json:"tool,omitempty"` // what at-update installs it as here
	// PCs is each home PC's result of installing Tool's release, which the install step
	// waits on and the delivered post lists (AGT-67); none where only this PC's is read.
	PCs []PCResult `json:"pcs,omitempty"`
	// Delivers says its release run runs at-update on every home PC its manifest targets
	// and passes only once each has taken the release: a repo on the release suite with the
	// app topic (pipeline-templates' suites/topics.mjs). Its name in JSON is home-sync's,
	// the first to run it, so a delivery kept before reads the same.
	Delivers bool `json:"homeSync,omitempty"`
	// Job is the job of the release run that does it, JobDeliver.
	Job string `json:"deliveryJob,omitempty"`
	// Late is the limit its current step has passed (pr.LateAfter), 0 while it hasn't: the
	// strip shows it, and it wakes nobody, since its session can only wait on strip-owner,
	// which already follows the step (AGT-83). It is the limit rather than the time so far,
	// so a step that stays late reads the same on every later look and is told once (AHT-71).
	Late int64 `json:"late,omitempty"`
	Done bool  `json:"done,omitempty"`
}

// PCResult is a home PC's result of installing a release, as at-update there said it:
// the release it installed, or why it didn't take it (it failed, or it is checked out and
// takes it on its next catch-up), with the release it runs instead where known. None of
// those yet: it is still being waited for.
type PCResult struct {
	Name    string `json:"name"`
	Version string `json:"version,omitempty"`
	Failed  string `json:"failed,omitempty"`
	Away    bool   `json:"away,omitempty"`
	Runs    string `json:"runs,omitempty"`
	At      int64  `json:"at,omitempty"`
}

// waited says the PC is still being waited for.
func (r PCResult) waited() bool { return r.Version == "" && r.Failed == "" && !r.Away }

// Result is the PC's result as the delivered post says it. Why a PC failed is at-update's
// word, so the post says only that it failed, and the Claude rows say why (Failure, SO-12).
func (r PCResult) Result(tool string) string {
	runs := ""
	if r.Runs != "" {
		runs = ", runs " + r.Runs
	}
	switch {
	case r.Version != "":
		return tool + " " + r.Version
	case r.Failed != "":
		return tool + ": failed" + runs
	case r.Away:
		return tool + ": checked out" + runs
	}
	return tool + ": no word" + runs
}

// Failure is the Claude row saying why the PC failed, as it said, for a notice or the
// delivered post; none for a PC that didn't fail.
func (r PCResult) Failure() [][2]string {
	if r.Failed == "" {
		return nil
	}
	return [][2]string{{r.Name + " failed", plain.Replace(firstLine(r.Failed))}}
}

func firstLine(s string) string {
	line, _, _ := strings.Cut(strings.TrimSpace(s), "\n")
	return line
}

// StepDone is a step of a target's delivery that finished: its stage (StageRelease,
// StageDownstream, StageCluster, StageApply or StageInstall), when strip-owner saw it finish, and
// how long it took, 0 when it took none of ours (a release already made, or a run that
// released nothing).
type StepDone struct {
	Stage string `json:"stage"`
	At    int64  `json:"at"`
	Took  int64  `json:"took,omitempty"`
}

// The steps of a delivery, each the verb of what a target waits for. The strip draws a
// step as its icon followed by its subject, so the words stay here and in Doing.
const (
	StepCopying    = "copying"     // Forgejo copying the GitHub module a target takes up
	StepTaking     = "taking"      // a target taking up a module's new version
	StepReleasing  = "releasing"   // a target's release
	StepRollingOut = "rolling out" // its Argo CD apps rolling out on the cluster
	StepReading    = "reading"     // reading the cluster for it
	StepApplying   = "applying"    // its applier applying it (homesvc on the NAS, avatars/home)
	StepInstalling = "installing"  // at-update installing it here
)

// applier is what applied its repo, as the delivered post names it. A delivery that
// finished its apply before strip-owner recorded appliers can only have had homesvc's on
// the NAS, the one there was.
func (t Target) applier() string {
	return cmp.Or(t.Applier, "homesvc/nas")
}

// Step is what the target is waiting for, and the timing it is measured by.
func (t Target) Step() (doing, stage string) {
	w := t.waiting()
	return w.doing, w.stage
}

// waiting is the first thing a target waits for: in words, its step's verb and
// subject, and its stage; empty when it waits for nothing.
type waiting struct{ doing, step, subject, stage string }

func (t Target) waiting() waiting {
	name := path.Base(t.Repo)
	switch {
	case !t.Released && t.Needs != "":
		module, version, _ := strings.Cut(t.Needs, " ")
		module = path.Base(module)
		if len(version) == 40 { // a commit, for a module taken up by commit
			version = version[:7]
			if t.Started == 0 && !t.QueueBumps {
				// The take-up starts once Forgejo's copy of the GitHub module holds it.
				return waiting{"Forgejo copying " + module + " " + version, StepCopying, module + " " + version, StageDownstream}
			}
		}
		return waiting{name + " taking " + module + " " + version, StepTaking, name + " ← " + module + " " + version, StageDownstream}
	case !t.Released:
		return waiting{"releasing " + name, StepReleasing, name, StageRelease}
	case !t.Deployed && len(t.Apps) > 0:
		return waiting{t.apps() + " rolling out on the cluster", StepRollingOut, t.apps(), StageCluster}
	case !t.Deployed:
		return waiting{"reading the cluster for " + name, StepReading, name, StageCluster}
	case t.Applier != "" && !t.Applied:
		return waiting{t.Applier + " applying " + name, StepApplying, name, StageApply}
	case t.Tool != "" && !t.Done:
		doing := "installing " + t.Tool + " " + t.Tag
		var left []string
		for _, r := range t.PCs {
			if r.waited() {
				left = append(left, r.Name)
			}
		}
		if len(left) > 0 {
			doing += " on " + strings.Join(left, ", ")
		}
		return waiting{doing, StepInstalling, t.Tool + " " + t.Tag, StageInstall}
	}
	return waiting{}
}

// A session reads what its PR's current step does and what follows it in a notice's
// Claude rows, and what each finished step did in the delivered post's, so it never fills
// in from general knowledge how a change reaches where it runs: a session closed its work
// package on a wrong guess at how at-home-tools' release reaches the PCs, which the
// release run does itself (AHT-221). Each is the step's mechanism, not its progress, so
// a notice holding it changes only when the step does.

// Does is what the target's current step does, "" when it waits for nothing.
func (t Target) Does() string {
	return t.does(t.waiting().stage)
}

// does is what the target's step of stage does.
func (t Target) does(stage string) string {
	name := path.Base(t.Repo)
	switch stage {
	case StageDownstream:
		module, version, _ := strings.Cut(t.Needs, " ")
		commit := len(version) == 40
		if commit {
			version = version[:7]
		}
		wants := path.Base(module) + " " + version
		if t.QueueBumps {
			return "merge-queue writes " + name + "'s dependency bump to " + wants + " onto its main as one commit once that release is tagged, " +
				"or says on the PR it landed why it couldn't; strip-owner reads " + name + "'s main on each look, which a push there brings, " +
				"until its go.mod requires " + wants + " or newer; then " + t.releases()
		}
		s := ""
		if commit && t.Started == 0 && !t.Released {
			s = "Forgejo's copy of " + module + " has to hold commit " + version + " before strip-owner starts " + name + "'s take-up; then "
		}
		return s + name + "'s take-up run opens a PR moving its go.mod to " + wants +
			", which Forgejo's scheduled merge lands on its main; then " + t.releases()
	case StageRelease:
		return t.releases()
	case StageCluster:
		if len(t.Apps) == 0 {
			return "strip-owner reads the cluster's Argo CD apps for any built from " + name + "; with none, nothing on the cluster is waited for"
		}
		return "Argo CD syncs " + t.apps() + " to a commit holding the change; the step ends when each is Synced and Healthy and runs " + name + "'s images at their releases or later"
	case StageApply:
		return t.applier() + " applies " + name + " where it runs and reports each apply on ntfy's activity topic; the step ends at a report naming a commit that holds the change as applied"
	case StageInstall:
		what := cmp.Or(t.Tool, name)
		if t.Tag != "" {
			what += " " + t.Tag
		}
		s := t.Installer() + " installs " + what + " on this PC; the step ends when this PC's " + InstalledRecord + " lists it at that release or later. strip-owner reads no other PC's installs"
		if len(t.PCs) > 0 {
			s = t.Installer() + " on each home PC the app's at-app.json targets (of shell-config-profile-home's machine/state.json) installs " + what + " and says so on ntfy's activity topic; " +
				"a PC's word is that, or the release run's delivery job's line for it naming the app at the release (its cleanup lines aren't its result), or once the job ends, its run there finishing; " +
				"the step ends when every targeted PC has installed it, a PC pipeline-templates' home-sync/checked-out.json lists as away not waited for, and a PC that failed holds it, told as Install failed, until it takes the release (AGT-81, AGT-84)"
		}
		if t.Delivers {
			s += "; the release run's delivery job already ran " + t.Installer() + " on every targeted PC"
		}
		return s
	}
	return ""
}

// InstalledRecord is where a PC's installs are recorded, as the delivery's Claude rows
// name it (pr.ReadInstalled reads it): at-update's record (AHT-231).
const InstalledRecord = `%LOCALAPPDATA%\at-update\tools.json (at-update's record)`

// JobDeliver is the release run's job that delivers a release to the home PCs, for a repo
// whose fleet entry has the app topic (pipeline-templates' suites/topics.mjs): the release
// suite's own job, which runs at-update on each PC.
const JobDeliver = "deliver"

// Installer is what installs the target's release on a home PC: at-update (AHT-231).
func (t Target) Installer() string {
	return "at-update"
}

// deliveryJob names the release run's delivery job, as the Claude rows cite it.
func (t Target) deliveryJob() string {
	return "pipeline-templates' release suite, job deliver"
}

// releases is what releasing the target does.
func (t Target) releases() string {
	name := path.Base(t.Repo)
	if t.Delivers {
		return "the release run on " + name + "'s main publishes its release, then runs " + t.Installer() + " on every home PC its at-app.json targets " +
			"(" + t.deliveryJob() + ") and passes only once each targeted PC's " +
			t.Installer() + " has taken the release, a PC home-sync/checked-out.json lists as away excepted"
	}
	return "the runs on " + name + "'s main publish a release carrying the change, or apply it, as each run's jobs report " +
		"(their delivered output), or strip-owner starts its release workflow where only a start runs it; when they pass " +
		"having released nothing of it, its main CI stands for its release; a failed run is carried only by a later run of " +
		"its workflow, on a commit holding the change, that delivered it"
}

// did is what the target's finished step of stage did, as the delivered post's Claude
// rows say it.
func (t Target) did(stage string) string {
	name := path.Base(t.Repo)
	pcs := ""
	if t.Delivers {
		pcs = ", then ran " + t.Installer() + " on every home PC its at-app.json targets (" + t.deliveryJob() + "), " +
			"passing only once each targeted PC's " + t.Installer() + " had taken it, a PC home-sync/checked-out.json lists as away excepted"
	}
	switch stage {
	case StageRelease, StageDownstream:
		s := ""
		if t.Needs != "" {
			module, version, _ := strings.Cut(t.Needs, " ")
			if len(version) == 40 {
				version = version[:7]
			}
			s = name + "'s main took up " + path.Base(module) + " " + version + "; "
		}
		switch {
		case t.Tag != "":
			return s + name + "'s release run published " + t.Tag + pcs
		case t.Unreleased != "":
			return s + "its run passed and made no release of it, so nothing of " + name + " is released or installed"
		case t.Held != "" && t.Needs == "":
			return "the run on " + name + "'s merge commit failed; strip-owner counted " + t.Held +
				" as its release, as running a commit that holds the change"
		case t.Delivered == "applied" && t.Needs == "":
			return "the tofu apply in the run on " + name + "'s merge commit applied it, as that run's job reported"
		case t.Delivered == "none" && t.Needs == "":
			return "the runs on " + name + "'s merge commit passed and reported nothing in the change to deliver"
		}
		return s + "the runs on " + name + "'s main passed without a release of it, so its main CI stands for its release"
	case StageCluster:
		return "Argo CD ran " + t.apps() + " Synced and Healthy at a commit holding the change"
	case StageApply:
		return t.applier() + " reported on ntfy's activity topic applying a commit that holds the change"
	case StageInstall:
		if len(t.PCs) > 0 {
			return "each targeted home PC's result, in the rows above, is its " + t.Installer() + "'s word on ntfy's activity topic or the release run's delivery job's line for it: installed, " +
				"or checked out, which takes the release at that PC's next catch-up; every other targeted PC took it (AGT-84)"
		}
		s := "this PC's " + InstalledRecord + " listed " + cmp.Or(t.Tool, name) + " at " + t.Tag + " or later; strip-owner read no other PC's installs"
		if t.Delivers {
			s += ": the other targeted PCs, but any listed away, took it in the release run's delivery job"
		}
		return s
	}
	return ""
}

// Facts are the Claude rows a notice about the target's current step carries: what the
// step does and what follows it.
func (t Target) Facts() [][2]string {
	return [][2]string{{"this step", t.Does()}, {"then", t.Ahead()}}
}

// Ahead is what follows the target's current step, in order, ending at the delivered post.
func (t Target) Ahead() string {
	name := path.Base(t.Repo)
	var steps []string
	stage := t.waiting().stage
	if stage == "" {
		return ""
	}
	if stage == StageDownstream || stage == StageRelease {
		steps = append(steps, "any repo whose go.mod requires its Go module takes the release up, each followed the same way")
	}
	if stage != StageCluster && stage != StageApply && stage != StageInstall {
		if len(t.Apps) > 0 {
			steps = append(steps, t.apps()+" rolling it out on the cluster")
		} else {
			steps = append(steps, "the cluster's Argo CD apps built from "+name+", if any, rolling it out")
		}
	}
	if stage != StageApply && stage != StageInstall {
		if t.Applier != "" {
			steps = append(steps, t.Applier+" applying it")
		} else {
			steps = append(steps, "what applies "+name+" where it runs, if anything does (homesvc on the NAS, or the applier its fleet entry names), applying it")
		}
	}
	if stage != StageInstall {
		steps = append(steps, t.Installer()+" installing it on each home PC its at-app.json targets, where it is an app")
	}
	steps = append(steps, "Release complete, once every repo the change reaches is done")
	return strings.Join(steps, "; then ")
}

// apps names the Argo CD apps built from its repo, by name while there are two or fewer.
func (t Target) apps() string {
	if len(t.Apps) <= 2 {
		return strings.Join(t.Apps, " and ")
	}
	return fmt.Sprintf("%s's %d apps", path.Base(t.Repo), len(t.Apps))
}

// Delivery is a merged PR's way to delivered.
type Delivery struct {
	Targets []Target `json:"targets,omitempty"`
	Done    bool     `json:"done,omitempty"`
	Applied bool     `json:"applied,omitempty"` // a GitHub merge's Terraform apply passed
	// Ticket is the work package the PR's description links, read once it is delivered.
	Ticket string `json:"ticket,omitempty"`
	// Quiet says it was delivered without waking its session, which hadn't chosen to
	// continue (AGT-83, ATC-295): its window is alerted instead, once its last PR lands.
	Quiet bool `json:"quiet,omitempty"`
	// Continues says its session chose to go on after landing (ATC-295): it is woken once
	// its PRs have all landed, and the work package is left open. The post says so.
	Continues bool `json:"continues,omitempty"`
}

// Open says the delivery is still being followed.
func (d Delivery) Open() bool { return !d.Done }

// current is the step the delivery is named by: the first that is late, else the first
// waited for, so a late step anywhere is the one the strip shows; ok is false when it
// waits for none.
func (d Delivery) current() (Target, waiting, bool) {
	for _, late := range []bool{true, false} {
		for _, t := range d.Targets {
			if w := t.waiting(); w.doing != "" && (!late || t.Late > 0) {
				return t, w, true
			}
		}
	}
	return Target{}, waiting{}, false
}

// Doing is what it waits for, with its usual seconds when known.
func (d Delivery) Doing(usual func(repo, stage string) int64) string {
	t, w, ok := d.current()
	if !ok {
		return "delivering"
	}
	doing := w.doing
	if took := usual(t.Repo, w.stage); took > 0 {
		doing += " · usually " + Took(took)
	}
	return doing
}

// Stage is the stage of what it waits for, "" when it waits for none.
func (d Delivery) Stage() string {
	_, w, _ := d.current()
	return w.stage
}

// Now is what it waits for as the strip draws it: its step, the step's subject, the
// step's usual seconds, 0 when unknown, and the limit it is late past, 0 while it isn't
// (AGT-83); all empty when it waits for none, which the strip shows as delivering.
func (d Delivery) Now(usual func(repo, stage string) int64) (step, subject string, took, late int64) {
	t, w, ok := d.current()
	if !ok {
		return "", "", 0, 0
	}
	return w.step, w.subject, usual(t.Repo, w.stage), t.Late
}

// nowKey is the step Now names, as stepKey names it done, "" with none waiting.
func (d Delivery) nowKey() string {
	t, w, ok := d.current()
	if !ok {
		return ""
	}
	return stepKey(w.stage, t.Repo)
}

// Post is what the session hears when the delivery is done, which Nelson reads in the
// window as the system's report (ATC-155): data, no prose. Under "Release complete", a
// table of what released (each release linked, or for a repo that publishes none, the
// commit its applier applied where one applies it, else the run on its merge commit
// as main CI, said failed where it failed and something later stood in for it), the PR
// by its title cut to fit, and the
// work package its description links; then a table of each step from opening the PR to
// complete, with when it finished, how long it took and how long it usually takes. It
// gives no instruction (AGT-31). usual is a repo's usual seconds for a stage, 0 when
// unknown; times are said in now's zone.
func (d Delivery) Post(n Note, usual func(repo, stage string) int64, now time.Time) string {
	about := d.Carried(n)
	pr := n.URL
	if n.Title != "" {
		pr = "[" + TableCell.Replace(linkText.Replace(cut(n.Title, prTitleWidth))) + "](" + n.URL + ")"
	}
	what := "PR"
	if n.Commit() {
		what = "commit"
	}
	about = append(about, [2]string{what, pr})
	if d.Ticket != "" {
		about = append(about, [2]string{"ticket", "[" + path.Base(d.Ticket) + "](" + d.Ticket + ")"})
	}
	if d.Continues {
		// The session chose to go on after landing (ATC-295), which Nelson sees here.
		about = append(about, [2]string{"continues", continuesRow(d.Ticket != "")})
	}

	type row struct {
		step     string
		at, took int64
		usual    int64
	}
	var rows []row
	if n.Opened > 0 {
		rows = append(rows, row{step: "opened", at: n.Opened})
	}
	if n.CIStarted > 0 && n.CIFinished > n.CIStarted {
		rows = append(rows, row{"CI", n.CIFinished, n.CIFinished - n.CIStarted, usual(n.Repo, StageCI)})
	}
	if n.Merged > 0 {
		took := int64(0)
		if n.Opened > 0 && n.Merged > n.Opened {
			took = n.Merged - n.Opened
		}
		if n.Commit() {
			// A commit made straight to main has no PR before it: it starts committed.
			rows = append(rows, row{step: "committed", at: n.Merged})
		} else {
			rows = append(rows, row{"merged", n.Merged, took, usual(n.Repo, WholePR)})
		}
	}
	merged := len(rows)
	does := map[string]string{} // what each step does, by its row's name
	for _, t := range d.Targets {
		name := path.Base(t.Repo)
		for _, s := range t.stepsDone() {
			r := row{at: s.At, took: s.Took, usual: usual(t.Repo, s.Stage)}
			switch s.Stage {
			case StageRelease, StageDownstream:
				r.step = "release " + name
				if t.Needs == "" && t.Tag == "" && t.Unreleased == "" {
					r.step = "main CI " + name
				}
				if t.Needs == "" && n.ReleaseStarted > 0 && n.Released > n.ReleaseStarted {
					// The PR's own release is its release run, as the strip times it.
					r.at, r.took, r.usual = n.Released, n.Released-n.ReleaseStarted, usual(t.Repo, StageRelease)
				}
			case StageCluster:
				r.step = "cluster " + t.apps()
			case StageApply:
				r.step = t.applier() + " " + name
			case StageInstall:
				r.step = "install " + t.Tool
			default:
				continue
			}
			rows = append(rows, r)
			does[r.step] = t.did(s.Stage)
		}
	}
	// The repos' steps interleave, so they are listed in the order they finished.
	slices.SortStableFunc(rows[merged:], func(a, b row) int { return cmp.Compare(a.at, b.at) })
	if last := d.last(); last > n.Merged && n.Merged > 0 {
		rows = append(rows, row{step: "complete", at: last, took: last - n.Merged})
	}

	var b strings.Builder
	b.WriteString("**Release complete**\n\n")
	// Keys and values have no header, and GFM has no table without one, so its header
	// is empty; at-claude draws a table whose header is all empty as its rows alone
	// (ATC-159).
	b.WriteString("| | |\n|---|---|\n")
	for _, a := range about {
		b.WriteString("| " + a[0] + " | " + a[1] + " |\n")
	}
	// The steps sit beside the facts where the window has the room: markdown has no
	// layout, so a comment other renderers hide asks at-claude for it (ATC-176).
	b.WriteString("\n<!-- side-by-side -->\n\n| step | at | took | usual |\n|---|---|---|---|\n")
	for _, r := range rows {
		at, took, use := "", "", ""
		if r.at > 0 {
			at = ClockAt(r.at, now)
		}
		if r.took > 0 {
			took = Took(r.took)
		}
		if r.usual > 0 && r.took > 0 {
			use = Took(r.usual)
		}
		b.WriteString("| " + r.step + " | " + at + " | " + took + " | " + use + " |\n")
	}
	// What each step did is the session's, behind the post Nelson reads (ATC-178), so it
	// knows what delivered covers, which PCs included (AHT-221).
	var facts [][2]string
	for _, r := range rows {
		facts = addRow(facts, r.step, plain.Replace(does[r.step]))
	}
	// Why a PC failed, as it said, which the post's row for it leaves out (SO-12).
	for _, t := range d.Targets {
		for _, r := range t.PCs {
			for _, f := range r.Failure() {
				facts = addRow(facts, f[0], f[1])
			}
		}
	}
	if len(facts) > 0 {
		b.WriteString("\n" + ForClaude + "\n\n")
		table(&b, facts)
	}
	return strings.TrimRight(b.String(), "\n")
}

// continuesRow is the post's row for a session that chose to go on after landing: it is
// woken, and the work package, if the PR links one, stays open for it.
func continuesRow(ticket bool) string {
	if ticket {
		return "session woken once its PRs land; ticket left open"
	}
	return "session woken once its PRs land"
}

// carried is what carries the change, as the delivered post's rows key it: each release,
// the commit an applier applied, the run on the merge commit as main CI, or none, and
// a GitHub merge's apply.
func (d Delivery) Carried(n Note) [][2]string {
	var about [][2]string
	released := slices.ContainsFunc(d.Targets, func(t Target) bool { return t.Tag != "" })
	for _, t := range d.Targets {
		name := path.Base(t.Repo)
		switch {
		case t.Tag != "" && t.ReleaseURL != "":
			about = append(about, [2]string{"release", name + " [" + t.Tag + "](" + t.ReleaseURL + ")"})
		case t.Tag != "":
			about = append(about, [2]string{"release", name + " " + t.Tag})
		case t.Unreleased != "":
			about = append(about, [2]string{"release", name + ": none ([run](" + t.Unreleased + "))"})
		case t.AppliedCommit != "":
			// A repo applied without a release (homesvc on the NAS applying nas-backup's
			// main) is delivered by that apply, so the post names the applier and links the
			// commit it runs (AHT-177), by what it did rather than its hash (SO-12).
			applied := "applied"
			if n.Host != "" {
				applied = "[applied](https://" + n.Host + "/" + t.Repo + "/commit/" + t.AppliedCommit + ")"
			}
			about = append(about, [2]string{t.applier(), name + " " + applied})
		case t.Needs == "" && n.ReleaseRun != "" && t.Held != "":
			// The run on its merge commit failed and something later stood in for it: the
			// post says the run failed and a later one carried the change, never "passed"
			// for a run that failed (infra-bootstrap run 485, its apply failed, SO-4). Which
			// run, by its page and commit, is the Claude row's (SO-12).
			about = append(about, [2]string{"main CI", name + " [failed](" + n.ReleaseRun + "), a later run carried the change"})
		case t.Needs == "" && t.Delivered == "applied" && t.DeliveredRun != "":
			// A run that applied the change says so, linked to the run whose job applied it (SO-4).
			about = append(about, [2]string{"main CI", name + " [applied](" + t.DeliveredRun + ")"})
		case t.Needs == "" && t.Delivered == "none" && t.DeliveredRun != "":
			about = append(about, [2]string{"main CI", name + " [passed](" + t.DeliveredRun + "), nothing to deliver"})
		case t.Needs == "" && n.ReleaseRun != "":
			// A repo that publishes no release is delivered by the runs on its merge
			// commit, so the post names that run, not a release it never makes (AGT-42).
			about = append(about, [2]string{"main CI", name + " [passed](" + n.ReleaseRun + ")"})
		case !d.Applied && !released:
			// A repo that releases nothing of its own, such as a GitHub module another
			// repo takes up, is listed only when nothing released the change.
			about = append(about, [2]string{"release", name + ": none"})
		}
	}
	if d.Applied {
		about = append(about, [2]string{"apply", "passed"})
	}
	// Each home PC's result of installing a release, so one that didn't take it shows
	// (AGT-67).
	for _, t := range d.Targets {
		for _, r := range t.PCs {
			about = append(about, [2]string{r.Name, r.Result(t.Tool)})
		}
	}
	return about
}

// prTitleWidth is how much of a PR's title the post shows.
const prTitleWidth = 60

// cut is s in at most width characters, ending in … where it was cut.
func cut(s string, width int) string {
	r := []rune(s)
	if len(r) <= width {
		return s
	}
	return strings.TrimRight(string(r[:width-1]), " ") + "…"
}

// stepsDone are the steps the target finished. A delivery followed before steps were
// kept has none recorded, so its steps are read from what it reached, untimed.
func (t Target) stepsDone() []StepDone {
	if len(t.Steps) > 0 {
		return t.Steps
	}
	var steps []StepDone
	if t.Released && (t.Tag != "" || t.Unreleased != "") {
		stage := StageRelease
		if t.Needs != "" {
			stage = StageDownstream
		}
		steps = append(steps, StepDone{Stage: stage})
	}
	if t.Deployed && len(t.Apps) > 0 {
		steps = append(steps, StepDone{Stage: StageCluster})
	}
	if t.Applied && t.AppliedCommit != "" {
		steps = append(steps, StepDone{Stage: StageApply})
	}
	if t.Done && t.Tool != "" {
		steps = append(steps, StepDone{Stage: StageInstall})
	}
	return steps
}

// last is when the delivery's last step finished, 0 when none is recorded.
func (d Delivery) last() int64 {
	var last int64
	for _, t := range d.Targets {
		for _, s := range t.Steps {
			last = max(last, s.At)
		}
	}
	return last
}

// clockAt is a moment as the post says it: the time of day, with the date on a day
// other than now's.
func ClockAt(at int64, now time.Time) string {
	t := time.Unix(at, 0).In(now.Location())
	if t.YearDay() == now.YearDay() && t.Year() == now.Year() {
		return t.Format("3:04 PM")
	}
	return t.Format("Jan 2 3:04 PM")
}

// Took is seconds as the strip says them.
func Took(seconds int64) string {
	d := time.Duration(seconds) * time.Second
	switch {
	case d < time.Minute:
		return fmt.Sprintf("%ds", seconds)
	case d < time.Hour:
		return fmt.Sprintf("%dm", int(d.Round(time.Minute).Minutes()))
	}
	return fmt.Sprintf("%dh%02dm", int(d.Hours()), int(d.Minutes())%60)
}

// The phases of a PR handed over, as at-claude's "Waiting on …" row names them (AGT-48).
const (
	PhaseCI       = "CI"       // its head's CI hasn't finished
	PhaseMerge    = "merge"    // CI done, not merged: merge-queue's to land
	PhaseMainCI   = "main CI"  // merged, the run on its merge commit (its release) not finished
	PhaseDelivery = "delivery" // released, still on its way to delivered
)

// Phase is where a PR handed over stands on its way to delivered.
func (n Note) Phase() string {
	switch {
	case n.Done() && n.Releasing():
		return PhaseMainCI
	case n.Done():
		return PhaseDelivery
	case n.State == "CI running" || slices.ContainsFunc(n.Checks, func(c Check) bool {
		return c.State == CheckRunning || c.State == CheckWaiting
	}):
		return PhaseCI
	default:
		return PhaseMerge
	}
}

// cell escapes what would end a table cell early.
var TableCell = strings.NewReplacer("|", `\|`)
