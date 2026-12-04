package records

import (
	"encoding/json"
	"strings"
	"testing"
	"time"
)

// Of a delivery's steps, the strip names a late one, with the limit it passed, wherever it
// is in the delivery (AGT-83); the hold's words and live row name the same step.
func TestNowNamesTheLateStep(t *testing.T) {
	d := Delivery{Targets: []Target{
		{Repo: "o/tool", Released: true, Deployed: true, Applied: true, Tool: "tool", Tag: "v1"},
		{Repo: "o/home", Needs: "o/tool v1", Late: 1800},
	}}
	none := func(string, string) int64 { return 0 }
	if step, subject, _, late := d.Now(none); step != StepTaking || subject != "home ← tool v1" || late != 1800 {
		t.Fatalf("%q %q %d", step, subject, late)
	}
	if doing, stage, key := d.Doing(none), d.Stage(), d.nowKey(); doing != "home taking tool v1" || stage != StageDownstream || key != stepKey(StageDownstream, "o/home") {
		t.Fatalf("%q %q %q", doing, stage, key)
	}
	d.Targets[1].Late = 0
	if step, _, _, late := d.Now(none); step != StepInstalling || late != 0 {
		t.Fatalf("with none late, the first waited for: %q %d", step, late)
	}
}

// A release run that runs at-update on every PC it targets says so, in the notice of a step on the
// way and in the delivered post, so a session knows which PCs delivered covers (AHT-221).
func TestAnAppReleaseSaysItReachesEveryTargetedPC(t *testing.T) {
	releasing := Target{Repo: "o/at-home-tools", Delivers: true, Job: JobDeliver}
	if does := releasing.Does(); !strings.Contains(does, "then runs at-update on every home PC its at-app.json targets") {
		t.Fatal(does)
	}
	// home-sync installs no release (AHT-231): a delivery kept before the job was says
	// at-update and the release suite's job too.
	if does := (Target{Repo: "o/at-home-tools", Delivers: true}).Does(); !strings.Contains(does, "then runs at-update on every home PC its at-app.json targets (pipeline-templates' release suite, job deliver)") || strings.Contains(does, "home-sync installing") {
		t.Fatal(does)
	}
	if does := releasing.Does(); !strings.Contains(does, "(pipeline-templates' release suite, job deliver)") {
		t.Fatal(does)
	}
	if then := releasing.Ahead(); !strings.Contains(then, "at-update installing it on each home PC its at-app.json targets") || !strings.HasSuffix(then, "Release complete, once every repo the change reaches is done") {
		t.Fatal(then)
	}
	installing := Target{Repo: "o/at-home-tools", Delivers: true, Job: JobDeliver, Released: true, Followed: true, Deployed: true, Applied: true, Tool: "at-home-tools", Tag: "v1.0.507"}
	if does := installing.Does(); !strings.Contains(does, "at-update installs at-home-tools v1.0.507 on this PC") || !strings.Contains(does, "strip-owner reads no other PC's installs") {
		t.Fatal(does)
	}
	if then := installing.Ahead(); then != "Release complete, once every repo the change reaches is done" {
		t.Fatal(then)
	}
	// Where each PC's word is waited for (AGT-67), the step says so.
	installing.PCs = []PCResult{{Name: "nelsonpc"}, {Name: "upstairspc", Version: "v1.0.507"}}
	if does := installing.Does(); !strings.Contains(does, "at-update on each home PC the app's at-app.json targets (of shell-config-profile-home's machine/state.json) installs at-home-tools v1.0.507") {
		t.Fatal(does)
	}
	if did := installing.did(StageInstall); !strings.Contains(did, "each targeted home PC's result, in the rows above") {
		t.Fatal(did)
	}

	n := Note{Repo: "o/at-home-tools", URL: "https://pr/7", Merged: 100}
	d := Delivery{Done: true, Targets: []Target{{Repo: "o/at-home-tools", Delivers: true, Job: JobDeliver, Tag: "v1.0.507", Tool: "at-home-tools", Released: true, Done: true,
		Steps: []StepDone{{StageRelease, 200, 100}, {StageInstall, 300, 100}}}}}
	_, forClaude, _ := strings.Cut(d.Post(n, func(string, string) int64 { return 0 }, time.Unix(400, 0)), ForClaude)
	for _, want := range []string{"| release at-home-tools | at-home-tools's release run published v1.0.507, then ran at-update on every home PC its at-app.json targets",
		"| install at-home-tools | this PC's %LOCALAPPDATA%\\\\at-update\\\\tools.json (at-update's record) listed at-home-tools at v1.0.507 or later; strip-owner read no other PC's installs: the other targeted PCs, but any listed away, took it in the release run's delivery job |"} {
		if !strings.Contains(forClaude, want) {
			t.Fatalf("%q lacks %q", forClaude, want)
		}
	}
}

