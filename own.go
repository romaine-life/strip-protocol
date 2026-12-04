package records

// OwnRequest names a PR and the session claiming it, as pull-request create --hold does.
type OwnRequest struct {
	Note    Note   `json:"note"`
	Session string `json:"session"`
}

// ContinueRequest is `strip-owner continue <PR>`: the session goes on once the PR Note
// names lands (ATC-295), a PR it handed over and still in flight, so a continue never
// outlives what it was for (SES-465). strip-owner wakes it once every PR it named has
// landed, with their release records together, and leaves their work package open. The
// session chooses it; nobody approves it.
type ContinueRequest struct {
	Note    Note   `json:"note"`
	Session string `json:"session"`
}

// GiveRequest is the owner, From, giving a PR's landing to To, "" to free it.
type GiveRequest struct {
	Note Note   `json:"note"`
	From string `json:"from"`
	To   string `json:"to,omitempty"`
}
