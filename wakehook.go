package records

import (
	"encoding/json"
	"errors"
)

// WaitWake waits for session's next wake, "" when a newer hook took over.
func WaitWake(session string) (string, error) {
	params, err := json.Marshal(session)
	if err != nil {
		return "", err
	}
	conn, err := connect()
	if err != nil {
		return "", err
	}
	defer conn.Close()
	if err := json.NewEncoder(conn).Encode(Request{"wake", params}); err != nil {
		return "", err
	}
	var resp Response
	if err := json.NewDecoder(conn).Decode(&resp); err != nil {
		return "", err
	}
	if resp.Error != "" {
		return "", errors.New(resp.Error)
	}
	var text string
	return text, json.Unmarshal(resp.Result, &text)
}
