//! A PR handed over isn't finished when it merges: strip-owner follows it until it is
//! delivered (AHT-69). The Go's deliver.go, its words kept exactly.

use crate::gostr::{cut_width, first_line, link_text, path_base, plain, short, table_cell};
use crate::note::Note;
use crate::notice::{FOR_CLAUDE, add_row, table};
use crate::omit;
use crate::timing::{STAGE_CI, STAGE_RELEASE, WHOLE_PR};
use gojson::go_struct;
use gotime::{Duration, Time};

/// A repo started on a bump, until its release carries it.
pub const STAGE_DOWNSTREAM: &str = "@downstream";
/// A release published, until at-update or home-sync installed it here.
pub const STAGE_INSTALL: &str = "@install";
/// A release published, until the cluster runs it.
pub const STAGE_CLUSTER: &str = "@cluster";
/// The cluster done, until its applier applied it: named for the NAS, the first applier.
pub const STAGE_APPLY: &str = "@nas";

/// A repo's usual seconds for a stage, 0 when unknown.
pub type Usual<'a> = &'a dyn Fn(&str, &str) -> i64;

go_struct! {
    /// A home PC's result of installing a release, as at-update there said it.
    pub struct PCResult as "records.PCResult" {
        pub name: String = "name" as "string",
        #[serde(skip_serializing_if = "String::is_empty")]
        pub version: String = "version" as "string",
        #[serde(skip_serializing_if = "String::is_empty")]
        pub failed: String = "failed" as "string",
        #[serde(skip_serializing_if = "omit::bool")]
        pub away: bool = "away" as "bool",
        #[serde(skip_serializing_if = "String::is_empty")]
        pub runs: String = "runs" as "string",
        #[serde(skip_serializing_if = "omit::i64")]
        pub at: i64 = "at" as "int64",
    }
}

impl PCResult {
    /// The PC is still being waited for.
    fn waited(&self) -> bool {
        self.version.is_empty() && self.failed.is_empty() && !self.away
    }

    /// The PC's result as the delivered post says it. Why a PC failed is at-update's word,
    /// so the post says only that it failed, and the Claude rows say why (failure, SO-12).
    pub fn result(&self, tool: &str) -> String {
        let runs = if self.runs.is_empty() {
            String::new()
        } else {
            format!(", runs {}", self.runs)
        };
        if !self.version.is_empty() {
            return format!("{tool} {}", self.version);
        }
        if !self.failed.is_empty() {
            return format!("{tool}: failed{runs}");
        }
        if self.away {
            return format!("{tool}: checked out{runs}");
        }
        format!("{tool}: no word{runs}")
    }

    /// The Claude row saying why the PC failed, as it said, for a notice or the delivered
    /// post; none for a PC that didn't fail.
    pub fn failure(&self) -> Vec<[String; 2]> {
        if self.failed.is_empty() {
            return Vec::new();
        }
        vec![[
            format!("{} failed", self.name),
            plain(first_line(&self.failed)),
        ]]
    }
}

go_struct! {
    /// A step of a target's delivery that finished: its stage, when strip-owner saw it
    /// finish, and how long it took, 0 when it took none of ours.
    pub struct StepDone as "records.StepDone" {
        pub stage: String = "stage" as "string",
        pub at: i64 = "at" as "int64",
        #[serde(skip_serializing_if = "omit::i64")]
        pub took: i64 = "took" as "int64",
    }
}

impl StepDone {
    pub fn new(stage: &str, at: i64, took: i64) -> StepDone {
        StepDone {
            stage: stage.to_string(),
            at,
            took,
        }
    }
}

