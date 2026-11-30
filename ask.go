package records

// AskRequest is an ask over the wire.
type AskRequest struct {
	Session string `json:"session"`
	Text    string `json:"text"`
}
