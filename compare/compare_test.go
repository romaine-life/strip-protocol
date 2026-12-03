// The Rust crate side by side with the Go package (ATT-100). TestCompare writes cases and
// the Go's answers into $CMP_DIR/cases.json, for the Rust crate's compare test
// (rust/tests/compare.rs) to run through the Rust and compare. Skipped unless CMP_DIR is
// set; README.md says how to run them.
package compare

import (
	"encoding/json"
	"fmt"
	mrand "math/rand/v2"
	"os"
	"path/filepath"
	"sort"
	"strings"
	"testing"
	"time"

	records "forgejo.romaine.life/romaine-life/strip-protocol"
)

type cmpCase struct {
	Op  string          `json:"op"`
	In  json.RawMessage `json:"in"`
	Out []string        `json:"out"`
}

var r = mrand.New(mrand.NewPCG(100, 52))

// Odd pieces a string is made of: markdown, table and link characters, line breaks, spaces
// Go and Rust both trim, non-ASCII and astral characters.
var pieces = []string{"", "a", "Z", "|", "[", "]", "\\", "*", "_", "`", "<", ">", "\n", "\r\n", " ", "  ", "\t",
	"é", "…", "😀", "\u2028", "\u00a0", "/", ":", " / ", ",", "#", "x", "fix the box", "o/r", "v1.2.3"}

func odd() string {
	var b strings.Builder
	for n := r.IntN(5); n > 0; n-- {
		b.WriteString(pieces[r.IntN(len(pieces))])
	}
	return b.String()
}

func pick[T any](xs ...T) T { return xs[r.IntN(len(xs))] }

// outputs are a job's outputs: none, empty, a `delivered` value, or odd keys and values.
func outputs() map[string]string {
	switch r.IntN(4) {
	case 0:
		return nil
	case 1:
		return map[string]string{}
	case 2:
		return map[string]string{"delivered": pick("applied", "published v1.2.3", "drafted v0.1.8", odd())}
	}
	o := map[string]string{}
	for n := r.IntN(4); n > 0; n-- {
		o[odd()] = odd()
	}
	return o
}

func maybe(p int) bool { return r.IntN(100) < p }

func str(p int, real ...string) string {
	switch {
	case !maybe(p):
		return ""
	case len(real) > 0 && maybe(70):
		return pick(real...)
	}
	return odd()
}

var base int64 = 1_780_000_000

func when(p int) int64 {
	if !maybe(p) {
		return 0
	}
	return base + r.Int64N(5*86400) - 86400
}

var states = []string{records.CheckPassed, records.CheckFailed, records.CheckWarning, records.CheckRunning, records.CheckWaiting, records.CheckSkipped, records.CheckNeverRan}
var stages = []string{records.StageRelease, records.StageDownstream, records.StageCluster, records.StageApply, records.StageInstall, records.StageCI, "@x"}

func repo() string {
	return pick("o/r", "o/tool", "o/home", "romaine-life/at-home-tools", "o/infra-bootstrap", "o/"+odd(), odd())
}

func jobURL() string {
	return pick(
		fmt.Sprintf("https://f/o/r/actions/runs/%d/jobs/%d/attempt/1", r.IntN(9), r.IntN(3)),
		fmt.Sprintf("/o/r/actions/runs/%d/jobs/%d", r.IntN(9), r.IntN(3)),
		fmt.Sprintf("/o/r/actions/runs/%d/jobs/%d/", r.IntN(9), r.IntN(3)),
		"https://f/o/r/pulls/3", "", odd(), "/o/r/actions/runs/x/jobs/1", "https://h:x/o/r/actions/runs/1/jobs/1", "/o/r/actions/runs/1/jobs/1%zz")
}

func check() records.Check {
	return records.Check{Name: pick("Suite default / scope", "Suite default / check-"+odd(), "ci / c", odd(), "skip / me"), State: pick(states...),
		Started: when(40), Took: pick[int64](0, 30, 61, 3599, 3600, 7322, -5), Usual: pick[int64](0, 45, 600), URL: jobURL()}
}