go_struct! {
    /// One repo the change has to reach: the PR's own, or one that takes it up. The fields
    /// are the Go's, documented there (deliver.go); their JSON names are kept from records
    /// written before them.
    pub struct Target as "records.Target" {
        pub repo: String = "repo" as "string",
        #[serde(skip_serializing_if = "String::is_empty")]
        pub needs: String = "needs" as "string",
        #[serde(skip_serializing_if = "String::is_empty")]
        pub mod_path: String = "modPath" as "string",
        #[serde(skip_serializing_if = "omit::bool")]
        pub queue_bumps: bool = "queueBumps" as "bool",
        #[serde(skip_serializing_if = "String::is_empty")]
        pub tag: String = "tag" as "string",
        #[serde(skip_serializing_if = "String::is_empty")]
        pub release_url: String = "releaseURL" as "string",
        #[serde(skip_serializing_if = "Vec::is_empty")]
        pub steps: Vec<StepDone> = "steps" as "[]records.StepDone",
        pub since: i64 = "since" as "int64",
        #[serde(skip_serializing_if = "omit::i64")]
        pub started: i64 = "started" as "int64",
        #[serde(skip_serializing_if = "String::is_empty")]
        pub run: String = "run" as "string",
        #[serde(skip_serializing_if = "String::is_empty")]
        pub retried: String = "retried" as "string",
        #[serde(skip_serializing_if = "omit::i64")]
        pub reran: i64 = "reran" as "int64",
        #[serde(skip_serializing_if = "String::is_empty")]
        pub rerun_why: String = "rerunWhy" as "string",
        #[serde(skip_serializing_if = "String::is_empty")]
        pub held: String = "held" as "string",
        #[serde(skip_serializing_if = "String::is_empty")]
        pub delivered: String = "delivered" as "string",
        #[serde(skip_serializing_if = "String::is_empty")]
        pub delivered_run: String = "deliveredRun" as "string",
        #[serde(skip_serializing_if = "String::is_empty")]
        pub retook: String = "retook" as "string",
        #[serde(skip_serializing_if = "String::is_empty")]
        pub updated: String = "updated" as "string",
        #[serde(skip_serializing_if = "String::is_empty")]
        pub unreleased: String = "unreleased" as "string",
        #[serde(skip_serializing_if = "omit::bool")]
        pub released: bool = "released" as "bool",
        #[serde(skip_serializing_if = "omit::bool")]
        pub followed: bool = "followed" as "bool",
        #[serde(skip_serializing_if = "omit::bool")]
        pub deployed: bool = "deployed" as "bool",
        #[serde(skip_serializing_if = "Vec::is_empty")]
        pub apps: Vec<String> = "apps" as "[]string",
        #[serde(skip_serializing_if = "String::is_empty")]
        pub cluster: String = "cluster" as "string",
        #[serde(skip_serializing_if = "String::is_empty")]
        pub applier: String = "applier" as "string",
        #[serde(skip_serializing_if = "omit::bool")]
        pub applied: bool = "onNAS" as "bool",
        #[serde(skip_serializing_if = "String::is_empty")]
        pub applied_commit: String = "nasCommit" as "string",
        #[serde(skip_serializing_if = "String::is_empty")]
        pub applying: String = "nas" as "string",
        #[serde(skip_serializing_if = "String::is_empty")]
        pub tool: String = "tool" as "string",
        #[serde(skip_serializing_if = "Vec::is_empty")]
        pub pcs: Vec<PCResult> = "pcs" as "[]records.PCResult",
        #[serde(skip_serializing_if = "omit::bool")]
        pub delivers: bool = "homeSync" as "bool",
        #[serde(skip_serializing_if = "String::is_empty")]
        pub job: String = "deliveryJob" as "string",
        #[serde(skip_serializing_if = "omit::i64")]
        pub late: i64 = "late" as "int64",
        #[serde(skip_serializing_if = "omit::bool")]
        pub done: bool = "done" as "bool",
    }
}

// The steps of a delivery, each the verb of what a target waits for.
pub const STEP_COPYING: &str = "copying";
pub const STEP_TAKING: &str = "taking";
pub const STEP_RELEASING: &str = "releasing";
pub const STEP_ROLLING_OUT: &str = "rolling out";
pub const STEP_READING: &str = "reading";
pub const STEP_APPLYING: &str = "applying";
pub const STEP_INSTALLING: &str = "installing";

/// Where a PC's installs are read, as the delivery's Claude rows name it: at-update's answer
/// to `at-update list` (AU-11; its record is its own store, which nothing else reads).
pub const INSTALLED_RECORD: &str = "at-update list (at-update's record)";

/// The release run's job that delivers a release to the home PCs.
pub const JOB_DELIVER: &str = "deliver";

/// The first thing a target waits for: in words, its step's verb and subject, and its
/// stage; empty when it waits for nothing.
#[derive(Clone, Debug, Default)]
pub(crate) struct Waiting {
    pub doing: String,
    pub step: &'static str,
    pub subject: String,
    pub stage: &'static str,
}

