//! deliver_test.go, carried over.

use crate::*;

fn none(_: &str, _: &str) -> i64 {
    0
}

/// now at the Unix second `s` in the PC's zone, as Go's `time.Unix(s, 0)` is.
fn at(s: i64) -> gotime::Time {
    gotime::Time::unix(s, 0).local()
}

// Of a delivery's steps, the strip names a late one, with the limit it passed, wherever it
// is in the delivery (AGT-83); the hold's words and live row name the same step.
#[test]
fn now_names_the_late_step() {
    let mut d = Delivery {
        targets: vec![
            Target {
                repo: "o/tool".into(),
                released: true,
                deployed: true,
                applied: true,
                tool: "tool".into(),
                tag: "v1".into(),
                ..Target::default()
            },
            Target {
                repo: "o/home".into(),
                needs: "o/tool v1".into(),
                late: 1800,
                ..Target::default()
            },
        ],
        ..Delivery::default()
    };
    let (step, subject, _, late) = d.now(&none);
    assert!(
        step == STEP_TAKING && subject == "home ← tool v1" && late == 1800,
        "{step} {subject} {late}"
    );
    let (doing, stage, key) = (d.doing(&none), d.stage(), d.now_key());
    assert!(
        doing == "home taking tool v1"
            && stage == STAGE_DOWNSTREAM
            && key == crate::holdpost::step_key(STAGE_DOWNSTREAM, "o/home"),
        "{doing} {stage} {key}"
    );
    d.targets[1].late = 0;
    let (step, _, _, late) = d.now(&none);
    assert!(step == STEP_INSTALLING && late == 0, "{step} {late}");
}

// A release run that runs at-update on every PC it targets says so, in the notice of a step
// on the way and in the delivered post (AHT-221).
#[test]
fn an_app_release_says_it_reaches_every_targeted_pc() {
    let releasing = Target {
        repo: "o/at-home-tools".into(),
        delivers: true,
        job: JOB_DELIVER.into(),
        ..Target::default()
    };
    let does = releasing.does();
    assert!(
        does.contains("then runs at-update on every home PC its at-app.json targets"),
        "{does}"
    );
    let kept = Target {
        repo: "o/at-home-tools".into(),
        delivers: true,
        ..Target::default()
    }
    .does();
    assert!(
        kept.contains("then runs at-update on every home PC its at-app.json targets (pipeline-templates' release suite, job deliver)")
            && !kept.contains("home-sync installing"),
        "{kept}"
    );
    assert!(
        does.contains("(pipeline-templates' release suite, job deliver)"),
        "{does}"
    );
    let then = releasing.ahead();
    assert!(
        then.contains("at-update installing it on each home PC its at-app.json targets")
            && then.ends_with("Release complete, once every repo the change reaches is done"),
        "{then}"
    );
    let mut installing = Target {
        repo: "o/at-home-tools".into(),
        delivers: true,
        job: JOB_DELIVER.into(),
        released: true,
        followed: true,
        deployed: true,
        applied: true,
        tool: "at-home-tools".into(),
        tag: "v1.0.507".into(),
        ..Target::default()
    };
    let does = installing.does();
    assert!(
        does.contains("at-update installs at-home-tools v1.0.507 on this PC")
            && does.contains("strip-owner reads no other PC's installs"),
        "{does}"
    );
    assert_eq!(
        installing.ahead(),
        "Release complete, once every repo the change reaches is done"
    );
    installing.pcs = vec![
        PCResult {
            name: "nelsonpc".into(),
            ..PCResult::default()
        },
        PCResult {
            name: "upstairspc".into(),
            version: "v1.0.507".into(),
            ..PCResult::default()
        },
    ];
    let does = installing.does();
    assert!(does.contains("at-update on each home PC the app's at-app.json targets (of shell-config-profile-home's machine/state.json) installs at-home-tools v1.0.507"), "{does}");
    let did = installing.did(STAGE_INSTALL);
    assert!(
        did.contains("each targeted home PC's result, in the rows above"),
        "{did}"
    );

    let n = Note {
        repo: "o/at-home-tools".into(),
        url: "https://pr/7".into(),
        merged: 100,
        ..Note::default()
    };
    let d = Delivery {
        done: true,
        targets: vec![Target {
            repo: "o/at-home-tools".into(),
            delivers: true,
            job: JOB_DELIVER.into(),
            tag: "v1.0.507".into(),
            tool: "at-home-tools".into(),
            released: true,
            done: true,
            steps: vec![
                StepDone::new(STAGE_RELEASE, 200, 100),
                StepDone::new(STAGE_INSTALL, 300, 100),
            ],
            ..Target::default()
        }],
        ..Delivery::default()
    };
    let post = d.post(&n, &none, &at(400));
    let for_claude = gostr::cut(&post, FOR_CLAUDE).1;
    for want in [
        "| release at-home-tools | at-home-tools's release run published v1.0.507, then ran at-update on every home PC its at-app.json targets",
        "| install at-home-tools | this PC's %LOCALAPPDATA%\\\\at-update\\\\tools.json (at-update's record) listed at-home-tools at v1.0.507 or later; strip-owner read no other PC's installs: the other targeted PCs, but any listed away, took it in the release run's delivery job |",
    ] {
        assert!(for_claude.contains(want), "{for_claude:?} lacks {want:?}");
    }
}

