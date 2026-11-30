package records

import (
	"encoding/json"
)

// AccountReading is one reading over the wire: who it is of, when it was read (Unix
// seconds) and what Claude answered.
type AccountReading struct {
	Provider string          `json:"provider"`
	Observed int64           `json:"observed"`
	Reading  json.RawMessage `json:"reading"`
}