fn waiting(doing: String, step: &'static str, subject: String, stage: &'static str) -> Waiting {
    Waiting {
        doing,
        step,
        subject,
        stage,
    }
}

/// The module and version a target needs, the version cut to 7 where it is a commit.
fn needs(t: &Target) -> (String, String, bool) {
    let (module, version) = t.needs.split_once(' ').unwrap_or((t.needs.as_str(), ""));
    let commit = version.len() == 40;
    let version = if commit {
        short(version, 7).into_owned()
    } else {
        version.to_string()
    };
    (module.to_string(), version, commit)
}

impl Target {
    /// What applied its repo, as the delivered post names it.
    pub(crate) fn applier_name(&self) -> String {
        if self.applier.is_empty() {
            "homesvc/nas".to_string()
        } else {
            self.applier.clone()
        }
    }

    /// What the target is waiting for, and the timing it is measured by.
    pub fn step(&self) -> (String, String) {
        let w = self.waiting();
        (w.doing, w.stage.to_string())
    }

    pub(crate) fn waiting(&self) -> Waiting {
        let name = path_base(&self.repo);
        if !self.released && !self.needs.is_empty() {
            let (module, version, commit) = needs(self);
            let module = path_base(&module);
            if commit && self.started == 0 && !self.queue_bumps {
                return waiting(
                    format!("Forgejo copying {module} {version}"),
                    STEP_COPYING,
                    format!("{module} {version}"),
                    STAGE_DOWNSTREAM,
                );
            }
            return waiting(
                format!("{name} taking {module} {version}"),
                STEP_TAKING,
                format!("{name} ← {module} {version}"),
                STAGE_DOWNSTREAM,
            );
        }
        if !self.released {
            return waiting(
                format!("releasing {name}"),
                STEP_RELEASING,
                name,
                STAGE_RELEASE,
            );
        }
        if !self.deployed && !self.apps.is_empty() {
            return waiting(
                format!("{} rolling out on the cluster", self.apps_name()),
                STEP_ROLLING_OUT,
                self.apps_name(),
                STAGE_CLUSTER,
            );
        }
        if !self.deployed {
            return waiting(
                format!("reading the cluster for {name}"),
                STEP_READING,
                name,
                STAGE_CLUSTER,
            );
        }
        if !self.applier.is_empty() && !self.applied {
            return waiting(
                format!("{} applying {name}", self.applier),
                STEP_APPLYING,
                name,
                STAGE_APPLY,
            );
        }
        if !self.tool.is_empty() && !self.done {
            let mut doing = format!("installing {} {}", self.tool, self.tag);
            let left: Vec<&str> = self
                .pcs
                .iter()
                .filter(|r| r.waited())
                .map(|r| r.name.as_str())
                .collect();
            if !left.is_empty() {
                doing += &format!(" on {}", left.join(", "));
            }
            return waiting(
                doing,
                STEP_INSTALLING,
                format!("{} {}", self.tool, self.tag),
                STAGE_INSTALL,
            );
        }
        Waiting::default()
    }

    /// What the target's current step does, "" when it waits for nothing.
    pub fn does(&self) -> String {
        self.does_stage(self.waiting().stage)
    }

