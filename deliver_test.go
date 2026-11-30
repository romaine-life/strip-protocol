package records

import (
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
