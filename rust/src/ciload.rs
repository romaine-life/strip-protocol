//! The CI load as strip-owner keeps it: Forgejo's jobs waiting or running, merge-queue's
//! line, and the runners (ciload.go and ciline.go).

use crate::events::JobEvent;
use crate::note::Check;
use crate::omit;
use gojson::go_struct;
use std::collections::HashMap;

go_struct! {
    /// One job Forgejo has waiting for a runner or running on one.
    pub struct CIJob as "records.CIJob" {
        pub id: i64 = "id" as "int64",
        /// owner/name
        pub repo: String = "repo" as "string",
        pub name: String = "name" as "string",
        /// "waiting" or "running"
        pub status: String = "status" as "string",
        #[serde(skip_serializing_if = "Vec::is_empty")]
        pub runs_on: Vec<String> = "runsOn" as "[]string",
        #[serde(skip_serializing_if = "String::is_empty")]
        pub url: String = "url" as "string",
        /// When strip-owner first saw the job waiting (Unix seconds); 0 for a job it has
        /// only seen running.
        #[serde(skip_serializing_if = "omit::i64")]
        pub seen: i64 = "seen" as "int64",
    }
}

go_struct! {
    /// A pull request in merge-queue's line: it carries the `queue` label.
    pub struct QueuedPR as "records.QueuedPR" {
        pub repo: String = "repo" as "string",
        pub number: i64 = "number" as "int",
        pub title: String = "title" as "string",
        pub url: String = "url" as "string",
        #[serde(skip_serializing_if = "omit::i64")]
        pub since: i64 = "since" as "int64",
    }
}

go_struct! {
    /// A Forgejo Actions runner as strip-owner last read it.
    pub struct CIRunner as "records.CIRunner" {
        pub name: String = "name" as "string",
        /// idle, active or offline
        pub status: String = "status" as "string",
        #[serde(skip_serializing_if = "Vec::is_empty")]
        pub labels: Vec<String> = "labels" as "[]string",
        /// When strip-owner first read it offline (Unix seconds), 0 while it is up.
        #[serde(skip_serializing_if = "omit::i64")]
        pub offline_since: i64 = "offlineSince" as "int64",
    }
}

go_struct! {
    /// The CI load as kept.
    pub struct CILoad as "records.CILoad" {
        pub observed: i64 = "observed" as "int64",
        #[serde(skip_serializing_if = "Vec::is_empty")]
        pub jobs: Vec<CIJob> = "jobs" as "[]records.CIJob",
        #[serde(skip_serializing_if = "Vec::is_empty")]
        pub queue: Vec<QueuedPR> = "queue" as "[]records.QueuedPR",
        #[serde(skip_serializing_if = "omit::i64")]
        pub failed: i64 = "failed" as "int64",
        #[serde(skip_serializing_if = "String::is_empty")]
        pub error: String = "error" as "string",
        #[serde(skip_serializing_if = "Vec::is_empty")]
        pub runners: Vec<CIRunner> = "runners" as "[]records.CIRunner",
        #[serde(skip_serializing_if = "omit::i64")]
        pub runners_read: i64 = "runnersRead" as "int64",
    }
}

/// Where a PR's waiting checks stand in Forgejo's line.
#[derive(Clone, Debug, Default, PartialEq, Eq)]
pub struct QueuePlace {
    /// The runners its first waiting job needs, as platform_of names them.
    pub platform: String,
    /// When its first job was seen waiting.
    pub since: i64,
    /// Jobs Forgejo hands out before it.
    pub ahead: i64,
    /// Jobs running that the same runners could take.
    pub running: i64,
    /// When every runner that can take it was first read offline, 0 when one is up.
    pub offline: i64,
    /// No runner has its labels.
    pub no_runner: bool,
}

/// Whether a runner with labels is handed a job that runs on runs_on.
pub fn takes(labels: &[String], runs_on: &[String]) -> bool {
    if runs_on.is_empty() || labels.is_empty() {
        return false;
    }
    runs_on.iter().all(|l| labels.contains(l))
}