    /// What the target's step of stage does.
    pub fn does_stage(&self, stage: &str) -> String {
        let name = path_base(&self.repo);
        match stage {
            STAGE_DOWNSTREAM => {
                let (module, version, commit) = needs(self);
                let wants = format!("{} {version}", path_base(&module));
                if self.queue_bumps {
                    return format!(
                        "anvil writes {name}'s dependency bump to {wants} onto its main as one commit once that release is tagged, \
or says on the PR it landed why it couldn't; strip-owner reads {name}'s main on each look, which a push there brings, \
until its go.mod requires {wants} or newer; then {}",
                        self.releases()
                    );
                }
                let mut s = String::new();
                if commit && self.started == 0 && !self.released {
                    s = format!(
                        "Forgejo's copy of {module} has to hold commit {version} before strip-owner starts {name}'s take-up; then "
                    );
                }
                format!(
                    "{s}{name}'s take-up run opens a PR moving its go.mod to {wants}, which Forgejo's scheduled merge lands on its main; then {}",
                    self.releases()
                )
            }
            STAGE_RELEASE => self.releases(),
            STAGE_CLUSTER => {
                if self.apps.is_empty() {
                    return format!(
                        "strip-owner reads the cluster's Argo CD apps for any built from {name}; with none, nothing on the cluster is waited for"
                    );
                }
                format!(
                    "Argo CD syncs {} to a commit holding the change; the step ends when each is Synced and Healthy and runs {name}'s images at their releases or later",
                    self.apps_name()
                )
            }
            STAGE_APPLY => format!(
                "{} applies {name} where it runs and reports each apply on ntfy's activity topic; the step ends at a report naming a commit that holds the change as applied",
                self.applier_name()
            ),
            STAGE_INSTALL => {
                let mut what = if self.tool.is_empty() {
                    name.clone()
                } else {
                    self.tool.clone()
                };
                if !self.tag.is_empty() {
                    what += &format!(" {}", self.tag);
                }
                let mut s = format!(
                    "{} installs {what} on this PC; the step ends when this PC's {INSTALLED_RECORD} lists it at that release or later. strip-owner reads no other PC's installs",
                    self.installer()
                );
                if !self.pcs.is_empty() {
                    s = format!(
                        "{} on each home PC the app's at-app.json targets (of shell-config-profile-home's machine/state.json) installs {what} and says so on ntfy's activity topic; \
a PC's word is that, or the release run's delivery job's line for it naming the app at the release (its cleanup lines aren't its result), or once the job ends, its run there finishing; \
the step ends when every targeted PC has installed it, a PC pipeline-templates' home-sync/checked-out.json lists as away not waited for, and a PC that failed holds it, told as Install failed, until it takes the release (AGT-81, AGT-84)",
                        self.installer()
                    );
                }
                if self.delivers {
                    s += &format!(
                        "; the release run's delivery job already ran {} on every targeted PC",
                        self.installer()
                    );
                }
                s
            }
            _ => String::new(),
        }
    }

