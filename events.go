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
// skipped), the runner labels it runs on, and its page.
type JobEvent struct {
	ID      int64    `json:"id"`
	Attempt int      `json:"attempt"`
	Name    string   `json:"name"`
	Status  string   `json:"status"`
	Labels  []string `json:"labels"`
	URL     string   `json:"url"`
}
