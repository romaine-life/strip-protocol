//! What at-claude's held block shows while strip-owner holds a session (ATC-183): for one
//! PR, a bold heading saying what is under way and the PR by its linked title, then its
//! steps from opening on, and beside them its checks.

use crate::ciload::{CILoad, QueuePlace};
use crate::deliver::{
    Delivery, PHASE_CI, PHASE_MAIN_CI, PHASE_MERGE, STAGE_APPLY, STAGE_CLUSTER, STAGE_DOWNSTREAM,
    STAGE_INSTALL, Usual,
};
use crate::deliver::{clock_at, took};
use crate::gostr::{cut_width, link_text, path_base, table_cell};
use crate::note::{
    CHECK_FAILED, CHECK_NEVER_RAN, CHECK_PASSED, CHECK_RUNNING, CHECK_SKIPPED, CHECK_WAITING,
    CHECK_WARNING, Check, Note, StepToCome,
};
use crate::timing::{STAGE_CI, STAGE_RELEASE};
use gotime::Time;

/// A cell's time so far, which at-claude counts up each second while it holds the window.
pub fn since_mark(at: i64) -> String {
    format!("<!-- since {at} -->")
}

/// In a table row's first cell, makes it the row at-claude shows for the rows after it
/// until a click opens them (ATC-223).
pub const FOLD_MARK: &str = "<!-- fold -->";

/// How many checks the post lists before folding the rest behind one row.
const HOLD_CHECKS: usize = 10;

/// The post for one PR, n as the strip shows it and d its delivery; hide drops the head's
/// checks that say nothing.
pub fn hold_post(
    n: &Note,
    d: &Delivery,
    usual: Usual,
    hide: Option<&dyn Fn(&Check) -> bool>,
    now: &Time,
) -> String {
    headed_hold_post(&hold_heading(n), n, d, None, usual, hide, now)
}

/// A remote wait's heading in the held block (AGT-59).
pub fn remote_holding(n: &Note) -> String {
    format!("Remote wait · {}", hold_heading(n))
}

/// hold_post under head, with ci the CI load kept, none for none (AGT-75).
pub fn headed_hold_post(
    head: &str,
    n: &Note,
    d: &Delivery,
    ci: Option<&CILoad>,
    usual: Usual,
    hide: Option<&dyn Fn(&Check) -> bool>,
    now: &Time,
) -> String {
    let mut b = String::new();
    b.push_str(&format!("**{head}** · {}\n\n", pr_link(n)));
    let mut place: Option<QueuePlace> = None;
    if let Some(ci) = ci
        && !n.done()
        && let Some(p) = ci.place(&n.checks)
    {
        b.push_str(&format!("{}\n\n", place_line(&p, now)));
        place = Some(p);
    }
    b.push_str("| step | at | took | usual |\n|---|---|---|---|\n");
    let mut rows = live_steps(n, d, place.as_ref(), usual);
    for c in &n.to_come {
        rows.push(LiveStep {
            step: c.step.clone(),
            usual: c.usual,
            ..LiveStep::default()
        });
    }
    for r in &rows {
        let at = if r.at > 0 {
            clock_at(r.at, now)
        } else {
            String::new()
        };
        let tk = if r.since > 0 {
            since_mark(r.since)
        } else if r.took > 0 {
            took(r.took)
        } else {
            String::new()
        };
        let us = if r.usual > 0 {
            took(r.usual)
        } else {
            String::new()
        };
        b.push_str(&format!("| {} | {at} | {tk} | {us} |\n", r.step));
    }
    let mut checks: Vec<Check> = n.checks.clone();
    if let Some(hide) = hide {
        checks.retain(|c| !hide(c));
    }
    if !checks.is_empty() {
        b.push_str("\n<!-- side-by-side -->\n\n| check | | took | usual |\n|---|---|---|---|\n");
        checks.sort_by_key(|c| check_rank(&c.state));
        let names = check_names(&checks);
        for (i, c) in checks.iter().enumerate() {
            if i == HOLD_CHECKS && checks.len() > HOLD_CHECKS + 1 {
                b.push_str(&format!(
                    "| +{} more {FOLD_MARK} | {} | | |\n",
                    checks.len() - i,
                    state_counts(&checks[i..])
                ));
            }
            let tk = if c.state == CHECK_RUNNING && c.started > 0 {
                since_mark(c.started)
            } else if c.took > 0 {
                took(c.took)
            } else {
                String::new()
            };
            let us = if c.usual > 0 && c.state != CHECK_SKIPPED && c.state != CHECK_NEVER_RAN {
                took(c.usual)
            } else {
                String::new()
            };
            let mut name = table_cell(&names[i]);
            if !c.url.is_empty() {
                name = format!("[{}]({})", link_text(&name), c.url);
            }
            b.push_str(&format!("| {name} | {} | {tk} | {us} |\n", c.state));
        }
    }
    b.trim_end_matches('\n').to_string()
}