    /// What installs the target's release on a home PC: at-update (AHT-231).
    pub fn installer(&self) -> &'static str {
        "at-update"
    }

    fn delivery_job(&self) -> &'static str {
        "pipeline-templates' release suite, job deliver"
    }

    /// What releasing the target does.
    fn releases(&self) -> String {
        let name = path_base(&self.repo);
        if self.delivers {
            return format!(
                "the release run on {name}'s main publishes its release, then runs {} on every home PC its at-app.json targets \
({}) and passes only once each targeted PC's {} has taken the release, a PC home-sync/checked-out.json lists as away excepted",
                self.installer(),
                self.delivery_job(),
                self.installer()
            );
        }
        format!(
            "the runs on {name}'s main publish a release carrying the change, or apply it, as each run's jobs report \
(their delivered output), or strip-owner starts its release workflow where only a start runs it; when they pass \
having released nothing of it, its main CI stands for its release; a failed run is carried only by a later run of \
its workflow, on a commit holding the change, that delivered it"
        )
    }

    /// What the target's finished step of stage did, as the delivered post's Claude rows
    /// say it.
    pub(crate) fn did(&self, stage: &str) -> String {
        let name = path_base(&self.repo);
        let pcs = if self.delivers {
            format!(
                ", then ran {} on every home PC its at-app.json targets ({}), \
passing only once each targeted PC's {} had taken it, a PC home-sync/checked-out.json lists as away excepted",
                self.installer(),
                self.delivery_job(),
                self.installer()
            )
        } else {
            String::new()
        };
        match stage {
            STAGE_RELEASE | STAGE_DOWNSTREAM => {
                let mut s = String::new();
                if !self.needs.is_empty() {
                    let (module, version, _) = needs(self);
                    s = format!("{name}'s main took up {} {version}; ", path_base(&module));
                }
                if !self.tag.is_empty() {
                    return format!("{s}{name}'s release run published {}{pcs}", self.tag);
                }
                if !self.unreleased.is_empty() {
                    return format!(
                        "{s}its run passed and made no release of it, so nothing of {name} is released or installed"
                    );
                }
                if !self.held.is_empty() && self.needs.is_empty() {
                    return format!(
                        "the run on {name}'s merge commit failed; strip-owner counted {} as its release, as running a commit that holds the change",
                        self.held
                    );
                }
                if self.delivered == "applied" && self.needs.is_empty() {
                    return format!(
                        "the tofu apply in the run on {name}'s merge commit applied it, as that run's job reported"
                    );
                }
                if self.delivered == "none" && self.needs.is_empty() {
                    return format!(
                        "the runs on {name}'s merge commit passed and reported nothing in the change to deliver"
                    );
                }
                format!(
                    "{s}the runs on {name}'s main passed without a release of it, so its main CI stands for its release"
                )
            }
            STAGE_CLUSTER => format!(
                "Argo CD ran {} Synced and Healthy at a commit holding the change",
                self.apps_name()
            ),
            STAGE_APPLY => format!(
                "{} reported on ntfy's activity topic applying a commit that holds the change",
                self.applier_name()
            ),
            STAGE_INSTALL => {
                if !self.pcs.is_empty() {
                    return format!(
                        "each targeted home PC's result, in the rows above, is its {}'s word on ntfy's activity topic or the release run's delivery job's line for it: installed, \
or checked out, which takes the release at that PC's next catch-up; every other targeted PC took it (AGT-84)",
                        self.installer()
                    );
                }
                let tool = if self.tool.is_empty() {
                    &name
                } else {
                    &self.tool
                };
                let mut s = format!(
                    "this PC's {INSTALLED_RECORD} listed {tool} at {} or later; strip-owner read no other PC's installs",
                    self.tag
                );
                if self.delivers {
                    s += ": the other targeted PCs, but any listed away, took it in the release run's delivery job";
                }
                s
            }
            _ => String::new(),
        }
    }

    /// The Claude rows a notice about the target's current step carries: what the step does
    /// and what follows it.
    pub fn facts(&self) -> Vec<[String; 2]> {
        vec![
            ["this step".to_string(), self.does()],
            ["then".to_string(), self.ahead()],
        ]
    }

    /// What follows the target's current step, in order, ending at the delivered post.
    pub fn ahead(&self) -> String {
        let name = path_base(&self.repo);
        let stage = self.waiting().stage;
        if stage.is_empty() {
            return String::new();
        }
        let mut steps: Vec<String> = Vec::new();
        if stage == STAGE_DOWNSTREAM || stage == STAGE_RELEASE {
            steps.push("any repo whose go.mod requires its Go module takes the release up, each followed the same way".to_string());
        }
        if stage != STAGE_CLUSTER && stage != STAGE_APPLY && stage != STAGE_INSTALL {
            if !self.apps.is_empty() {
                steps.push(format!(
                    "{} rolling it out on the cluster",
                    self.apps_name()
                ));
            } else {
                steps.push(format!(
                    "the cluster's Argo CD apps built from {name}, if any, rolling it out"
                ));
            }
        }
        if stage != STAGE_APPLY && stage != STAGE_INSTALL {
            if !self.applier.is_empty() {
                steps.push(format!("{} applying it", self.applier));
            } else {
                steps.push(format!("what applies {name} where it runs, if anything does (homesvc on the NAS, or the applier its fleet entry names), applying it"));
            }
        }
        if stage != STAGE_INSTALL {
            steps.push(format!(
                "{} installing it on each home PC its at-app.json targets, where it is an app",
                self.installer()
            ));
        }
        steps.push("Release complete, once every repo the change reaches is done".to_string());
        steps.join("; then ")
    }

    /// The Argo CD apps built from its repo, by name while there are two or fewer.
    pub(crate) fn apps_name(&self) -> String {
        if self.apps.len() <= 2 {
            return self.apps.join(" and ");
        }
        format!("{}'s {} apps", path_base(&self.repo), self.apps.len())
    }

    /// The steps the target finished. A delivery followed before steps were kept has none
    /// recorded, so its steps are read from what it reached, untimed.
    pub(crate) fn steps_done(&self) -> Vec<StepDone> {
        if !self.steps.is_empty() {
            return self.steps.clone();
        }
        let mut steps = Vec::new();
        if self.released && (!self.tag.is_empty() || !self.unreleased.is_empty()) {
            let stage = if self.needs.is_empty() {
                STAGE_RELEASE
            } else {
                STAGE_DOWNSTREAM
            };
            steps.push(StepDone::new(stage, 0, 0));
        }
        if self.deployed && !self.apps.is_empty() {
            steps.push(StepDone::new(STAGE_CLUSTER, 0, 0));
        }
        if self.applied && !self.applied_commit.is_empty() {
            steps.push(StepDone::new(STAGE_APPLY, 0, 0));
        }
        if self.done && !self.tool.is_empty() {
            steps.push(StepDone::new(STAGE_INSTALL, 0, 0));
        }
        steps
    }
}

