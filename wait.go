package records

import (
	"fmt"
	"path"
)

// RemoteWaitRequest names a PR and the session that waits on it from outside.
type RemoteWaitRequest struct {
	Note    Note   `json:"note"`
	Session string `json:"session"`
}

// headTitle is the PR as a notice's heading names it: its title cut to fit, as plain
// text, or its repo and number.
func HeadTitle(n Note) string {
	if n.Title == "" {
		return plain.Replace(path.Base(n.Repo) + " #" + fmt.Sprint(n.Number))
	}
	return plain.Replace(cut(n.Title, prTitleWidth))
}