func note() records.Note {
	n := records.Note{Host: str(50, "forgejo.romaine.life"), Repo: repo(), Number: pick(0, 1, 42, 1000), Title: str(80, "Fix the box", "A very long title that goes on past sixty characters, which the post cuts…"),
		URL: str(90, "https://forgejo/o/r/pulls/7"), State: pick("open", "merged", "closed", "CI running", "CI failed", odd()), Detail: str(50, "2 check(s) pending · 3 behind", "x · y · z"),
		Updated: when(80), Pane: str(30), Session: str(40), Head: str(50, strings.Repeat("a", 40)), Opened: when(70), Merged: when(50), Usual: pick[int64](0, 900),
		Queue: str(30, "2nd in line, behind #41: its title"), Ahead: str(20), CIStarted: when(60), CIFinished: when(50), Merge: str(40, strings.Repeat("b", 40), "c0ffee"),
		Release: str(60, states...), ReleaseStarted: when(50), Released: when(50), ReleaseRun: str(40, "https://forgejo/o/r/actions/runs/485"),
		UsualCI: pick[int64](0, 120), UsualRelease: pick[int64](0, 300), UsualTotal: pick[int64](0, 500),
		Delivery: str(30, "installing x"), DeliveryStage: str(30, stages...), DeliveryStep: str(40, records.StepInstalling, records.StepTaking), DeliverySubject: str(40, "tool v1"),
		DeliveryUsual: pick[int64](0, 60), DeliveryLate: pick[int64](0, 1800), Problem: str(20), Delivered: maybe(20)}
	for i := r.IntN(14); i > 0; i-- {
		n.Checks = append(n.Checks, check())
	}
	for i := r.IntN(3); i > 0; i-- {
		n.ToCome = append(n.ToCome, records.StepToCome{Step: str(90, "install x", "release r"), Usual: pick[int64](0, 90)})
	}
	return n
}

func target() records.Target {
	t := records.Target{Repo: repo(), Needs: str(50, "forgejo.romaine.life/o/strip-protocol v0.1.5", "github.com/o/lib "+strings.Repeat("a", 40), "m v1"), ModPath: str(20),
		QueueBumps: maybe(40), Tag: str(50, "v1.0.507"), ReleaseURL: str(40, "https://forgejo/o/r/releases/v1"), Since: when(70), Started: when(40), Run: str(20),
		Retried: str(10), Reran: when(10), RerunWhy: str(10), Held: str(20, "Argo CD's infra-bootstrap's 8 apps"), Retook: str(10), Updated: str(10), Unreleased: str(20, "https://forgejo/run/9"),
		Released: maybe(60), Followed: maybe(50), Deployed: maybe(50), Cluster: str(10), Applier: str(30, "homesvc/nas", "avatars/home"), Applied: maybe(50),
		AppliedCommit: str(30, strings.Repeat("d", 40)), Applying: str(10), Tool: str(50, "at-home-tools", "tool"), Delivers: maybe(40), Job: str(30, records.JobDeliver),
		Late: pick[int64](0, 0, 1800), Done: maybe(40)}
	for i := r.IntN(4); i > 0; i-- {
		t.Apps = append(t.Apps, pick("app-a", "app-b", odd()))
	}
	for i := r.IntN(3); i > 0; i-- {
		t.Steps = append(t.Steps, records.StepDone{Stage: pick(stages...), At: when(80), Took: pick[int64](0, 100, 4000)})
	}
	for i := r.IntN(3); i > 0; i-- {
		t.PCs = append(t.PCs, records.PCResult{Name: pick("nelsonpc", "upstairspc", odd()), Version: str(30, "v1"), Failed: str(20, "boom\nsecond line"), Away: maybe(20), Runs: str(20, "v0.9"), At: when(30)})
	}
	return t
}

func delivery() records.Delivery {
	d := records.Delivery{Done: maybe(50), Applied: maybe(20), Ticket: str(40, "https://openproject/wp/ATT-100"), Quiet: maybe(20)}
	for i := r.IntN(4); i > 0; i-- {
		d.Targets = append(d.Targets, target())
	}
	return d
}

func job() records.CIJob {
	return records.CIJob{ID: r.Int64N(8), Repo: pick("o/r", "o/w"), Name: pick("scope", odd()), Status: pick("waiting", "running", "blocked"),
		RunsOn: pick([]string{"ubuntu-latest"}, []string{"windows-latest"}, []string{"nas"}, nil, []string{"cluster", "linux"}, []string{odd()}), URL: jobURL(), Seen: when(70)}
}

func runner() records.CIRunner {
	return records.CIRunner{Name: pick("cluster", "upstairspc", odd()), Status: pick("idle", "active", "offline"),
		Labels: pick([]string{"cluster", "linux", "ubuntu-latest"}, []string{"windows-latest"}, nil), OfflineSince: when(30)}
}

func queued() records.QueuedPR {
	return records.QueuedPR{Repo: pick("o/r", "o/w"), Number: r.IntN(5), Title: str(50), URL: pick("u1", "u2", "u3"), Since: when(60)}
}