/// What is under way for the PR, in the words of its phase.
pub fn hold_heading(n: &Note) -> String {
    match n.phase() {
        PHASE_CI => "Checks running".to_string(),
        PHASE_MERGE => {
            let place = n
                .queue
                .split_once(',')
                .map_or(n.queue.as_str(), |(place, _)| place);
            if !place.is_empty() {
                return format!("Waiting to merge, {place}");
            }
            "Waiting to merge".to_string()
        }
        PHASE_MAIN_CI => {
            if n.commit() {
                "Main CI running".to_string()
            } else {
                "Release running".to_string()
            }
        }
        _ => {
            if !n.delivery_step.is_empty() {
                return format!("Delivering: {} {}", n.delivery_step, n.delivery_subject);
            }
            "Delivering".to_string()
        }
    }
}

/// The PR by its title, cut to fit, linked to its page.
pub fn pr_link(n: &Note) -> String {
    if n.title.is_empty() {
        return n.url.clone();
    }
    format!(
        "[{}]({})",
        table_cell(&link_text(&cut_width(&n.title, crate::PR_TITLE_WIDTH))),
        n.url
    )
}

/// One step of a PR's way while it is under way.
#[derive(Clone, Debug, Default)]
struct LiveStep {
    step: String,
    key: String,
    at: i64,
    took: i64,
    since: i64,
    usual: i64,
}

/// Names a stage of a PR's way on one repo: the same step waiting and done.
pub(crate) fn step_key(stage: &str, repo: &str) -> String {
    format!("{stage} {repo}")
}

const OPENED_KEY: &str = "opened";
const MERGE_KEY: &str = "merge";

fn live(step: &str, key: &str) -> LiveStep {
    LiveStep {
        step: step.to_string(),
        key: key.to_string(),
        ..LiveStep::default()
    }
}

/// The PR's steps so far, the one under way last.
fn live_steps(n: &Note, d: &Delivery, place: Option<&QueuePlace>, usual: Usual) -> Vec<LiveStep> {
    let mut rows = Vec::new();
    if n.opened > 0 {
        rows.push(LiveStep {
            at: n.opened,
            ..live("opened", OPENED_KEY)
        });
    }
    if n.ci_started > 0 && n.ci_finished > n.ci_started {
        rows.push(LiveStep {
            at: n.ci_started,
            took: n.ci_finished - n.ci_started,
            usual: n.usual_ci,
            ..live("CI", STAGE_CI)
        });
    } else if n.ci_started > 0 && !n.done() {
        rows.push(LiveStep {
            at: n.ci_started,
            since: n.ci_started,
            usual: n.usual_ci,
            ..live("CI", STAGE_CI)
        });
    } else if !n.done() && first_started(&n.checks) > 0 {
        let at = first_started(&n.checks);
        rows.push(LiveStep {
            at,
            since: at,
            usual: n.usual_ci,
            ..live("CI", STAGE_CI)
        });
    } else if !n.done() && place.is_some() {
        let p = place.unwrap();
        rows.push(LiveStep {
            at: p.since,
            since: p.since,
            usual: n.usual_ci,
            ..live("CI queued", STAGE_CI)
        });
    } else if !n.done() {
        rows.push(live("CI", STAGE_CI));
    }
    if n.merged > 0 && n.commit() {
        rows.push(LiveStep {
            at: n.merged,
            ..live("committed", MERGE_KEY)
        });
    } else if n.merged > 0 {
        let mut r = LiveStep {
            at: n.merged,
            usual: n.usual,
            ..live("merged", MERGE_KEY)
        };
        if n.opened > 0 && n.merged > n.opened {
            r.took = n.merged - n.opened;
        }
        rows.push(r);
    } else if n.phase() == PHASE_MERGE {
        let mut r = LiveStep {
            usual: n.usual,
            ..live("merge", MERGE_KEY)
        };
        if n.opened > 0 {
            r.since = n.opened;
        }
        rows.push(r);
    }
    if !n.release.is_empty() {
        let mut r = LiveStep {
            at: n.release_started,
            usual: n.usual_release,
            ..live("release", &step_key(STAGE_RELEASE, &n.repo))
        };
        if n.commit() {
            r.step = "main CI".to_string();
        }
        if n.release_started > 0 && n.released > n.release_started {
            r.took = n.released - n.release_started;
        } else if n.release_started > 0 && n.releasing() {
            r.since = n.release_started;
        }
        rows.push(r);
    }
    if !n.done() || n.merged == 0 {
        return rows;
    }
    let mut done: Vec<LiveStep> = Vec::new();
    let mut last = n.released.max(n.merged);
    for t in &d.targets {
        let name = path_base(&t.repo);
        for s in t.steps_done() {
            let mut r = LiveStep {
                key: step_key(&s.stage, &t.repo),
                at: s.at,
                took: s.took,
                usual: usual(&t.repo, &s.stage),
                ..LiveStep::default()
            };
            match s.stage.as_str() {
                STAGE_RELEASE => {
                    if t.needs.is_empty() && !n.release.is_empty() {
                        continue;
                    }
                    r.step = format!("release {name}");
                }
                STAGE_DOWNSTREAM => r.step = format!("release {name}"),
                STAGE_CLUSTER => r.step = format!("cluster {}", t.apps_name()),
                STAGE_APPLY => r.step = format!("{} {name}", t.applier_name()),
                STAGE_INSTALL => r.step = format!("install {}", t.tool),
                _ => continue,
            }
            done.push(r);
            last = last.max(s.at);
        }
    }
    done.sort_by_key(|r| r.at);
    rows.extend(done);
    if !n.delivery.is_empty() && !n.delivery_step.is_empty() {
        rows.push(LiveStep {
            step: format!("{} {}", n.delivery_step, n.delivery_subject),
            key: d.now_key(),
            since: last,
            usual: n.delivery_usual,
            ..LiveStep::default()
        });
    }
    rows
}

