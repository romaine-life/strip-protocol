//! Applying a job's event to the PR whose head it ran on (AGT-44), and the state an open
//! PR's checks give it.

use crate::events::JobEvent;
use crate::note::{
    CHECK_FAILED, CHECK_NEVER_RAN, CHECK_PASSED, CHECK_RUNNING, CHECK_SKIPPED, CHECK_WAITING, Note,
};

/// A job page's path with no host or attempt, which names one job of one run, or "" for
/// what isn't a job's page: Go's regexp
/// `^(/[^/]+/[^/]+/actions/runs/\d+/jobs/\d+)(?:/attempt/\d+)?/?$` over the URL's path.
pub fn job_path(page: &str) -> String {
    let path = match crate::gourl::path(page) {
        Some(p) => p,
        None => page.to_string(),
    };
    match_job_page(&path).unwrap_or_default()
}

fn digits(s: &str) -> bool {
    !s.is_empty() && s.bytes().all(|b| b.is_ascii_digit())
}

fn match_job_page(p: &str) -> Option<String> {
    let rest = p.strip_prefix('/')?;
    let parts: Vec<&str> = rest.split('/').collect();
    if parts.len() < 7 {
        return None;
    }
    let ok = !parts[0].is_empty()
        && !parts[1].is_empty()
        && parts[2] == "actions"
        && parts[3] == "runs"
        && digits(parts[4])
        && parts[5] == "jobs"
        && digits(parts[6]);
    if !ok {
        return None;
    }
    let tail = &parts[7..];
    let tail_ok = match tail {
        [] | [""] => true,
        ["attempt", n] | ["attempt", n, ""] => digits(n),
        _ => false,
    };
    if !tail_ok {
        return None;
    }
    Some(format!("/{}", parts[..7].join("/")))
}

/// n with the job's event, sent at at, applied to the check row of the same job page, and
/// whether one matched.
pub fn apply_job(n: &Note, j: &JobEvent, at: i64) -> (Note, bool) {
    let path = job_path(&j.url);
    if path.is_empty() {
        return (n.clone(), false);
    }
    let mut checks = n.checks.clone();
    for c in checks.iter_mut() {
        if job_path(&c.url) != path {
            continue;
        }
        match j.status.as_str() {
            "waiting" | "blocked" => {
                c.state = CHECK_WAITING.into();
                c.started = 0;
                c.took = 0;
            }
            "running" => {
                if c.state != CHECK_RUNNING || c.started == 0 {
                    c.state = CHECK_RUNNING.into();
                    c.started = at;
                    c.took = 0;
                }
            }
            "success" | "failure" | "cancelled" => {
                c.state = if j.status == "success" {
                    CHECK_PASSED
                } else if j.status == "cancelled" && c.started == 0 {
                    CHECK_NEVER_RAN
                } else {
                    CHECK_FAILED
                }
                .into();
                if c.started > 0 && at >= c.started {
                    c.took = at - c.started;
                }
                c.started = 0;
            }
            "skipped" => {
                c.state = CHECK_SKIPPED.into();
                c.started = 0;
                c.took = 0;
            }
            _ => return (n.clone(), false),
        }
        let mut out = n.clone();
        out.checks = checks;
        return (out, true);
    }
    (n.clone(), false)
}

/// The state and detail an open PR's checks give it, and settled when none is pending or
/// failing. Whatever the detail said after its first " · " is kept.
pub fn ci_state(n: &Note) -> (String, String, bool) {
    let (mut pending, mut failing) = (0, 0);
    for c in &n.checks {
        match c.state.as_str() {
            CHECK_WAITING | CHECK_RUNNING => pending += 1,
            CHECK_FAILED | CHECK_NEVER_RAN => failing += 1,
            _ => {}
        }
    }
    let rest = n.detail.find(" · ").map_or("", |i| &n.detail[i..]);
    if pending > 0 {
        return (
            "CI running".to_string(),
            format!("{pending} check(s) pending{rest}"),
            false,
        );
    }
    if failing > 0 {
        return (
            "CI failed".to_string(),
            format!("{failing} check(s) failed{rest}"),
            false,
        );
    }
    (n.state.clone(), n.detail.clone(), true)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn a_job_page_is_its_path() {
        for (page, want) in [
            (
                "/o/r/actions/runs/1336/jobs/13",
                "/o/r/actions/runs/1336/jobs/13",
            ),
            (
                "https://forgejo.romaine.life/o/r/actions/runs/1336/jobs/13/attempt/1",
                "/o/r/actions/runs/1336/jobs/13",
            ),
            (
                "/o/r/actions/runs/1336/jobs/13/",
                "/o/r/actions/runs/1336/jobs/13",
            ),
            ("/o/r/actions/runs/x/jobs/13", ""),
            ("/o/r/actions/runs/1/jobs/2/attempt/", ""),
            ("", ""),
        ] {
            assert_eq!(job_path(page), want, "{page}");
        }
    }
}