go_struct! {
    /// A merged PR's way to delivered.
    pub struct Delivery as "records.Delivery" {
        #[serde(skip_serializing_if = "Vec::is_empty")]
        pub targets: Vec<Target> = "targets" as "[]records.Target",
        #[serde(skip_serializing_if = "omit::bool")]
        pub done: bool = "done" as "bool",
        /// A GitHub merge's Terraform apply passed.
        #[serde(skip_serializing_if = "omit::bool")]
        pub applied: bool = "applied" as "bool",
        /// The work package the PR's description links, read once it is delivered.
        #[serde(skip_serializing_if = "String::is_empty")]
        pub ticket: String = "ticket" as "string",
        /// Delivered without waking its session, which hadn't chosen to continue (AGT-83,
        /// ATC-295).
        #[serde(skip_serializing_if = "omit::bool")]
        pub quiet: bool = "quiet" as "bool",
        /// Its session chose to go on after landing (ATC-295): it is woken once its PRs
        /// have all landed, and the work package is left open. The post says so.
        #[serde(skip_serializing_if = "omit::bool")]
        pub continues: bool = "continues" as "bool",
    }
}

/// The post's row for a session that chose to go on after landing: it is woken, and the
/// work package, if the PR links one, stays open for it.
fn continues_row(ticket: bool) -> &'static str {
    if ticket {
        "session woken once its PRs land; ticket left open"
    } else {
        "session woken once its PRs land"
    }
}

impl Delivery {
    /// The delivery is still being followed.
    pub fn open(&self) -> bool {
        !self.done
    }

    /// The step the delivery is named by: the first that is late, else the first waited
    /// for; none when it waits for none.
    fn current(&self) -> Option<(&Target, Waiting)> {
        for late in [true, false] {
            for t in &self.targets {
                let w = t.waiting();
                if !w.doing.is_empty() && (!late || t.late > 0) {
                    return Some((t, w));
                }
            }
        }
        None
    }

    /// What it waits for, with its usual seconds when known.
    pub fn doing(&self, usual: Usual) -> String {
        let Some((t, w)) = self.current() else {
            return "delivering".to_string();
        };
        let mut doing = w.doing;
        let took_ = usual(&t.repo, w.stage);
        if took_ > 0 {
            doing += &format!(" · usually {}", took(took_));
        }
        doing
    }

    /// The stage of what it waits for, "" when it waits for none.
    pub fn stage(&self) -> String {
        self.current()
            .map(|(_, w)| w.stage.to_string())
            .unwrap_or_default()
    }

    /// What it waits for as the strip draws it: its step, the step's subject, the step's
    /// usual seconds, and the limit it is late past; all empty when it waits for none.
    pub fn now(&self, usual: Usual) -> (String, String, i64, i64) {
        match self.current() {
            None => (String::new(), String::new(), 0, 0),
            Some((t, w)) => (
                w.step.to_string(),
                w.subject,
                usual(&t.repo, w.stage),
                t.late,
            ),
        }
    }

    /// The step Now names, as step_key names it done, "" with none waiting.
    pub(crate) fn now_key(&self) -> String {
        match self.current() {
            None => String::new(),
            Some((t, w)) => crate::holdpost::step_key(w.stage, &t.repo),
        }
    }