/// Which runners a job runs on, by its runs-on labels, as Nelson sees them named.
pub fn platform_of(runs_on: &[String]) -> String {
    if runs_on
        .iter()
        .any(|l| l.to_lowercase().starts_with("windows"))
    {
        return "Windows".to_string();
    }
    for label in runs_on {
        let l = label.to_lowercase();
        if l.starts_with("ubuntu") || l == "linux" || l == "nas" {
            return "Linux".to_string();
        }
    }
    if runs_on.is_empty() {
        return "Any runner".to_string();
    }
    runs_on.join(", ")
}

/// Whether Forgejo hands out waiting job a before b.
fn before(a: &CIJob, b: &CIJob) -> bool {
    if a.seen != b.seen {
        return a.seen < b.seen;
    }
    a.id < b.id
}

/// Puts a line in order: by repo, then by when the label was last added, ties to the lower
/// number.
fn sort_queue(queue: &mut [QueuedPR]) {
    queue.sort_by(|a, b| {
        if a.repo != b.repo {
            return a.repo.cmp(&b.repo);
        }
        if a.since != b.since {
            return a.since.cmp(&b.since);
        }
        a.number.wrapping_sub(b.number).cmp(&0)
    });
}

impl CILoad {
    /// How many jobs run and wait.
    pub fn count(&self) -> (i64, i64) {
        let (mut running, mut waiting) = (0, 0);
        for j in &self.jobs {
            match j.status.as_str() {
                "running" => running += 1,
                "waiting" => waiting += 1,
                _ => {}
            }
        }
        (running, waiting)
    }

    /// When the longest-waiting job was first seen waiting, or 0 with none.
    pub fn oldest_wait(&self) -> i64 {
        let mut oldest = 0;
        for j in &self.jobs {
            if j.status == "waiting" && j.seen > 0 && (oldest == 0 || j.seen < oldest) {
                oldest = j.seen;
            }
        }
        oldest
    }

    /// Whether anything runs or waits.
    pub fn busy(&self) -> bool {
        !self.jobs.is_empty()
    }

    /// The reading read at now: jobs keep the time they were first seen waiting from held,
    /// and queued PRs the place held knew, unless the read found one.
    pub fn next(&self, now: i64, jobs: &[CIJob], queue: &[QueuedPR]) -> CILoad {
        let seen: HashMap<i64, i64> = self
            .jobs
            .iter()
            .filter(|j| j.seen > 0)
            .map(|j| (j.id, j.seen))
            .collect();
        let mut since: HashMap<&str, i64> = HashMap::new();
        for q in &self.queue {
            since.insert(&q.url, q.since);
        }
        let mut next = CILoad {
            observed: now,
            runners: self.runners.clone(),
            runners_read: self.runners_read,
            ..CILoad::default()
        };
        for j in jobs {
            let mut j = j.clone();
            j.seen = 0;
            if j.status == "waiting" {
                j.seen = seen.get(&j.id).copied().unwrap_or(now);
            }
            next.jobs.push(j);
        }
        for q in queue {
            let mut q = q.clone();
            if q.since == 0 {
                q.since = since.get(q.url.as_str()).copied().unwrap_or(0);
            }
            next.queue.push(q);
        }
        sort_queue(&mut next.queue);
        next
    }

    /// Which queued PRs held already knows the place of.
    pub fn known(&self) -> HashMap<String, i64> {
        let mut known = HashMap::new();
        for q in &self.queue {
            if q.since > 0 {
                known.insert(q.url.clone(), q.since);
            }
        }
        known
    }

    /// l with a job's event, sent at at, applied.
    pub fn with_job(&self, repo: &str, j: &JobEvent, at: i64) -> CILoad {
        let mut l = self.clone();
        let mut jobs: Vec<CIJob> = Vec::with_capacity(l.jobs.len() + 1);
        let mut held: Option<CIJob> = None;
        for c in &self.jobs {
            if c.id == j.id {
                held = Some(c.clone());
                continue;
            }
            jobs.push(c.clone());
        }
        if let Some(h) = &held
            && h.status == "running"
            && j.status == "waiting"
            && !j.url.is_empty()
            && j.url == h.url
        {
            jobs.push(h.clone());
            l.jobs = jobs;
            return l;
        }
        if j.status == "waiting" || j.status == "running" {
            let mut c = CIJob {
                id: j.id,
                repo: repo.to_string(),
                name: j.name.clone(),
                status: j.status.clone(),
                runs_on: j.labels.clone().unwrap_or_default(),
                url: j.url.clone(),
                seen: 0,
            };
            if j.status == "waiting" {
                c.seen = at;
                if let Some(h) = &held
                    && h.status == "waiting"
                    && h.seen > 0
                {
                    c.seen = h.seen;
                }
            }
            jobs.push(c);
        }
        l.jobs = jobs;
        l
    }

