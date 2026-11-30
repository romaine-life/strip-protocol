package records

import (
	"testing"
)

// A notice is the system's report: a heading and a table of facts (AGT-45), with the PR
// named by its title, an empty value left out, and plain text kept from reading as
// markdown or breaking its row.
func TestANoticeIsAHeadingAndATable(t *testing.T) {
	got := NewNotice("Release failed", "Fix [the] box", "https://pr/7").
		Text("commit", "m1").
		Text("empty", "").
		Text("check", "Suite go / check_test (pull_request)").
		Text("error", "first line\nsecond | line").
		Row("run", Link("run 19", "https://run/19")).
		Row("untitled", Link("", "https://pulls/3")).
		Claude("empty", " ").
		String()
	want := "**Release failed**\n\n" +
		"| | |\n|---|---|\n" +
		`| PR | [Fix \[the\] box](https://pr/7) |` + "\n" +
		"| commit | m1 |\n" +
		`| check | Suite go / check\_test (pull\_request) |` + "\n" +
		`| error | first line second \| line |` + "\n" +
		"| run | [run 19](https://run/19) |\n" +
		"| untitled | https://pulls/3 |"
	if got != want {
		t.Fatalf("got\n%s\n\nwant\n%s", got, want)
	}
}

// What only Claude needs follows the post, after the for-claude comment, in a table of
// its own in the order written, so the window shows Nelson the post alone (ATC-178).
func TestANoticesClaudeRowsFollowTheForClaudeComment(t *testing.T) {
	got := NewNotice("Release failed", "Fix the box", "https://pr/7").
		Claude("log", Code("pull-request logs https://run/19")).
		Text("commit", "m1").
		Claude("rerun", Code("strip-owner rerun https://pr/7")+",\nfor a fault | outside it").
		Claude("empty", "").
		Row("waiting for", "a release").
		String()
	want := "**Release failed**\n\n" +
		"| | |\n|---|---|\n" +
		"| PR | [Fix the box](https://pr/7) |\n" +
		"| commit | m1 |\n" +
		"| waiting for | a release |\n" +
		"\n<!-- for-claude -->\n\n" +
		"| | |\n|---|---|\n" +
		"| log | `pull-request logs https://run/19` |\n" +
		"| rerun | `strip-owner rerun https://pr/7`, for a fault \\| outside it |"
	if got != want {
		t.Fatalf("got\n%s\n\nwant\n%s", got, want)
	}
}

// A step's facts join a notice's Claude rows, or start them (AHT-221).
func TestWithClaudeAddsToTheClaudeRows(t *testing.T) {
	plain := NewNotice("Install failed", "", "https://pr/7").Text("step", "installing tool v1").String()
	if got, want := WithClaude(plain, [2]string{"this step", "a *run*"}, [2]string{"then", ""}),
		plain+"\n\n"+ForClaude+"\n\n| | |\n|---|---|\n| this step | a \\*run\\* |"; got != want {
		t.Fatalf("got\n%s\n\nwant\n%s", got, want)
	}
	withRows := NewNotice("Release failed", "", "https://pr/7").Claude("log", "`pull-request logs x`").String()
	if got, want := WithClaude(withRows, [2]string{"this step", "a run"}), withRows+"\n| this step | a run |"; got != want {
		t.Fatalf("got\n%s\n\nwant\n%s", got, want)
	}
	if got := WithClaude(plain); got != plain {
		t.Fatal(got)
	}
}