/// The steps n, with delivery d, has still to go through, read off last with delivery
/// last_d, the last PR of its kind delivered on its repo.
pub fn steps_to_come(
    n: &Note,
    d: &Delivery,
    last: &Note,
    last_d: &Delivery,
    usual: Usual,
) -> Vec<StepToCome> {
    let mut have: Vec<String> = vec![OPENED_KEY.to_string()];
    for h in live_steps(n, d, None, usual) {
        have.push(h.key);
    }
    let steps = live_steps(last, last_d, None, usual);
    let mut from = 0;
    for (i, p) in steps.iter().enumerate() {
        if have.contains(&p.key) {
            from = i + 1;
        }
    }
    let mut ahead = Vec::new();
    for p in &steps[from..] {
        if p.key.is_empty() || have.contains(&p.key) {
            continue;
        }
        have.push(p.key.clone());
        ahead.push(StepToCome {
            step: p.step.clone(),
            usual: p.usual,
        });
    }
    ahead
}

/// When the first of checks that runs began, 0 for none running.
fn first_started(checks: &[Check]) -> i64 {
    let mut first = 0;
    for c in checks {
        if c.state == CHECK_RUNNING && c.started > 0 && (first == 0 || c.started < first) {
            first = c.started;
        }
    }
    first
}

/// Where a PR's waiting checks stand: the runner they need and whether it is up, and how
/// many jobs Forgejo hands it before them.
pub(crate) fn place_line(p: &QueuePlace, now: &Time) -> String {
    let ahead = match p.ahead {
        1 => "1 job ahead".to_string(),
        a if a > 1 => format!("{a} jobs ahead"),
        _ => "next in line".to_string(),
    };
    let runner = if p.platform == "Any runner" {
        "a runner".to_string()
    } else {
        format!("the {} runner", p.platform)
    };
    if p.no_runner {
        return "No runner can take these checks: none has every label they run on.".to_string();
    }
    if p.offline > 0 {
        return format!(
            "{}{} has been offline since {}: {ahead}.",
            runner[..1].to_uppercase(),
            &runner[1..],
            clock_at(p.offline, now)
        );
    }
    if p.running > 0 {
        return format!("Waiting for {runner}: {ahead}, {} running.", p.running);
    }
    format!("Waiting for {runner}: {ahead}.")
}

/// Puts what needs looking at first, as the panel lists checks.
fn check_rank(state: &str) -> i64 {
    [
        CHECK_FAILED,
        CHECK_NEVER_RAN,
        CHECK_RUNNING,
        CHECK_WAITING,
        CHECK_WARNING,
        CHECK_PASSED,
        CHECK_SKIPPED,
    ]
    .iter()
    .position(|s| *s == state)
    .map_or(-1, |i| i as i64)
}

/// The checks' names without their workflow, when they all share one.
fn check_names(checks: &[Check]) -> Vec<String> {
    let first = &checks[0].name;
    let workflow = first.split_once(" / ").map_or(first.as_str(), |(w, _)| w);
    let mut names = Vec::with_capacity(checks.len());
    for c in checks {
        let Some((_, name)) = c.name.split_once(" / ").filter(|(w, _)| *w == workflow) else {
            return checks.iter().map(|c| c.name.clone()).collect();
        };
        names.push(name.to_string());
    }
    names
}

