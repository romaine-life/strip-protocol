//! A Notice is a problem strip-owner tells a session of, which Nelson reads in the window as
//! the system's report (ATC-155): a bold heading, then a table of facts, with no prose and
//! no instruction; what only the session needs follows the for-claude comment (ATC-178).
//! The post is in strip-owner's own words (SO-12): another program's words are said in the
//! Claude rows, as are identifiers only programs use and commands.

use crate::gostr::{link_text, one_line, plain, table_cell};
use crate::note::Note;

/// A notice being built: its heading, its rows, and its rows for Claude.
#[derive(Clone, Debug, Default)]
pub struct Notice {
    head: String,
    rows: Vec<[String; 2]>,
    claude: Vec<[String; 2]>,
}

/// A notice headed head about the PR at url, named by its title where it has one.
pub fn new_notice(head: &str, title: &str, url: &str) -> Notice {
    let n = Note {
        title: title.to_string(),
        url: url.to_string(),
        ..Note::default()
    };
    Notice::headed(head).row("PR", &n.cell())
}

impl Notice {
    /// A notice headed head with no rows yet, for one about something other than a PR.
    pub fn headed(head: &str) -> Notice {
        Notice {
            head: head.to_string(),
            ..Notice::default()
        }
    }

    /// Adds key's row, unless value is empty. value is markdown; a line break in it becomes
    /// a space, as a table row is one line.
    pub fn row(mut self, key: &str, value: &str) -> Notice {
        add_row(&mut self.rows, key, value);
        self
    }

    /// Adds key's row to the part only Claude needs, unless value is empty.
    pub fn claude(mut self, key: &str, value: &str) -> Notice {
        add_row(&mut self.claude, key, value);
        self
    }

    /// Adds key's row with value as plain text, escaped so nothing in it reads as markdown.
    pub fn text(self, key: &str, value: &str) -> Notice {
        self.row(key, &plain(value))
    }

    /// Adds what another program said, source naming it, to the part only Claude needs, as
    /// plain text: the post says in strip-owner's own words what happened (SO-12).
    pub fn said(self, source: &str, text: &str) -> Notice {
        self.claude(&format!("{source} said"), &plain(text))
    }
}

/// rows with key's row added, unless value is empty: Go's addRow.
pub(crate) fn add_row(rows: &mut Vec<[String; 2]>, key: &str, value: &str) {
    let value = value.trim();
    if !value.is_empty() {
        rows.push([key.to_string(), value.to_string()]);
    }
}

/// The comment line a notice's Claude rows follow.
pub const FOR_CLAUDE: &str = "<!-- for-claude -->";

impl std::fmt::Display for Notice {
    /// The notice as markdown: the heading and its table, then, where it has Claude rows,
    /// the for-claude comment and their table. A notice with no rows is its heading alone,
    /// not a heading over an empty table.
    fn fmt(&self, f: &mut std::fmt::Formatter<'_>) -> std::fmt::Result {
        let mut b = String::new();
        b.push_str(&format!("**{}**\n", self.head));
        if !self.rows.is_empty() {
            b.push('\n');
            table(&mut b, &self.rows);
        }
        if !self.claude.is_empty() {
            b.push_str(&format!("\n{FOR_CLAUDE}\n\n"));
            table(&mut b, &self.claude);
        }
        f.write_str(b.trim_end_matches('\n'))
    }
}

/// A notice's text with rows added to its Claude rows, which come last. values are plain
/// text.
pub fn with_claude(text: &str, rows: &[[&str; 2]]) -> String {
    let mut add: Vec<[String; 2]> = Vec::new();
    for r in rows {
        add_row(&mut add, r[0], &plain(r[1]));
    }
    if add.is_empty() {
        return text.to_string();
    }
    let mut b = String::new();
    b.push_str(text.trim_end_matches('\n'));
    if text.contains(FOR_CLAUDE) {
        b.push('\n');
        for r in &add {
            b.push_str(&format!(
                "| {} | {} |\n",
                r[0],
                one_line(&table_cell(&r[1]))
            ));
        }
    } else {
        b.push_str(&format!("\n\n{FOR_CLAUDE}\n\n"));
        table(&mut b, &add);
    }
    b.trim_end_matches('\n').to_string()
}