// A repo on pipeline-templates' suites takes a release up by merge-queue's bump on its
// main, which strip-owner starts nothing for, so its take-up step says that, and a repo off
// them keeps its take-up run's PR (MQ-8).
func TestATakeUpSaysWhoBumpsMain(t *testing.T) {
	queued := Target{Repo: "o/pr", Needs: "forgejo.romaine.life/o/strip-protocol v0.1.5", QueueBumps: true}
	does := queued.Does()
	if !strings.HasPrefix(does, "merge-queue writes pr's dependency bump to strip-protocol v0.1.5 onto its main as one commit once that release is tagged, or says on the PR it landed why it couldn't; "+
		"strip-owner reads pr's main on each look, which a push there brings, until its go.mod requires strip-protocol v0.1.5 or newer; then the runs on pr's main") || strings.Contains(does, "take-up run") {
		t.Fatal(does)
	}
	if facts := queued.Facts(); facts[0][1] != does {
		t.Fatal(facts)
	}
	// By commit, merge-queue's bump waits on no Forgejo copy of strip-owner's.
	commit := strings.Repeat("a", 40)
	queued.Needs = "github.com/o/lib " + commit
	if doing, _ := queued.Step(); doing != "pr taking lib aaaaaaa" {
		t.Fatal(doing)
	}
	if does := queued.Does(); !strings.HasPrefix(does, "merge-queue writes pr's dependency bump to lib aaaaaaa onto its main") {
		t.Fatal(does)
	}
	// Off the suites, and in a record kept before the field was, the take-up run's PR.
	off := Target{Repo: "o/tool", Needs: "forgejo.romaine.life/o/strip-protocol v1.2.34"}
	if does := off.Does(); !strings.HasPrefix(does, "tool's take-up run opens a PR moving its go.mod to strip-protocol v1.2.34, which Forgejo's scheduled merge lands on its main; then ") {
		t.Fatal(does)
	}
	off.Needs = "github.com/o/lib " + commit
	if doing, _ := off.Step(); doing != "Forgejo copying lib aaaaaaa" {
		t.Fatal(doing)
	}
	if does := off.Does(); !strings.HasPrefix(does, "Forgejo's copy of github.com/o/lib has to hold commit aaaaaaa before strip-owner starts tool's take-up; then tool's take-up run opens a PR") {
		t.Fatal(does)
	}
	var kept Target
	if err := json.Unmarshal([]byte(`{"repo":"o/tool","needs":"m v1","since":1}`), &kept); err != nil || kept.QueueBumps {
		t.Fatal(kept, err)
	}
	if b, err := json.Marshal(Target{Repo: "o/tool"}); err != nil || strings.Contains(string(b), "queueBumps") {
		t.Fatal(string(b), err)
	}
}