/// How many checks are in each state, in the order checks are listed.
fn state_counts(checks: &[Check]) -> String {
    let mut counts: Vec<(&str, usize)> = Vec::new();
    for c in checks {
        match counts.iter_mut().find(|(s, _)| *s == c.state) {
            Some(e) => e.1 += 1,
            None => counts.push((&c.state, 1)),
        }
    }
    counts
        .iter()
        .map(|(s, n)| format!("{n} {s}"))
        .collect::<Vec<_>>()
        .join(", ")
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::deliver::StepDone;

    fn none(_: &str, _: &str) -> i64 {
        0
    }

    // ATC-183: the post lists ten checks, what needs looking at first, then a row counting
    // the rest, which follow it for at-claude to open (ATC-223).
    #[test]
    fn the_hold_post_lists_ten_checks() {
        let mut n = Note {
            title: "t".into(),
            url: "u".into(),
            state: "CI running".into(),
            opened: 100,
            ci_started: 100,
            ..Note::default()
        };
        for i in 0..12 {
            n.checks.push(Check {
                name: format!("ci / c{i:02}"),
                state: CHECK_PASSED.into(),
                took: 60,
                ..Check::default()
            });
        }
        n.checks.push(Check {
            name: "ci / slow".into(),
            state: CHECK_RUNNING.into(),
            started: 200,
            ..Check::default()
        });
        let post = hold_post(
            &n,
            &Delivery::default(),
            &none,
            None,
            &Time::unix(300, 0).local(),
        );
        let checks = &post[post.find("| check |").unwrap()..];
        assert_eq!(checks.matches("\n| ").count(), 14, "{checks}");
        assert!(
            checks.contains(&format!("| slow | running | {} |", since_mark(200))),
            "{checks}"
        );
        assert!(
            checks.contains(&format!(
                "| +3 more {FOLD_MARK} | 3 passed | | |\n| c09 | passed | 1m |"
            )),
            "{checks}"
        );
        assert!(
            post.contains("| CI | ") && post.contains(&since_mark(100)),
            "{post}"
        );
    }

    // A commit handed over has no number: it is keyed and named by its sha, and while held
    // its post names its run as main CI (AGT-55).
    #[test]
    fn a_commit_is_keyed_and_shown_by_its_sha() {
        let sha = "7520489aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
        let n = Note {
            host: "h".into(),
            repo: "o/at".into(),
            title: "Update menu to v66".into(),
            url: format!("https://h/o/at/commit/{sha}"),
            state: "merged".into(),
            head: sha.into(),
            merge: sha.into(),
            merged: 1000,
            release: CHECK_RUNNING.into(),
            release_started: 1010,
            ..Note::default()
        };
        assert!(n.commit() && n.key() == format!("h/o/at@{sha}") && n.ref_() == "7520489");
        let pr = Note {
            host: "h".into(),
            repo: "o/at".into(),
            number: 3,
            merge: sha.into(),
            ..Note::default()
        };
        assert!(!pr.commit() && pr.key() == "h/o/at#3" && pr.ref_() == "#3");
        let post = hold_post(
            &n,
            &Delivery::default(),
            &none,
            None,
            &Time::unix(1100, 0).local(),
        );
        for want in ["**Main CI running**", "| committed |", "| main CI |"] {
            assert!(post.contains(want), "post lacks {want:?}:\n{post}");
        }
        assert!(
            !post.contains("| merged |") && !post.contains("| CI |"),
            "{post}"
        );
    }

    #[test]
    fn steps_to_come_follow_the_furthest_reached() {
        let last = Note {
            repo: "o/r".into(),
            number: 1,
            state: "merged".into(),
            opened: 10,
            merged: 20,
            release: "passed".into(),
            release_started: 21,
            released: 30,
            ..Note::default()
        };
        let last_d = Delivery {
            done: true,
            targets: vec![crate::deliver::Target {
                repo: "o/r".into(),
                tool: "r".into(),
                released: true,
                deployed: true,
                done: true,
                steps: vec![
                    StepDone::new(STAGE_RELEASE, 30, 9),
                    StepDone::new(STAGE_INSTALL, 40, 10),
                ],
                ..Default::default()
            }],
            ..Delivery::default()
        };
        let n = Note {
            repo: "o/r".into(),
            number: 2,
            state: "open".into(),
            opened: 50,
            ..Note::default()
        };
        let got = steps_to_come(&n, &Delivery::default(), &last, &last_d, &none);
        let names: Vec<&str> = got.iter().map(|s| s.step.as_str()).collect();
        // The open PR is waiting to merge, so what follows its merge is ahead.
        assert_eq!(names, ["release", "install r"]);
    }
}
