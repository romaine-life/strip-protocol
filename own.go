package records

// OwnRequest names a PR and the session claiming it, as pull-request create --hold does.
type OwnRequest struct {
	Note    Note   `json:"note"`
	Session string `json:"session"`
}

// GiveRequest is the owner, From, giving a PR's landing to To, "" to free it.
type GiveRequest struct {
	Note Note   `json:"note"`
	From string `json:"from"`
	To   string `json:"to,omitempty"`
}