// A run on the merge commit that failed is never called passed: where something later
// stood in for it as the release, the post says the run failed and a later one carried
// the change, and the Claude rows name it (infra-bootstrap run 485, whose apply failed,
// SO-4): its page and commit are the session's, not the post's (SO-12).
func TestAFailedMainRunIsNeverCalledPassed(t *testing.T) {
	none := func(string, string) int64 { return 0 }
	run := "https://forgejo/o/infra-bootstrap/actions/runs/485"
	stoodIn := "release.yml's run https://forgejo/o/infra-bootstrap/actions/runs/486 on 4f2a9c1, which delivered"
	n := Note{Repo: "o/infra-bootstrap", URL: "https://pr/63", Merged: 100, Release: CheckFailed, ReleaseRun: run}
	held := Delivery{Done: true, Targets: []Target{{Repo: "o/infra-bootstrap", Held: stoodIn,
		Released: true, Followed: true, Deployed: true, Applied: true, Done: true, Steps: []StepDone{{StageRelease, 200, 100}}}}}
	post := held.Post(n, none, time.Unix(400, 0))
	for _, want := range []string{
		"| main CI | infra-bootstrap [failed](" + run + "), a later run carried the change |",
		"| main CI infra-bootstrap | the run on infra-bootstrap's merge commit failed; strip-owner counted " + stoodIn + " as its release",
	} {
		if !strings.Contains(post, want) {
			t.Fatalf("%q lacks %q", post, want)
		}
	}
	if strings.Contains(post, "passed") {
		t.Fatalf("a failed run called passed: %q", post)
	}
	if leaks := Leaks(post); leaks != nil {
		t.Fatalf("the post holds %q: %q", leaks, post)
	}

	n.Release = CheckPassed
	passed := held
	passed.Targets = []Target{held.Targets[0]}
	passed.Targets[0].Held = ""
	if post := passed.Post(n, none, time.Unix(400, 0)); !strings.Contains(post, "| main CI | infra-bootstrap [passed]("+run+") |") {
		t.Fatalf("a passed run: %q", post)
	}
}

// A run on the merge commit that applied the change, or reported nothing in it to deliver,
// is said as its job reported it, linked to that run, never as a bare "passed" (SO-4).
func TestTheMainRunSaysWhatItDelivered(t *testing.T) {
	none := func(string, string) int64 { return 0 }
	applyRun := "https://forgejo/o/infra-bootstrap/actions/runs/490"
	n := Note{Repo: "o/infra-bootstrap", URL: "https://pr/64", Merged: 100, Release: CheckPassed, ReleaseRun: "https://forgejo/o/infra-bootstrap/actions/runs/489"}
	d := Delivery{Done: true, Targets: []Target{{Repo: "o/infra-bootstrap", Delivered: "applied", DeliveredRun: applyRun,
		Released: true, Followed: true, Deployed: true, Applied: true, Done: true, Steps: []StepDone{{StageRelease, 200, 100}}}}}
	post := d.Post(n, none, time.Unix(400, 0))
	for _, want := range []string{
		"| main CI | infra-bootstrap [applied](" + applyRun + ") |",
		"| main CI infra-bootstrap | the tofu apply in the run on infra-bootstrap's merge commit applied it, as that run's job reported |",
	} {
		if !strings.Contains(post, want) {
			t.Fatalf("%q lacks %q", post, want)
		}
	}

	d.Targets[0].Delivered = "none"
	post = d.Post(n, none, time.Unix(400, 0))
	for _, want := range []string{
		"| main CI | infra-bootstrap [passed](" + applyRun + "), nothing to deliver |",
		"| main CI infra-bootstrap | the runs on infra-bootstrap's merge commit passed and reported nothing in the change to deliver |",
	} {
		if !strings.Contains(post, want) {
			t.Fatalf("%q lacks %q", post, want)
		}
	}
}

// A session that chose to go on after landing is said in the post's table, which Nelson
// reads in its wake; any other post says nothing of it (ATC-295).
func TestThePostSaysTheSessionContinues(t *testing.T) {
	none := func(string, string) int64 { return 0 }
	n := Note{Repo: "o/r", URL: "https://pr/9", Merged: 100}
	d := Delivery{Done: true, Ticket: "https://op/wp/ATC-295", Continues: true}
	if post := d.Post(n, none, time.Unix(400, 0)); !strings.Contains(post, "| continues | session woken once its PRs land; ticket left open |") {
		t.Fatalf("%q doesn't say the session continues", post)
	}
	d.Ticket = ""
	if post := d.Post(n, none, time.Unix(400, 0)); !strings.Contains(post, "| continues | session woken once its PRs land |") {
		t.Fatalf("%q doesn't say the session continues", post)
	}
	d.Continues = false
	if post := d.Post(n, none, time.Unix(400, 0)); strings.Contains(post, "continues") {
		t.Fatalf("%q says a session continues that didn't choose to", post)
	}
}