    /// What the session hears when the delivery is done (ATC-155): the releases, the PR and
    /// its work package, then each step's time, then what each step did, for Claude.
    pub fn post(&self, n: &Note, usual: Usual, now: &Time) -> String {
        let mut about = self.carried(n);
        let pr = if n.title.is_empty() {
            n.url.clone()
        } else {
            format!(
                "[{}]({})",
                table_cell(&link_text(&cut_width(&n.title, crate::PR_TITLE_WIDTH))),
                n.url
            )
        };
        let what = if n.commit() { "commit" } else { "PR" };
        about.push([what.to_string(), pr]);
        if !self.ticket.is_empty() {
            about.push([
                "ticket".to_string(),
                format!("[{}]({})", path_base(&self.ticket), self.ticket),
            ]);
        }
        if self.continues {
            // The session chose to go on after landing (ATC-295), which Nelson sees here.
            about.push([
                "continues".to_string(),
                continues_row(!self.ticket.is_empty()).to_string(),
            ]);
        }

        struct Row {
            step: String,
            at: i64,
            took: i64,
            usual: i64,
        }
        let row = |step: &str, at: i64, took: i64, usual: i64| Row {
            step: step.to_string(),
            at,
            took,
            usual,
        };
        let mut rows: Vec<Row> = Vec::new();
        if n.opened > 0 {
            rows.push(row("opened", n.opened, 0, 0));
        }
        if n.ci_started > 0 && n.ci_finished > n.ci_started {
            rows.push(row(
                "CI",
                n.ci_finished,
                n.ci_finished - n.ci_started,
                usual(&n.repo, STAGE_CI),
            ));
        }
        if n.merged > 0 {
            let took_ = if n.opened > 0 && n.merged > n.opened {
                n.merged - n.opened
            } else {
                0
            };
            if n.commit() {
                rows.push(row("committed", n.merged, 0, 0));
            } else {
                rows.push(row("merged", n.merged, took_, usual(&n.repo, WHOLE_PR)));
            }
        }
        let merged = rows.len();
        let mut does: Vec<(String, String)> = Vec::new();
        for t in &self.targets {
            let name = path_base(&t.repo);
            for s in t.steps_done() {
                let mut r = row("", s.at, s.took, usual(&t.repo, &s.stage));
                match s.stage.as_str() {
                    STAGE_RELEASE | STAGE_DOWNSTREAM => {
                        r.step = format!("release {name}");
                        if t.needs.is_empty() && t.tag.is_empty() && t.unreleased.is_empty() {
                            r.step = format!("main CI {name}");
                        }
                        if t.needs.is_empty()
                            && n.release_started > 0
                            && n.released > n.release_started
                        {
                            r.at = n.released;
                            r.took = n.released - n.release_started;
                            r.usual = usual(&t.repo, STAGE_RELEASE);
                        }
                    }
                    STAGE_CLUSTER => r.step = format!("cluster {}", t.apps_name()),
                    STAGE_APPLY => r.step = format!("{} {name}", t.applier_name()),
                    STAGE_INSTALL => r.step = format!("install {}", t.tool),
                    _ => continue,
                }
                let did = t.did(&s.stage);
                match does.iter_mut().find(|(k, _)| *k == r.step) {
                    Some(d) => d.1 = did,
                    None => does.push((r.step.clone(), did)),
                }
                rows.push(r);
            }
        }
        rows[merged..].sort_by_key(|r| r.at);
        let last = self.last();
        if last > n.merged && n.merged > 0 {
            rows.push(row("complete", last, last - n.merged, 0));
        }

        let mut b = String::new();
        b.push_str("**Release complete**\n\n");
        b.push_str("| | |\n|---|---|\n");
        for a in &about {
            b.push_str(&format!("| {} | {} |\n", a[0], a[1]));
        }
        b.push_str("\n<!-- side-by-side -->\n\n| step | at | took | usual |\n|---|---|---|---|\n");
        for r in &rows {
            let at = if r.at > 0 {
                clock_at(r.at, now)
            } else {
                String::new()
            };
            let tk = if r.took > 0 {
                took(r.took)
            } else {
                String::new()
            };
            let us = if r.usual > 0 && r.took > 0 {
                took(r.usual)
            } else {
                String::new()
            };
            b.push_str(&format!("| {} | {at} | {tk} | {us} |\n", r.step));
        }
        let mut facts: Vec<[String; 2]> = Vec::new();
        for r in &rows {
            let did = does
                .iter()
                .find(|(k, _)| *k == r.step)
                .map(|(_, d)| d.as_str())
                .unwrap_or_default();
            add_row(&mut facts, &r.step, &plain(did));
        }
        // Why a PC failed, as it said, which the post's row for it leaves out (SO-12).
        for t in &self.targets {
            for r in &t.pcs {
                for f in r.failure() {
                    add_row(&mut facts, &f[0], &f[1]);
                }
            }
        }
        if !facts.is_empty() {
            b.push_str(&format!("\n{FOR_CLAUDE}\n\n"));
            table(&mut b, &facts);
        }
        b.trim_end_matches('\n').to_string()
    }

