package records

import (
	"regexp"
	"strings"
)

// Leaks is what a message's post, the part above its for-claude line that Nelson reads,
// holds that was written for programs rather than for him (SO-12): another program's
// error passed through, a commit's hash, a session's or request's id, an email address,
// a tmux id, JSON, or a command or other code span. Link targets and the comments
// at-claude reads as marks aren't read, so a link to a commit or a run is fine; its
// text isn't. Each is returned as found, none nil. strip-owner's libraries run every
// post they word through it in their tests.
func Leaks(text string) []string {
	post, _, _ := strings.Cut(text, ForClaude)
	post = markComment.ReplaceAllString(post, "")
	post = linkTarget.ReplaceAllString(post, "]")
	post = bareURL.ReplaceAllString(post, "")
	var found []string
	for _, l := range leakPatterns {
		for _, m := range l.re.FindAllString(post, -1) {
			if l.keep == nil || l.keep(m) {
				found = append(found, strings.TrimSpace(m))
			}
		}
	}
	return found
}

var (
	markComment = regexp.MustCompile(`<!--.*?-->`)
	linkTarget  = regexp.MustCompile(`\]\([^)]*\)`)
	bareURL     = regexp.MustCompile(`https?://\S+`)
)

// leakPattern is one kind of text written for programs: what finds it, and, where the
// pattern alone would find words too, what tells it apart.
type leakPattern struct {
	re   *regexp.Regexp
	keep func(string) bool
}

// mixed says s has a digit and a letter: a hash or an id, not a word or a number.
func mixed(s string) bool {
	return strings.ContainsAny(s, "0123456789") && strings.ContainsFunc(s, func(r rune) bool {
		return r >= 'a' && r <= 'z' || r >= 'A' && r <= 'Z'
	})
}

var leakPatterns = []leakPattern{
	// A commit's hash, short or whole.
	{regexp.MustCompile(`\b[0-9a-f]{7,40}\b`), mixed},
	// A session's id.
	{regexp.MustCompile(`\b[0-9a-fA-F]{8}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{12}\b`), nil},
	// A request's id, as auth makes them ("bg_oUSwlTHg_8xnEpqE"). Markdown escapes the
	// underscore in a name written as plain text ("check\_test"), so no name reads as one.
	{regexp.MustCompile(`\b[a-z]{2,4}_[A-Za-z0-9_-]{8,}`), mixed},
	// An identity: an email address, as a subject claim or a sign-in names someone.
	{regexp.MustCompile(`[A-Za-z0-9._%+-]+@[A-Za-z0-9.-]+\.[A-Za-z]{2,}`), nil},
	// A tmux pane or window id.
	{regexp.MustCompile(`(?:^|[\s(])[%@][0-9]+\b`), nil},
	// A code span: a command, a flag or a slug. One escaped as plain text ("\`") isn't one.
	{regexp.MustCompile("(?:^|[^\\\\])`[^`]*`"), nil},
	// JSON.
	{regexp.MustCompile(`\{"`), nil},
	// An error another program passed through, in the words Go's libraries and HTTP
	// clients write.
	{regexp.MustCompile(`(?i)exit status [0-9]+|dial tcp|connection refused|connection reset|no such host|i/o timeout|context deadline exceeded|unexpected EOF|cannot unmarshal|invalid character|json: |HTTP [45][0-9][0-9]|status code [0-9]+|panic: |goroutine [0-9]+|%!`), nil},
}
