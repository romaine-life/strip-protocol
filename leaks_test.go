package records

import (
	"slices"
	"strings"
	"testing"
	"time"
)

// Leaks finds each kind of text written for programs in a post, among the words of one
// (SO-12): Nelson saw "Approved break-glass bg_oUSwlTHg_8xnEpqE as nelson@romaine.life".
func TestLeaksFindsTextWrittenForPrograms(t *testing.T) {
	for _, c := range []struct{ post, leak string }{
		{"Approved break-glass bg_oUSwlTHg_8xnEpqE, until 4:46 PM", "bg_oUSwlTHg_8xnEpqE"},
		{"| by | nelson@romaine.life |", "nelson@romaine.life"},
		{"| commit | 4f2a9c1 |", "4f2a9c1"},
		{"| owner | session 29032f32-f654-425f-9a6f-22b8a0c511e5 |", "29032f32-f654-425f-9a6f-22b8a0c511e5"},
		{"| Forgejo | Post \"https://f/api\": dial tcp 10.0.0.5:443: connection refused |", "dial tcp"},
		{"| why | exit status 1 |", "exit status 1"},
		{"| Forgejo | json: cannot unmarshal string into Go value |", "cannot unmarshal"},
		{"| auth | romaine-auth: auth refused (HTTP 404, not\\_found) |", "HTTP 404"},
		{"| waiting for | `pull-request ready` after a fix |", "`pull-request ready`"},
		{"| pane | %25 in @61 |", "%25"},
		{"| request | {\"id\":\"x\"} |", "{\""},
	} {
		if got := Leaks(c.post); !slices.Contains(got, c.leak) {
			t.Errorf("Leaks(%q) = %q, lacking %q", c.post, got, c.leak)
		}
	}
}

// A post in its own words has none: link targets, the marks at-claude reads, names
// written as plain text, numbers, and everything after the for-claude line aren't read.
func TestLeaksPassesAPostInItsOwnWords(t *testing.T) {
	post := NewNotice("Release failed", "Fix the box", "https://forgejo/o/r/pulls/7").
		Row("release", "r [v1.2.3](https://forgejo/o/r/releases/tag/v1.2.3)").
		Row("applied", "[applied](https://forgejo/o/r/commit/4f2a9c1e0b7d)").
		Text("failed", "Suite go / check_test (pull_request)").
		Row("run", Link("run 1234567", "https://forgejo/o/r/actions/runs/1234567")).
		Row("waiting for", "a release holding the change").
		Said("Forgejo", "dial tcp: connection refused").
		Claude("commit", "4f2a9c1").
		Claude("rerun", Code("strip-owner rerun https://forgejo/o/r/pulls/7")).
		String() + "\n\n<!-- side-by-side -->\n\n| step | at |\n|---|---|\n| merged | 4:46 PM <!-- since 1780000000 --> |"
	if leaks := Leaks(post); leaks != nil {
		t.Fatalf("Leaks found %q in %q", leaks, post)
	}
}

// What another program said goes in the Claude rows, named for who said it, as plain
// text: the post never holds it (SO-12).
func TestSaidIsClaudes(t *testing.T) {
	got := NewNotice("Cluster unhealthy", "Fix the box", "https://pr/7").
		Row("app", "box").
		Said("Argo CD", "Deployment *box* exceeded its progress deadline").
		String()
	post, claude, ok := strings.Cut(got, ForClaude)
	if !ok || strings.Contains(post, "deadline") {
		t.Fatalf("Argo CD's words in the post: %q", got)
	}
	if want := `| Argo CD said | Deployment \*box\* exceeded its progress deadline |`; !strings.Contains(claude, want) {
		t.Fatalf("%q lacks %q", claude, want)
	}
}

// The delivered post says a PC failed and leaves why to its Claude rows, as at-update
// said it, and names an applied commit by what it did, linked, not by its hash (SO-12).
func TestTheDeliveredPostSaysWhatHappenedInItsOwnWords(t *testing.T) {
	none := func(string, string) int64 { return 0 }
	n := Note{Repo: "o/tool", Host: "forgejo.example", URL: "https://pr/9", Title: "Make it", Merged: 100}
	d := Delivery{Done: true, Targets: []Target{
		{Repo: "o/tool", Tag: "v1.0.2", ReleaseURL: "https://rel", Tool: "tool", Released: true, Done: true,
			PCs:   []PCResult{{Name: "nelsonpc", Version: "v1.0.2"}, {Name: "upstairspc", Failed: "Copy-Item: access denied: C:\\Program Files\\tool.exe (exit status 1)\nmore"}},
			Steps: []StepDone{{StageRelease, 200, 100}}},
		{Repo: "o/nas-backup", Applier: "homesvc/nas", AppliedCommit: "4f2a9c1e0b7d55aa", Released: true, Deployed: true, Applied: true, Done: true,
			Steps: []StepDone{{StageApply, 300, 0}}},
	}}
	post := d.Post(n, none, time.Unix(400, 0))
	for _, want := range []string{
		"| upstairspc | tool: failed |",
		"| homesvc/nas | nas-backup [applied](https://forgejo.example/o/nas-backup/commit/4f2a9c1e0b7d55aa) |",
		`| upstairspc failed | Copy-Item: access denied: C:\\Program Files\\tool.exe (exit status 1) |`,
	} {
		if !strings.Contains(post, want) {
			t.Fatalf("%q lacks %q", post, want)
		}
	}
	if leaks := Leaks(post); leaks != nil {
		t.Fatalf("the post holds %q: %q", leaks, post)
	}
	if got := d.Carried(n); slices.ContainsFunc(got, func(r [2]string) bool { return strings.Contains(r[1], "access denied") }) {
		t.Fatalf("a PC's failure in the rows a remote wait shows: %q", got)
	}
}

// A notice with no rows is its heading alone, its Claude rows after the for-claude line.
func TestANoticeWithNoRowsIsItsHeading(t *testing.T) {
	if got := NoticeHeaded("Break-glass denied").String(); got != "**Break-glass denied**" {
		t.Fatalf("%q", got)
	}
	got := NoticeHeaded("Break-glass denied").Claude("again", "no").String()
	if want := "**Break-glass denied**\n\n" + ForClaude + "\n\n| | |\n|---|---|\n| again | no |"; got != want {
		t.Fatalf("%q, want %q", got, want)
	}
}