    /// l with none of run number's jobs in repo.
    pub fn without_run(&self, repo: &str, number: i64) -> CILoad {
        let mut l = self.clone();
        l.jobs = self
            .jobs
            .iter()
            .filter(|c| !(c.repo == repo && c.run() == number))
            .cloned()
            .collect();
        l
    }

    /// l with q in merge-queue's line, in its place.
    pub fn with_queued(&self, q: &QueuedPR) -> CILoad {
        let mut l = self.without_queued(&q.url);
        l.queue.push(q.clone());
        sort_queue(&mut l.queue);
        l
    }

    /// l with the PR at url out of the line.
    pub fn without_queued(&self, url: &str) -> CILoad {
        let mut l = self.clone();
        l.queue = self
            .queue
            .iter()
            .filter(|q| q.url != url)
            .cloned()
            .collect();
        l
    }

    /// l with the runners read at now, each offline one keeping when it was first read
    /// offline.
    pub fn with_runners(&self, now: i64, runners: &[CIRunner]) -> CILoad {
        let mut since: HashMap<&str, i64> = HashMap::new();
        for r in &self.runners {
            if r.offline_since > 0 {
                since.insert(&r.name, r.offline_since);
            }
        }
        let mut next = Vec::with_capacity(runners.len());
        for r in runners {
            let mut r = r.clone();
            r.offline_since = 0;
            if r.status == "offline" {
                r.offline_since = since.get(r.name.as_str()).copied().unwrap_or(now);
            }
            next.push(r);
        }
        let mut l = self.clone();
        l.runners = next;
        l.runners_read = now;
        l
    }

    /// When the earliest job began waiting with nothing running on its platform, 0 for none.
    pub fn stalled(&self) -> i64 {
        let running: Vec<String> = self
            .jobs
            .iter()
            .filter(|j| j.status == "running")
            .map(|j| platform_of(&j.runs_on))
            .collect();
        let mut stalled = 0;
        for j in &self.jobs {
            if j.status == "waiting"
                && j.seen > 0
                && !running.contains(&platform_of(&j.runs_on))
                && (stalled == 0 || j.seen < stalled)
            {
                stalled = j.seen;
            }
        }
        stalled
    }

    /// The line for the PR whose checks are checks, and none when none of them waits for a
    /// runner.
    pub fn place(&self, checks: &[Check]) -> Option<QueuePlace> {
        let own: Vec<String> = checks
            .iter()
            .map(|c| crate::apply::job_path(&c.url))
            .filter(|p| !p.is_empty())
            .collect();
        let is_own = |url: &str| own.contains(&crate::apply::job_path(url));
        let mut first: Option<&CIJob> = None;
        for j in &self.jobs {
            if j.status != "waiting" || j.seen == 0 || !is_own(&j.url) {
                continue;
            }
            if first.is_none_or(|f| before(j, f)) {
                first = Some(j);
            }
        }
        let first = first?;
        let mut p = QueuePlace {
            platform: platform_of(&first.runs_on),
            since: first.seen,
            ..QueuePlace::default()
        };
        let read = self.runners_read >= first.seen && !self.runners.is_empty();
        let mut able: Vec<&CIRunner> = Vec::new();
        if read {
            able = self
                .runners
                .iter()
                .filter(|r| takes(&r.labels, &first.runs_on))
                .collect();
            p.no_runner = able.is_empty();
        }
        let same = |j: &CIJob| {
            if !read {
                return platform_of(&j.runs_on) == p.platform;
            }
            able.iter().any(|r| takes(&r.labels, &j.runs_on))
        };
        let (mut running, mut ahead) = (0, 0);
        for j in &self.jobs {
            if !same(j) {
            } else if j.status == "running" {
                running += 1;
            } else if j.status == "waiting" && !is_own(&j.url) && j.seen > 0 && before(j, first) {
                ahead += 1;
            }
        }
        p.running = running;
        p.ahead = ahead;
        if read && !p.no_runner && p.running == 0 {
            let mut offline = 0;
            for r in &able {
                if r.offline_since == 0 {
                    return Some(p);
                }
                offline = offline.max(r.offline_since);
            }
            p.offline = offline;
        }
        Some(p)
    }
}