/// Writes rows as a table of keys and values, its header empty (ATC-159).
pub(crate) fn table(b: &mut String, rows: &[[String; 2]]) {
    b.push_str("| | |\n|---|---|\n");
    for r in rows {
        b.push_str(&format!(
            "| {} | {} |\n",
            r[0],
            one_line(&table_cell(&r[1]))
        ));
    }
}

/// text linked to url, markdown that shows as the text.
pub fn link(text: &str, url: &str) -> String {
    if url.is_empty() || text.is_empty() {
        if text.is_empty() {
            return url.to_string();
        }
        return plain(text);
    }
    format!("[{}]({url})", link_text(text))
}

/// s as inline code, for a command a session runs.
pub fn code(s: &str) -> String {
    format!("`{}`", s.replace('`', "'"))
}

#[cfg(test)]
mod tests {
    use super::*;

    // A notice is the system's report: a heading and a table of facts (AGT-45), with the
    // PR named by its title, an empty value left out, and plain text kept from reading as
    // markdown or breaking its row.
    #[test]
    fn a_notice_is_a_heading_and_a_table() {
        let got = new_notice("Release failed", "Fix [the] box", "https://pr/7")
            .text("commit", "m1")
            .text("empty", "")
            .text("check", "Suite go / check_test (pull_request)")
            .text("error", "first line\nsecond | line")
            .row("run", &link("run 19", "https://run/19"))
            .row("untitled", &link("", "https://pulls/3"))
            .claude("empty", " ")
            .to_string();
        let want = "**Release failed**\n\n".to_string()
            + "| | |\n|---|---|\n"
            + r"| PR | [Fix \[the\] box](https://pr/7) |"
            + "\n"
            + "| commit | m1 |\n"
            + r"| check | Suite go / check\_test (pull\_request) |"
            + "\n"
            + r"| error | first line second \| line |"
            + "\n"
            + "| run | [run 19](https://run/19) |\n"
            + "| untitled | https://pulls/3 |";
        assert_eq!(got, want);
    }

    // What only Claude needs follows the post, after the for-claude comment (ATC-178).
    #[test]
    fn a_notices_claude_rows_follow_the_for_claude_comment() {
        let got = new_notice("Release failed", "Fix the box", "https://pr/7")
            .claude("log", &code("pull-request logs https://run/19"))
            .text("commit", "m1")
            .claude(
                "rerun",
                &(code("strip-owner rerun https://pr/7") + ",\nfor a fault | outside it"),
            )
            .claude("empty", "")
            .row("waiting for", "a release")
            .to_string();
        let want = "**Release failed**\n\n".to_string()
            + "| | |\n|---|---|\n"
            + "| PR | [Fix the box](https://pr/7) |\n"
            + "| commit | m1 |\n"
            + "| waiting for | a release |\n"
            + "\n<!-- for-claude -->\n\n"
            + "| | |\n|---|---|\n"
            + "| log | `pull-request logs https://run/19` |\n"
            + "| rerun | `strip-owner rerun https://pr/7`, for a fault \\| outside it |";
        assert_eq!(got, want);
    }

    // A step's facts join a notice's Claude rows, or start them (AHT-221).
    #[test]
    fn with_claude_adds_to_the_claude_rows() {
        let plain = new_notice("Install failed", "", "https://pr/7")
            .text("step", "installing tool v1")
            .to_string();
        assert_eq!(
            with_claude(&plain, &[["this step", "a *run*"], ["then", ""]]),
            plain.clone()
                + "\n\n"
                + FOR_CLAUDE
                + "\n\n| | |\n|---|---|\n| this step | a \\*run\\* |"
        );
        let with_rows = new_notice("Release failed", "", "https://pr/7")
            .claude("log", "`pull-request logs x`")
            .to_string();
        assert_eq!(
            with_claude(&with_rows, &[["this step", "a run"]]),
            with_rows.clone() + "\n| this step | a run |"
        );
        assert_eq!(with_claude(&plain, &[]), plain);
    }
}
