package records

import (
	"strings"
)

// A Notice is a problem strip-owner tells a session of, which Nelson reads in the window
// as the system's report, like the delivered post (ATC-155): a bold heading naming what
// happened, then a table of facts, with no prose and no instruction (AGT-31, AGT-32,
// AGT-45). What moves the PR on is a fact, in the waiting for row. What only the session
// needs, such as the command for a rerun or a log, is a Claude row, after the for-claude
// comment, where the window keeps it behind the post Nelson reads (ATC-178). A session
// hears a problem again whenever its text changes, so a notice names nothing that
// changes with time.
//
// The post is in strip-owner's own words, for the person at the screen (SO-12): what
// happened, to what, and what it waits for. Another program's words (an error, a
// server's message, a PC's failure) never go in it: they are Said, in the Claude rows,
// where the session reads them whole and Nelson sees them behind the click. Nor do
// identifiers only programs use (a commit's hash, a session's id, a request's id) or a
// command: those are Claude rows too. Leaks finds what breaks that rule.
type Notice struct {
	head   string
	rows   [][2]string
	claude [][2]string
}

// NewNotice starts a notice headed head about the PR at url, named by its title where
// it has one.
func NewNotice(head, title, url string) *Notice {
	return (&Notice{head: head}).Row("PR", Note{Title: title, URL: url}.Cell())
}

// NoticeHeaded starts a notice headed head with no rows yet, for one about something
// other than a PR (stripstore's approval posts).
func NoticeHeaded(head string) *Notice { return &Notice{head: head} }

// Row adds key's row, unless value is empty. value is markdown; a line break in it
// becomes a space, as a table row is one line.
func (x *Notice) Row(key, value string) *Notice {
	x.rows = addRow(x.rows, key, value)
	return x
}

// Claude adds key's row to the part only Claude needs, unless value is empty: a command
// the session runs or how it works the problem, which isn't a fact Nelson reads
// (ATC-178). value is markdown, as in Row.
func (x *Notice) Claude(key, value string) *Notice {
	x.claude = addRow(x.claude, key, value)
	return x
}

// addRow is rows with key's row added, unless value is empty.
func addRow(rows [][2]string, key, value string) [][2]string {
	if value = strings.TrimSpace(value); value != "" {
		rows = append(rows, [2]string{key, value})
	}
	return rows
}

// Text adds key's row with value as plain text, escaped so nothing in it reads as
// markdown that ends the cell or a link early.
func (x *Notice) Text(key, value string) *Notice {
	return x.Row(key, plain.Replace(value))
}

// Said adds what another program said, source naming it ("Argo CD", "merge-queue",
// "nelsonpc's at-update"), to the part only Claude needs, as plain text: the post says
// in strip-owner's words what happened, and the words it came in are the session's to
// read (SO-12).
func (x *Notice) Said(source, text string) *Notice {
	return x.Claude(source+" said", plain.Replace(text))
}

// ForClaude is the comment line a notice's Claude rows follow. at-claude draws only what
// is above it, the post Nelson reads, and opens the whole message, this part included,
// in the side panel on a click (ATC-178); other renderers hide the comment.
const ForClaude = "<!-- for-claude -->"

// String is the notice as markdown: the heading and its table, then, where it has
// Claude rows, the for-claude comment and their table. A notice with no rows is its
// heading alone, not a heading over an empty table.
func (x *Notice) String() string {
	var b strings.Builder
	b.WriteString("**" + x.head + "**\n")
	if len(x.rows) > 0 {
		b.WriteString("\n")
		table(&b, x.rows)
	}
	if len(x.claude) > 0 {
		b.WriteString("\n" + ForClaude + "\n\n")
		table(&b, x.claude)
	}
	return strings.TrimRight(b.String(), "\n")
}

// WithClaude is a notice's text with rows added to its Claude rows, which come last:
// how a delivery step works, added to whatever notice that step's look made (AHT-221).
// values are plain text.
func WithClaude(text string, rows ...[2]string) string {
	var add [][2]string
	for _, r := range rows {
		add = addRow(add, r[0], plain.Replace(r[1]))
	}
	if len(add) == 0 {
		return text
	}
	var b strings.Builder
	b.WriteString(strings.TrimRight(text, "\n"))
	if strings.Contains(text, ForClaude) {
		b.WriteString("\n")
		for _, r := range add {
			b.WriteString("| " + r[0] + " | " + oneLine(TableCell.Replace(r[1])) + " |\n")
		}
	} else {
		b.WriteString("\n\n" + ForClaude + "\n\n")
		table(&b, add)
	}
	return strings.TrimRight(b.String(), "\n")
}

// table writes rows as a table of keys and values. They have no header, and GFM has no
// table without one, so its header is empty; at-claude draws a table whose header is all
// empty as its rows alone (ATC-159).
func table(b *strings.Builder, rows [][2]string) {
	b.WriteString("| | |\n|---|---|\n")
	for _, r := range rows {
		b.WriteString("| " + r[0] + " | " + oneLine(TableCell.Replace(r[1])) + " |\n")
	}
}

// Link is text linked to url, markdown that shows as the text.
func Link(text, url string) string {
	if url == "" || text == "" {
		if text == "" {
			return url
		}
		return plain.Replace(text)
	}
	return "[" + linkText.Replace(text) + "](" + url + ")"
}

// Code is s as inline code, for a command a session runs.
func Code(s string) string {
	return "`" + strings.ReplaceAll(s, "`", "'") + "`"
}

// Cell is the PR as a post's row names it: its title cut to fit, linked to its page; its
// address alone when it has no title.
func (n Note) Cell() string {
	if n.Title == "" {
		return n.URL
	}
	return "[" + linkText.Replace(cut(n.Title, prTitleWidth)) + "](" + n.URL + ")"
}

// plain escapes what markdown would read as formatting in text that isn't markdown,
// such as an error or a check's name.
var plain = strings.NewReplacer(`\`, `\\`, "`", "\\`", "*", `\*`, "_", `\_`, "[", `\[`, "]", `\]`, "<", `\<`)

// oneLine is s with its line breaks as spaces.
func oneLine(s string) string {
	return strings.Join(strings.Fields(strings.ReplaceAll(s, "\r", "")), " ")
}