    /// What carries the change, as the delivered post's rows key it.
    pub fn carried(&self, n: &Note) -> Vec<[String; 2]> {
        let mut about: Vec<[String; 2]> = Vec::new();
        let released = self.targets.iter().any(|t| !t.tag.is_empty());
        let row = |k: &str, v: String| [k.to_string(), v];
        for t in &self.targets {
            let name = path_base(&t.repo);
            if !t.tag.is_empty() && !t.release_url.is_empty() {
                about.push(row(
                    "release",
                    format!("{name} [{}]({})", t.tag, t.release_url),
                ));
            } else if !t.tag.is_empty() {
                about.push(row("release", format!("{name} {}", t.tag)));
            } else if !t.unreleased.is_empty() {
                about.push(row(
                    "release",
                    format!("{name}: none ([run]({}))", t.unreleased),
                ));
            } else if !t.applied_commit.is_empty() {
                // The applier and the commit it runs, linked, by what it did rather than its
                // hash (SO-12).
                let mut applied = "applied".to_string();
                if !n.host.is_empty() {
                    applied = format!(
                        "[applied](https://{}/{}/commit/{})",
                        n.host, t.repo, t.applied_commit
                    );
                }
                about.push(row(&t.applier_name(), format!("{name} {applied}")));
            } else if t.needs.is_empty() && !n.release_run.is_empty() && !t.held.is_empty() {
                // Which later run carried it, by its page and commit, is the Claude row's.
                about.push(row(
                    "main CI",
                    format!(
                        "{name} [failed]({}), a later run carried the change",
                        n.release_run
                    ),
                ));
            } else if t.needs.is_empty() && t.delivered == "applied" && !t.delivered_run.is_empty()
            {
                // A run that applied the change says so, linked to the run whose job applied it (SO-4).
                about.push(row(
                    "main CI",
                    format!("{name} [applied]({})", t.delivered_run),
                ));
            } else if t.needs.is_empty() && t.delivered == "none" && !t.delivered_run.is_empty() {
                about.push(row(
                    "main CI",
                    format!("{name} [passed]({}), nothing to deliver", t.delivered_run),
                ));
            } else if t.needs.is_empty() && !n.release_run.is_empty() {
                about.push(row(
                    "main CI",
                    format!("{name} [passed]({})", n.release_run),
                ));
            } else if !self.applied && !released {
                about.push(row("release", format!("{name}: none")));
            }
        }
        if self.applied {
            about.push(row("apply", "passed".to_string()));
        }
        for t in &self.targets {
            for r in &t.pcs {
                about.push([r.name.clone(), r.result(&t.tool)]);
            }
        }
        about
    }

    /// When the delivery's last step finished, 0 when none is recorded.
    fn last(&self) -> i64 {
        self.targets
            .iter()
            .flat_map(|t| t.steps.iter().map(|s| s.at))
            .fold(0, i64::max)
    }
}

// The phases of a PR handed over, as at-claude's "Waiting on …" row names them (AGT-48).
pub const PHASE_CI: &str = "CI";
pub const PHASE_MERGE: &str = "merge";
pub const PHASE_MAIN_CI: &str = "main CI";
pub const PHASE_DELIVERY: &str = "delivery";

/// Go's `ClockAt`: a moment as the post says it, the time of day, with the date on a day
/// other than now's, both in now's zone.
pub fn clock_at(at: i64, now: &Time) -> String {
    let t = Time::unix(at, 0).in_zone(now.zone().clone());
    if t.year_day() == now.year_day() && t.year() == now.year() {
        return t.format("3:04 PM");
    }
    t.format("Jan 2 3:04 PM")
}

/// Go's `Took`: seconds as the strip says them, `45s`, `12m`, `1h05m`. The duration's
/// nanoseconds wrap past int64 as Go's multiplication does.
pub fn took(seconds: i64) -> String {
    let d = Duration(seconds) * Duration::SECOND.0;
    if d < Duration::MINUTE {
        return format!("{seconds}s");
    }
    if d < Duration::HOUR {
        return format!("{}m", d.round(Duration::MINUTE).minutes() as i64);
    }
    format!("{}h{:02}m", d.hours() as i64, d.minutes() as i64 % 60)
}