impl CIJob {
    /// The number of the run the job belongs to, read from its page, or 0 when the page
    /// doesn't say.
    pub fn run(&self) -> i64 {
        let (_, rest, ok) = crate::gostr::cut(&self.url, "/actions/runs/");
        if !ok {
            return 0;
        }
        crate::gostr::cut(rest, "/").0.parse::<i64>().unwrap_or(0)
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::Delivery;
    use crate::gotime::clock_at;
    use crate::holdpost::{headed_hold_post, hold_heading, place_line, since_mark};
    use crate::note::{CHECK_RUNNING, CHECK_WAITING, Note};

    fn s(v: &[&str]) -> Vec<String> {
        v.iter().map(|x| x.to_string()).collect()
    }

    /// A Linux job waiting since seen, on run run of o/r.
    fn line_job(id: i64, run: i64, status: &str, seen: i64) -> CIJob {
        CIJob {
            id,
            repo: "o/r".into(),
            name: "scope".into(),
            status: status.into(),
            runs_on: s(&["ubuntu-latest"]),
            url: format!("https://f/o/r/actions/runs/{run}/jobs/0/attempt/1"),
            seen,
        }
    }

    /// The checks of a PR whose CI is run run.
    fn pr_checks(run: i64) -> Vec<Check> {
        vec![Check {
            name: "Suite default / scope".into(),
            state: CHECK_WAITING.into(),
            url: format!("/o/r/actions/runs/{run}/jobs/0"),
            ..Check::default()
        }]
    }

    fn linux() -> CIRunner {
        CIRunner {
            name: "cluster".into(),
            status: "idle".into(),
            labels: s(&["cluster", "linux", "ubuntu-latest"]),
            offline_since: 0,
        }
    }

    // AGT-75: a PR's waiting checks are placed behind the jobs Forgejo hands its runner
    // first, the ones waiting longer, not its own, nor jobs another runner takes.
    #[test]
    fn a_prs_place_counts_the_jobs_ahead_for_its_runner() {
        let windows = CIJob {
            id: 9,
            status: "waiting".into(),
            runs_on: s(&["windows-latest"]),
            url: "https://f/o/w/actions/runs/1/jobs/0".into(),
            seen: 10,
            ..CIJob::default()
        };
        let l = CILoad {
            jobs: vec![
                line_job(1, 1, "waiting", 100),
                line_job(2, 2, "waiting", 150),
                line_job(3, 3, "running", 0),
                line_job(4, 5, "waiting", 200),
                line_job(5, 5, "waiting", 200),
                line_job(6, 6, "waiting", 300),
                windows,
            ],
            ..CILoad::default()
        };
        let p = l
            .place(&pr_checks(5))
            .expect("a place for a PR whose checks wait");
        assert!(
            p.ahead == 2
                && p.running == 1
                && p.since == 200
                && p.platform == "Linux"
                && p.offline == 0
                && !p.no_runner,
            "place {p:?}"
        );
        assert!(
            l.place(&pr_checks(3)).is_none(),
            "a PR whose check runs was placed in line"
        );
    }

    // AGT-75: with the runners read since its wait began, every runner able to take it
    // being offline is said with when it went; a read from before the wait says nothing.
    #[test]
    fn a_prs_place_says_its_runner_is_offline() {
        let mut down = linux();
        down.status = "offline".into();
        let mut l = CILoad {
            jobs: vec![
                line_job(1, 1, "waiting", 100),
                line_job(2, 5, "waiting", 200),
            ],
            ..CILoad::default()
        };
        l = l.with_runners(250, std::slice::from_ref(&down));
        l = l.with_runners(310, std::slice::from_ref(&down));
        let mut p = l.place(&pr_checks(5)).unwrap();
        assert!(p.offline == 250 && p.ahead == 1, "place {p:?}");
        let tz = crate::gotime::local();
        let now = jiff::civil::date(2026, 11, 28)
            .at(13, 0, 0, 0)
            .to_zoned(tz.clone())
            .unwrap();
        p.offline = jiff::civil::date(2026, 11, 28)
            .at(12, 28, 0, 0)
            .to_zoned(tz)
            .unwrap()
            .timestamp()
            .as_second();
        assert_eq!(
            place_line(&p, &now),
            "The Linux runner has been offline since 12:28 PM: 1 job ahead."
        );

        l.runners_read = 150;
        assert_eq!(l.place(&pr_checks(5)).unwrap().offline, 0);

        l = l.with_runners(400, &[linux()]);
        let p = l.place(&pr_checks(5)).unwrap();
        assert!(p.offline == 0 && l.runners[0].offline_since == 0, "{p:?}");

        l = l.with_runners(
            500,
            &[CIRunner {
                name: "upstairspc".into(),
                status: "idle".into(),
                labels: s(&["windows-latest"]),
                offline_since: 0,
            }],
        );
        let p = l.place(&pr_checks(5)).unwrap();
        assert!(
            p.no_runner && place_line(&p, &now).starts_with("No runner can take"),
            "{p:?}"
        );
    }

    // AGT-75: the runners are read only while a job waits with nothing running on its
    // platform.
    #[test]
    fn the_runners_are_read_only_while_a_job_is_stalled() {
        let mut l = CILoad {
            jobs: vec![line_job(1, 1, "waiting", 100), line_job(2, 2, "running", 0)],
            ..CILoad::default()
        };
        assert_eq!(l.stalled(), 0);
        l.jobs[1].status = "waiting".into();
        l.jobs[1].seen = 90;
        assert_eq!(l.stalled(), 90);
        assert_eq!(CILoad::default().stalled(), 0);
    }

    // AGT-75: the held post says where the PR's waiting checks stand and how long they have
    // waited, and a check's own event starting it moves the CI row on with no read.
    #[test]
    fn the_hold_post_says_the_place_in_line_and_the_wait() {
        let mut n = Note {
            repo: "o/r".into(),
            number: 1,
            title: "t".into(),
            url: "u".into(),
            state: "CI running".into(),
            opened: 50,
            checks: pr_checks(5),
            ..Note::default()
        };
        let mut l = CILoad {
            jobs: vec![
                line_job(1, 1, "waiting", 100),
                line_job(2, 3, "running", 0),
                line_job(4, 5, "waiting", 200),
            ],
            ..CILoad::default()
        };
        let now = crate::gotime::unix_local(1000);
        let none = |_: &str, _: &str| 0;
        let post = headed_hold_post(
            &hold_heading(&n),
            &n,
            &Delivery::default(),
            Some(&l),
            &none,
            None,
            &now,
        );
        assert!(
            post.contains("\n\nWaiting for the Linux runner: 1 job ahead, 1 running.\n\n"),
            "no place line:\n{post}"
        );
        assert!(
            post.contains(&format!(
                "| CI queued | {} | {} |",
                clock_at(200, &now),
                since_mark(200)
            )),
            "no queued row:\n{post}"
        );

        n.checks[0].state = CHECK_RUNNING.into();
        n.checks[0].started = 600;
        l.jobs[2].status = "running".into();
        l.jobs[2].seen = 0;
        let post = headed_hold_post(
            &hold_heading(&n),
            &n,
            &Delivery::default(),
            Some(&l),
            &none,
            None,
            &now,
        );
        assert!(
            !post.contains("Waiting for")
                && post.contains(&format!(
                    "| CI | {} | {} |",
                    clock_at(600, &now),
                    since_mark(600)
                )),
            "a started check still queued:\n{post}"
        );
    }
}
