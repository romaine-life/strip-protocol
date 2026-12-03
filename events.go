package records

// RunEvent is the workflow run a pr-events run message carries (nelsong6/ntfy's pr-events
// template, FORGEJO-56): its API id, its number in the repo (the one its page and its
// jobs' statuses name), the workflow file, the event that started it, and its status.
type RunEvent struct {
	ID       int64  `json:"id"`
	Number   int    `json:"number"`
	Workflow string `json:"workflow"`
	Event    string `json:"event"`
	Status   string `json:"status"`
	URL      string `json:"url"`
}

// JobEvent is the job a pr-events run message carries when a job changed: its API id, the
// attempt, its name, its status (waiting, running, blocked, success, failure, cancelled,
// skipped), the runner labels it runs on, its page, and its outputs.
//
// Outputs are the job-level outputs its attempt set, as Forgejo gives them once the job is
// over: empty before, and for a job that set none. The one the strip reads is `delivered`,
// what the job delivered (SO-4): `applied`, `published <tag>` or `drafted <tag>`, set only
// by a job that succeeded at it.
type JobEvent struct {
	ID      int64             `json:"id"`
	Attempt int               `json:"attempt"`
	Name    string            `json:"name"`
	Status  string            `json:"status"`
	Labels  []string          `json:"labels"`
	URL     string            `json:"url"`
	Outputs map[string]string `json:"outputs"`
}

// Delivered is the job's `delivered` output: what it says it delivered, "" for nothing.
func (j JobEvent) Delivered() string { return j.Outputs["delivered"] }