// A repo on pipeline-templates' suites takes a release up by merge-queue's bump on its main,
// which strip-owner starts nothing for (MQ-8).
#[test]
fn a_take_up_says_who_bumps_main() {
    let mut queued = Target {
        repo: "o/pr".into(),
        needs: "forgejo.romaine.life/o/strip-protocol v0.1.5".into(),
        queue_bumps: true,
        ..Target::default()
    };
    let does = queued.does();
    assert!(
        does.starts_with("merge-queue writes pr's dependency bump to strip-protocol v0.1.5 onto its main as one commit once that release is tagged, or says on the PR it landed why it couldn't; strip-owner reads pr's main on each look, which a push there brings, until its go.mod requires strip-protocol v0.1.5 or newer; then the runs on pr's main")
            && !does.contains("take-up run"),
        "{does}"
    );
    assert_eq!(queued.facts()[0][1], does);
    let commit = "a".repeat(40);
    queued.needs = format!("github.com/o/lib {commit}");
    assert_eq!(queued.step().0, "pr taking lib aaaaaaa");
    assert!(
        queued
            .does()
            .starts_with("merge-queue writes pr's dependency bump to lib aaaaaaa onto its main")
    );
    let mut off = Target {
        repo: "o/tool".into(),
        needs: "forgejo.romaine.life/o/strip-protocol v1.2.34".into(),
        ..Target::default()
    };
    let does = off.does();
    assert!(does.starts_with("tool's take-up run opens a PR moving its go.mod to strip-protocol v1.2.34, which Forgejo's scheduled merge lands on its main; then "), "{does}");
    off.needs = format!("github.com/o/lib {commit}");
    assert_eq!(off.step().0, "Forgejo copying lib aaaaaaa");
    let does = off.does();
    assert!(does.starts_with("Forgejo's copy of github.com/o/lib has to hold commit aaaaaaa before strip-owner starts tool's take-up; then tool's take-up run opens a PR"), "{does}");
    let kept: Target = gojson::unmarshal(br#"{"repo":"o/tool","needs":"m v1","since":1}"#).unwrap();
    assert!(!kept.queue_bumps);
    let b = String::from_utf8(
        gojson::marshal(&Target {
            repo: "o/tool".into(),
            ..Target::default()
        })
        .unwrap(),
    )
    .unwrap();
    assert!(!b.contains("queueBumps"), "{b}");
}

// A run on the merge commit that failed is never called passed (SO-4), and the later run that
// carried it is the Claude rows' (SO-12).
#[test]
fn a_failed_main_run_is_never_called_passed() {
    let run = "https://forgejo/o/infra-bootstrap/actions/runs/485";
    let stood_in = "release.yml's run https://forgejo/o/infra-bootstrap/actions/runs/486 on 4f2a9c1, which delivered";
    let mut n = Note {
        repo: "o/infra-bootstrap".into(),
        url: "https://pr/63".into(),
        merged: 100,
        release: CHECK_FAILED.into(),
        release_run: run.into(),
        ..Note::default()
    };
    let held = Delivery {
        done: true,
        targets: vec![Target {
            repo: "o/infra-bootstrap".into(),
            held: stood_in.into(),
            released: true,
            followed: true,
            deployed: true,
            applied: true,
            done: true,
            steps: vec![StepDone::new(STAGE_RELEASE, 200, 100)],
            ..Target::default()
        }],
        ..Delivery::default()
    };
    let post = held.post(&n, &none, &at(400));
    for want in [
        format!("| main CI | infra-bootstrap [failed]({run}), a later run carried the change |"),
        format!(
            "| main CI infra-bootstrap | the run on infra-bootstrap's merge commit failed; strip-owner counted {stood_in} as its release"
        ),
    ] {
        assert!(post.contains(&want), "{post:?} lacks {want:?}");
    }
    assert!(!post.contains("passed"), "{post}");

    n.release = CHECK_PASSED.into();
    let mut passed = held.clone();
    passed.targets[0].held = String::new();
    let post = passed.post(&n, &none, &at(400));
    assert!(
        post.contains(&format!("| main CI | infra-bootstrap [passed]({run}) |")),
        "{post}"
    );
}

#[test]
fn took_is_said_as_go_says_it() {
    for (s, want) in [
        (0, "0s"),
        (59, "59s"),
        (60, "1m"),
        (89, "1m"),
        (90, "2m"),
        (3599, "60m"),
        (3600, "1h00m"),
        (3725, "1h02m"),
        (-5, "-5s"),
        (3540, "59m"),
        (3570, "60m"),
        (3630, "1h00m"),
        // Go 1.26.4's answers where the nanoseconds wrap past int64, as Go's
        // multiplication wraps them.
        (i64::MAX, "9223372036854775807s"),
        (i64::MIN, "-9223372036854775808s"),
        (9_223_372_036, "2562047h47m"),
        (9_223_372_037, "9223372037s"),
        (9_223_372_096, "9223372096s"),
    ] {
        assert_eq!(crate::took(s), want, "{s}");
    }
}

// A session that chose to go on after landing is said in the post's table, which Nelson
// reads in its wake; any other post says nothing of it (ATC-295).
#[test]
fn the_post_says_the_session_continues() {
    let n = Note {
        repo: "o/r".into(),
        url: "https://pr/9".into(),
        merged: 100,
        ..Note::default()
    };
    let mut d = Delivery {
        done: true,
        ticket: "https://op/wp/ATC-295".into(),
        continues: true,
        ..Delivery::default()
    };
    let post = d.post(&n, &none, &at(400));
    assert!(
        post.contains("| continues | session woken once its PRs land; ticket left open |"),
        "{post:?} doesn't say the session continues"
    );
    d.ticket = String::new();
    let post = d.post(&n, &none, &at(400));
    assert!(
        post.contains("| continues | session woken once its PRs land |"),
        "{post:?} doesn't say the session continues"
    );
    d.continues = false;
    let post = d.post(&n, &none, &at(400));
    assert!(
        !post.contains("continues"),
        "{post:?} says a session continues that didn't choose to"
    );
}

// The delivered post says a PC failed and leaves why to its Claude rows, as at-update said
// it, and names an applied commit by what it did, linked, not by its hash (SO-12).
#[test]
fn the_delivered_post_says_what_happened_in_its_own_words() {
    let n = Note {
        repo: "o/tool".into(),
        host: "forgejo.example".into(),
        url: "https://pr/9".into(),
        title: "Make it".into(),
        merged: 100,
        ..Note::default()
    };
    let d = Delivery {
        done: true,
        targets: vec![
            Target {
                repo: "o/tool".into(),
                tag: "v1.0.2".into(),
                release_url: "https://rel".into(),
                tool: "tool".into(),
                released: true,
                done: true,
                pcs: vec![
                    PCResult {
                        name: "nelsonpc".into(),
                        version: "v1.0.2".into(),
                        ..PCResult::default()
                    },
                    PCResult {
                        name: "upstairspc".into(),
                        failed:
                            r"Copy-Item: access denied: C:\Program Files\tool.exe (exit status 1)"
                                .to_string()
                                + "\nmore",
                        ..PCResult::default()
                    },
                ],
                steps: vec![StepDone::new(STAGE_RELEASE, 200, 100)],
                ..Target::default()
            },
            Target {
                repo: "o/nas-backup".into(),
                applier: "homesvc/nas".into(),
                applied_commit: "4f2a9c1e0b7d55aa".into(),
                released: true,
                deployed: true,
                applied: true,
                done: true,
                steps: vec![StepDone::new(STAGE_APPLY, 300, 0)],
                ..Target::default()
            },
        ],
        ..Delivery::default()
    };
    let post = d.post(&n, &none, &at(400));
    for want in [
        "| upstairspc | tool: failed |",
        "| homesvc/nas | nas-backup [applied](https://forgejo.example/o/nas-backup/commit/4f2a9c1e0b7d55aa) |",
        r"| upstairspc failed | Copy-Item: access denied: C:\\Program Files\\tool.exe (exit status 1) |",
    ] {
        assert!(post.contains(want), "{post:?} lacks {want:?}");
    }
    assert!(
        !d.carried(&n).iter().any(|r| r[1].contains("access denied")),
        "a PC's failure in the rows a remote wait shows"
    );
}