func ciload() records.CILoad {
	l := records.CILoad{Observed: when(90), Failed: when(10), Error: str(10), RunnersRead: when(60)}
	for i := r.IntN(8); i > 0; i-- {
		l.Jobs = append(l.Jobs, job())
	}
	for i := r.IntN(4); i > 0; i-- {
		l.Queue = append(l.Queue, queued())
	}
	for i := r.IntN(3); i > 0; i-- {
		l.Runners = append(l.Runners, runner())
	}
	return l
}

func usual(repo, stage string) int64 { return int64((len(repo)*31+len(stage)*17)%5) * 45 }

func js(v any) string {
	b, err := json.Marshal(v)
	if err != nil {
		return "error: " + err.Error()
	}
	return string(b)
}

func errText(err error) string {
	if err == nil {
		return ""
	}
	return err.Error()
}

func TestCompare(t *testing.T) {
	dir := os.Getenv("CMP_DIR")
	if dir == "" {
		t.Skip("CMP_DIR names where the cases go")
	}
	var cases []cmpCase
	add := func(op string, in any, out ...string) {
		b, err := json.Marshal(in)
		if err != nil {
			t.Fatal(err)
		}
		cases = append(cases, cmpCase{op, b, out})
	}
	now := func(at int64) time.Time { return time.Unix(at, 0) }
	b2s := func(b bool) string { return fmt.Sprint(b) }

	for range 3000 {
		n := note()
		s, d, settled := records.CIState(n)
		add("note", n, n.Key(), b2s(n.Commit()), n.Ref(), b2s(n.Done()), b2s(n.Releasing()), b2s(n.Running()), n.Phase(), n.Cell(),
			records.HoldHeading(n), records.PRLink(n), records.HeadTitle(n), records.RemoteHolding(n), s, d, b2s(settled), js(records.Finished(n)), js(n))
	}
	for range 3000 {
		tg := target()
		doing, stage := tg.Step()
		add("target", tg, doing, stage, tg.Does(), tg.Ahead(), js(tg.Facts()), js(tg))
	}
	type deliveryIn struct {
		N   records.Note     `json:"n"`
		D   records.Delivery `json:"d"`
		Now int64            `json:"now"`
	}
	for range 3000 {
		in := deliveryIn{note(), delivery(), base + r.Int64N(3*86400)}
		step, subject, took, late := in.D.Now(usual)
		add("delivery", in, in.D.Doing(usual), in.D.Stage(), step, subject, fmt.Sprint(took), fmt.Sprint(late),
			in.D.Post(in.N, usual, now(in.Now)), js(in.D.Carried(in.N)), b2s(in.D.Open()), js(in.D))
	}
	type holdIn struct {
		N     records.Note     `json:"n"`
		D     records.Delivery `json:"d"`
		CI    *records.CILoad  `json:"ci"`
		Hide  bool             `json:"hide"`
		Now   int64            `json:"now"`
		Last  records.Note     `json:"last"`
		LastD records.Delivery `json:"lastD"`
	}
	for range 3000 {
		in := holdIn{N: note(), D: delivery(), Hide: maybe(30), Now: base + r.Int64N(3*86400), Last: note(), LastD: delivery()}
		if maybe(50) {
			l := ciload()
			in.CI = &l
		}
		var hide func(records.Check) bool
		if in.Hide {
			hide = func(c records.Check) bool { return strings.Contains(c.Name, "skip") }
		}
		add("hold", in, records.HeadedHoldPost(records.HoldHeading(in.N), in.N, in.D, in.CI, usual, hide, now(in.Now)),
			js(records.StepsToCome(in.N, in.D, in.Last, in.LastD, usual)))
	}
	type loadIn struct {
		L       records.CILoad     `json:"l"`
		Checks  []records.Check    `json:"checks"`
		Now     int64              `json:"now"`
		Jobs    []records.CIJob    `json:"jobs"`
		Queue   []records.QueuedPR `json:"queue"`
		Job     records.JobEvent   `json:"job"`
		Repo    string             `json:"repo"`
		Run     int                `json:"run"`
		Q       records.QueuedPR   `json:"q"`
		Runners []records.CIRunner `json:"runners"`
		Labels  []string           `json:"labels"`
		RunsOn  []string           `json:"runsOn"`
	}
	for range 3000 {
		in := loadIn{L: ciload(), Now: base + r.Int64N(86400), Repo: pick("o/r", "o/w"), Run: r.IntN(9), Q: queued()}
		for i := r.IntN(3); i > 0; i-- {
			in.Checks = append(in.Checks, check())
		}
		for i := r.IntN(4); i > 0; i-- {
			in.Jobs = append(in.Jobs, job())
		}
		for i := r.IntN(3); i > 0; i-- {
			in.Queue = append(in.Queue, queued())
		}
		for i := r.IntN(3); i > 0; i-- {
			in.Runners = append(in.Runners, runner())
		}
		in.Job = records.JobEvent{ID: r.Int64N(8), Attempt: 1, Name: "scope", Status: pick("waiting", "running", "success", "failure", "cancelled", "skipped", "blocked", odd()),
			Labels: pick([]string{"ubuntu-latest"}, nil, []string{}), URL: jobURL(), Outputs: outputs()}
		in.Labels = pick([]string{"ubuntu-latest"}, []string{"Windows-2022"}, []string{"NAS"}, nil, []string{odd(), odd()})
		in.RunsOn = pick([]string{"ubuntu-latest"}, []string{"linux", "cluster"}, nil)
		place, ok := in.L.Place(in.Checks)
		running, waiting := in.L.Count()
		known := in.L.Known()
		keys := make([]string, 0, len(known))
		for k := range known {
			keys = append(keys, fmt.Sprintf("%s=%d", k, known[k]))
		}
		sort.Strings(keys)
		var runs []string
		for _, j := range in.L.Jobs {
			runs = append(runs, fmt.Sprint(j.Run()))
		}
		add("ciload", in, js(place), b2s(ok), fmt.Sprint(in.L.Stalled()), fmt.Sprint(running, waiting), fmt.Sprint(in.L.OldestWait()), b2s(in.L.Busy()),
			js(in.L.Next(in.Now, in.Jobs, in.Queue)), strings.Join(keys, ","), js(in.L.WithJob(in.Repo, in.Job, in.Now)), js(in.L.WithoutRun(in.Repo, in.Run)),
			js(in.L.WithQueued(in.Q)), js(in.L.WithoutQueued(in.Q.URL)), js(in.L.WithRunners(in.Now, in.Runners)), strings.Join(runs, ","),
			records.PlatformOf(in.Labels), b2s(records.Takes(in.Labels, in.RunsOn)))
	}
	type applyIn struct {
		N  records.Note     `json:"n"`
		J  records.JobEvent `json:"j"`
		At int64            `json:"at"`
	}
	for range 3000 {
		n := note()
		j := records.JobEvent{ID: 1, Status: pick("waiting", "blocked", "running", "success", "failure", "cancelled", "skipped", odd()), URL: jobURL()}
		if len(n.Checks) > 0 && maybe(70) {
			j.URL = n.Checks[r.IntN(len(n.Checks))].URL
		}
		in := applyIn{n, j, when(90)}
		got, ok := records.ApplyJob(in.N, in.J, in.At)
		add("apply", in, js(got), b2s(ok), records.JobPath(in.J.URL))
	}
	type noticeIn struct {
		Head, Title, URL string
		Headed           bool
		Ops              [][3]string
		With             [][2]string
	}
	for range 3000 {
		in := noticeIn{Head: str(90, "Release failed"), Title: str(60, "Fix [the] box"), URL: str(80, "https://pr/7")}
		for i := r.IntN(6); i > 0; i-- {
			in.Ops = append(in.Ops, [3]string{pick("row", "text", "claude", "link", "code"), str(90, "commit", "run"), odd()})
		}
		for i := r.IntN(3); i > 0; i-- {
			in.With = append(in.With, [2]string{str(90, "this step"), odd()})
		}
		in.Headed = maybe(20)
		x := records.NewNotice(in.Head, in.Title, in.URL)
		if in.Headed {
			x = records.NoticeHeaded(in.Head)
		}
		for _, op := range in.Ops {
			switch op[0] {
			case "row":
				x.Row(op[1], op[2])
			case "text":
				x.Text(op[1], op[2])
			case "claude":
				x.Claude(op[1], op[2])
			case "link":
				x.Row(op[1], records.Link(op[2], in.URL))
			case "code":
				x.Claude(op[1], records.Code(op[2]))
			}
		}
		text := x.String()
		add("notice", in, text, records.WithClaude(text, in.With...))
	}
	for _, s := range []int64{0, 1, 59, 60, 89, 90, 149, 150, 3599, 3600, 3629, 3630, 86399, 86400, 359999, -1, -59, -60, -61, -3600, 9223372036, 9223372037, -9223372037, 1<<62 - 1} {
		add("took", s, records.Took(s))
	}
	for range 2000 {
		s := r.Int64N(400000) - 1000
		add("took", s, records.Took(s))
	}
	for range 3000 {
		at, nw := when(100), when(100)
		if maybe(20) {
			at = r.Int64N(4_000_000_000)
		}
		add("clock", [2]int64{at, nw}, records.ClockAt(at, now(nw)))
	}
	for range 3000 {
		a := records.ApprovalRequest{Session: str(80, "s"), Kind: str(90, records.ApprovalKinds...), Reason: pick("why", " ", "", strings.Repeat("x", 500), strings.Repeat("é", 251), odd()),
			Minutes: pick(0, 15, 30, 480, 481, -1)}
		add("approval", a, errText(a.Check()))
	}
	// Records written by odd or older programs: each read as Go reads it, then written again.
	docs := []string{`{"repo":"o/r","number":"7"}`, `{"Repo":"o/r","NUMBER":7,"checks":null}`, `{"checks":[{"name":1}]}`, `{"number":1e2}`, `{"number":-0}`,
		`{"title":"a\ud800b"}`, `{"repo":"o/tool","needs":"m v1","since":1}`, `{"onNAS":true,"nasCommit":"abc","homeSync":true}`, `{"targets":[{"steps":[{"at":"x"}]}]}`,
		`{"jobs":[{"id":1.5}]}`, `null`, `[]`, `{"repo":"a","repo":"b"}`, `{"state":"merged"} x`, `{"toCome":[{"step":"s","usual":1}]}`}
	for range 300 {
		b, _ := json.Marshal(note())
		docs = append(docs, string(b))
	}
	for _, doc := range docs {
		var n records.Note
		e1 := json.Unmarshal([]byte(doc), &n)
		var tg records.Target
		e2 := json.Unmarshal([]byte(doc), &tg)
		var d records.Delivery
		e3 := json.Unmarshal([]byte(doc), &d)
		var l records.CILoad
		e4 := json.Unmarshal([]byte(doc), &l)
		var c records.Conversation
		e5 := json.Unmarshal([]byte(doc), &c)
		add("decode", doc, errText(e1), js(n), errText(e2), js(tg), errText(e3), js(d), errText(e4), js(l), errText(e5), js(c))
	}
	// A job event as pr-events carries it, its outputs above all (SO-4).
	jobDocs := []string{`{"outputs":null}`, `{"outputs":{}}`, `{"outputs":{"delivered":"applied"}}`, `{"outputs":{"a":1}}`,
		`{"outputs":[]}`, `{"outputs":"x"}`, `{"outputs":{"a":"1","a":"2"}}`, `{"Outputs":{"delivered":"published v1"}}`,
		`{"outputs":{"delivered":null}}`, `{"outputs":{"":"","é":" "}}`, `{"id":1,"labels":null,"outputs":{"delivered":"drafted v2"}}`}
	for range 300 {
		b, _ := json.Marshal(records.JobEvent{ID: r.Int64N(1 << 40), Attempt: r.IntN(4), Name: odd(), Status: str(90, "success", "failure"),
			Labels: pick([]string{"linux"}, nil), URL: jobURL(), Outputs: outputs()})
		jobDocs = append(jobDocs, string(b))
	}
	for _, doc := range jobDocs {
		var j records.JobEvent
		err := json.Unmarshal([]byte(doc), &j)
		add("job", doc, errText(err), js(j), j.Delivered())
	}
	convs := []records.Conversation{{}, {Version: 3, State: []byte{}, PRs: []records.Note{}}, {Version: 9, State: []byte("{\"x\":1}\x00\xff"), PRs: []records.Note{note()}, History: []records.Note{note(), note()}}}
	for _, c := range convs {
		add("conversation", c, js(c), js(records.SaveRequest{ID: "c1", Version: c.Version, State: c.State}), js(records.WaitRequest{Repo: "o/r", Seq: 1 << 63, Seconds: 60}),
			js(records.Mark{Seq: 7, Listening: true}), js(records.ConversationRef{ID: "i", Session: "s"}))
	}
	// Paths as filepath builds them.
	parts := []string{"", "a", "..", ".", "C:", "C:\\", "\\\\host\\share", "/", "\\", "a:b", "b/../c", "x.exe", "dir\\", "??", ".local", "C:/Users/N/", "é"}
	for range 3000 {
		var elems []string
		for i := r.IntN(4); i > 0; i-- {
			elems = append(elems, pick(parts...)+pick(parts...))
		}
		first := ""
		if len(elems) > 0 {
			first = elems[0]
		}
		add("path", elems, filepath.Join(elems...), filepath.Clean(first), filepath.Ext(first), b2s(filepath.IsAbs(first)), filepath.Dir(first))
	}
	b, err := json.Marshal(cases)
	if err != nil {
		t.Fatal(err)
	}
	if err := os.WriteFile(filepath.Join(dir, "cases.json"), b, 0o600); err != nil {
		t.Fatal(err)
	}
	t.Logf("%d cases written", len(cases))
}
