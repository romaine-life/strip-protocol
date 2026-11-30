package records

import (
	"encoding/json"
)

// WaitWake waits for session's next wake, "" when a newer hook took over. A strip-owner
// that restarts under the wait is waited on again (dial).
func WaitWake(session string) (string, error) {
	params, err := json.Marshal(session)
	if err != nil {
		return "", err
	}
	resp, conn, err := dial(0, "wake", params, false)
	if err != nil {
		return "", err
	}
	conn.Close()
	var text string
	return text, json.Unmarshal(resp.Result, &text)
}
