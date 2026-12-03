//! Timings hold how long each repo's checks and PRs took, so the panel can say what's usual.

use crate::note::{CHECK_PASSED, CHECK_SKIPPED, CHECK_WARNING, Note};
use gojson::go_struct;

/// The name a whole PR's time goes under, opened to merged.
pub const WHOLE_PR: &str = "";
// The stages' times go under these names, beside the checks'.
pub const STAGE_CI: &str = "@ci";
pub const STAGE_RELEASE: &str = "@release";
pub const STAGE_TOTAL: &str = "@ci-to-release";

go_struct! {
    /// One finished thing's time. Source says which run it was, so reading the same PR again
    /// counts once: a head for a check, a PR for a whole PR.
    pub struct Timing as "records.Timing" {
        pub repo: String = "Repo" as "string",
        pub name: String = "Name" as "string",
        pub source: String = "Source" as "string",
        pub seconds: i64 = "Seconds" as "int64",
        pub at: i64 = "At" as "int64",
    }
}

fn timing(repo: &str, name: &str, source: &str, seconds: i64, at: i64) -> Timing {
    Timing {
        repo: repo.to_string(),
        name: name.to_string(),
        source: source.to_string(),
        seconds,
        at,
    }
}

/// The times a read of n adds: each check that passed on its head, and the whole PR once it
/// merged with every check through.
pub fn finished(n: &Note) -> Vec<Timing> {
    let mut times = Vec::new();
    let mut through = !n.checks.is_empty();
    for c in &n.checks {
        match c.state.as_str() {
            CHECK_PASSED | CHECK_WARNING => {
                if c.took > 0 {
                    times.push(timing(
                        &n.repo,
                        &c.name,
                        &n.head,
                        c.took,
                        n.merged.max(n.updated),
                    ));
                }
            }
            CHECK_SKIPPED => {}
            _ => through = false,
        }
    }
    if n.state == "merged" && through && n.opened > 0 && n.merged > n.opened {
        times.push(timing(
            &n.repo,
            WHOLE_PR,
            &n.ref_(),
            n.merged - n.opened,
            n.merged,
        ));
    }
    if through && n.ci_started > 0 && n.ci_finished > n.ci_started {
        times.push(timing(
            &n.repo,
            STAGE_CI,
            &n.head,
            n.ci_finished - n.ci_started,
            n.ci_finished,
        ));
    }
    if n.release == CHECK_PASSED && n.release_started > 0 && n.released > n.release_started {
        let source = n.ref_();
        times.push(timing(
            &n.repo,
            STAGE_RELEASE,
            &source,
            n.released - n.release_started,
            n.released,
        ));
        if through && n.ci_started > 0 && n.released > n.ci_started {
            times.push(timing(
                &n.repo,
                STAGE_TOTAL,
                &source,
                n.released - n.ci_started,
                n.released,
            ));
        }
    }
    times
}
