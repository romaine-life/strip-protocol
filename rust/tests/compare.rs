//! The crate side by side with the Go package (ATT-100). The Go's compare test
//! (compare/compare_test.go) writes its cases and answers into `CMP_DIR`; this runs each case
//! through the Rust, prints how many it compared and every difference, and fails on any.
//! With no `CMP_DIR` it returns at once, so `cargo test` passes over it. The README says how
//! to run it.

use gojson::go_struct;
use serde_json::Value;
use strip_protocol::*;

fn usual(repo: &str, stage: &str) -> i64 {
    ((repo.len() * 31 + stage.len() * 17) % 5) as i64 * 45
}

fn js<T: serde::Serialize + ?Sized>(v: &T) -> String {
    match gojson::marshal(v) {
        Ok(b) => String::from_utf8(b).unwrap(),
        Err(e) => format!("error: {e}"),
    }
}

/// A list as Go writes a function's answer: null where it returned none.
fn jsv<T: serde::Serialize>(v: &[T]) -> String {
    if v.is_empty() {
        return "null".to_string();
    }
    js(v)
}

fn de<T: gojson::Decode + Default + Send>(v: &Value) -> T {
    gojson::unmarshal(&serde_json::to_vec(v).unwrap()).unwrap_or_else(|e| panic!("{e}: {v}"))
}

fn at(s: i64) -> jiff::Zoned {
    gotime::unix_local(s)
}

go_struct! {
    struct DeliveryIn as "compare.deliveryIn" {
        pub n: Note = "n" as "records.Note",
        pub d: Delivery = "d" as "records.Delivery",
        pub now: i64 = "now" as "int64",
    }
}

go_struct! {
    struct HoldIn as "compare.holdIn" {
        pub n: Note = "n" as "records.Note",
        pub d: Delivery = "d" as "records.Delivery",
        pub ci: Option<CILoad> = "ci" as "*records.CILoad",
        pub hide: bool = "hide" as "bool",
        pub now: i64 = "now" as "int64",
        pub last: Note = "last" as "records.Note",
        pub last_d: Delivery = "lastD" as "records.Delivery",
    }
}

go_struct! {
    struct LoadIn as "compare.loadIn" {
        pub l: CILoad = "l" as "records.CILoad",
        pub checks: Vec<Check> = "checks" as "[]records.Check",
        pub now: i64 = "now" as "int64",
        pub jobs: Vec<CIJob> = "jobs" as "[]records.CIJob",
        pub queue: Vec<QueuedPR> = "queue" as "[]records.QueuedPR",
        pub job: JobEvent = "job" as "records.JobEvent",
        pub repo: String = "repo" as "string",
        pub run: i64 = "run" as "int",
        pub q: QueuedPR = "q" as "records.QueuedPR",
        pub runners: Vec<CIRunner> = "runners" as "[]records.CIRunner",
        pub labels: Vec<String> = "labels" as "[]string",
        pub runs_on: Vec<String> = "runsOn" as "[]string",
    }
}

go_struct! {
    struct ApplyIn as "compare.applyIn" {
        pub n: Note = "n" as "records.Note",
        pub j: JobEvent = "j" as "records.JobEvent",
        pub at: i64 = "at" as "int64",
    }
}

go_struct! {
    struct NoticeIn as "compare.noticeIn" {
        pub head: String = "Head" as "string",
        pub title: String = "Title" as "string",
        pub url: String = "URL" as "string",
        pub headed: bool = "Headed" as "bool",
        pub ops: Vec<Vec<String>> = "Ops" as "[][3]string",
        pub with: Vec<Vec<String>> = "With" as "[][2]string",
    }
}

fn b(v: bool) -> String {
    v.to_string()
}

/// The Rust's answers to one case, in the order the Go wrote its own.
fn answer(op: &str, input: &Value) -> Vec<String> {
    match op {
        "note" => {
            let n: Note = de(input);
            let (s, d, settled) = ci_state(&n);
            vec![
                n.key(),
                b(n.commit()),
                n.ref_(),
                b(n.done()),
                b(n.releasing()),
                b(n.running()),
                n.phase().to_string(),
                n.cell(),
                hold_heading(&n),
                pr_link(&n),
                head_title(&n),
                remote_holding(&n),
                s,
                d,
                b(settled),
                jsv(&finished(&n)),
                js(&n),
            ]
        }
        "target" => {
            let t: Target = de(input);
            let (doing, stage) = t.step();
            let facts: Vec<Vec<String>> = t.facts().into_iter().map(|f| f.to_vec()).collect();
            vec![doing, stage, t.does(), t.ahead(), js(&facts), js(&t)]
        }
        "delivery" => {
            let i: DeliveryIn = de(input);
            let (step, subject, took, late) = i.d.now(&usual);
            let carried: Vec<Vec<String>> =
                i.d.carried(&i.n).into_iter().map(|f| f.to_vec()).collect();
            vec![
                i.d.doing(&usual),
                i.d.stage(),
                step,
                subject,
                took.to_string(),
                late.to_string(),
                i.d.post(&i.n, &usual, &at(i.now)),
                jsv(&carried),
                b(i.d.open()),
                js(&i.d),
            ]
        }
        "hold" => {
            let i: HoldIn = de(input);
            let hide = |c: &Check| c.name.contains("skip");
            let hide: Option<&dyn Fn(&Check) -> bool> = if i.hide { Some(&hide) } else { None };
            vec![
                headed_hold_post(
                    &hold_heading(&i.n),
                    &i.n,
                    &i.d,
                    i.ci.as_ref(),
                    &usual,
                    hide,
                    &at(i.now),
                ),
                jsv(&steps_to_come(&i.n, &i.d, &i.last, &i.last_d, &usual)),
            ]
        }
        "ciload" => {
            let i: LoadIn = de(input);
            let place = i.l.place(&i.checks);
            let place_js = match &place {
                Some(p) => format!(
                    r#"{{"Platform":{},"Since":{},"Ahead":{},"Running":{},"Offline":{},"NoRunner":{}}}"#,
                    js(&p.platform),
                    p.since,
                    p.ahead,
                    p.running,
                    p.offline,
                    p.no_runner
                ),
                None => r#"{"Platform":"","Since":0,"Ahead":0,"Running":0,"Offline":0,"NoRunner":false}"#.to_string(),
            };
            let (running, waiting) = i.l.count();
            let mut known: Vec<String> =
                i.l.known()
                    .iter()
                    .map(|(k, v)| format!("{k}={v}"))
                    .collect();
            known.sort();
            let runs: Vec<String> = i.l.jobs.iter().map(|j| j.run().to_string()).collect();
            vec![
                place_js,
                b(place.is_some()),
                i.l.stalled().to_string(),
                format!("{running} {waiting}"),
                i.l.oldest_wait().to_string(),
                b(i.l.busy()),
                js(&i.l.next(i.now, &i.jobs, &i.queue)),
                known.join(","),
                js(&i.l.with_job(&i.repo, &i.job, i.now)),
                js(&i.l.without_run(&i.repo, i.run)),
                js(&i.l.with_queued(&i.q)),
                js(&i.l.without_queued(&i.q.url)),
                js(&i.l.with_runners(i.now, &i.runners)),
                runs.join(","),
                platform_of(&i.labels),
                b(takes(&i.labels, &i.runs_on)),
            ]
        }
        "apply" => {
            let i: ApplyIn = de(input);
            let (got, ok) = apply_job(&i.n, &i.j, i.at);
            vec![js(&got), b(ok), job_path(&i.j.url)]
        }
        "notice" => notice(input),
        "took" => vec![took(input.as_i64().unwrap())],
        "clock" => {
            let a = input.as_array().unwrap();
            vec![clock_at(
                a[0].as_i64().unwrap(),
                &at(a[1].as_i64().unwrap()),
            )]
        }
        "approval" => {
            let a: ApprovalRequest = de(input);
            vec![a.check().err().unwrap_or_default()]
        }
        "decode" => {
            let doc = input.as_str().unwrap().as_bytes();
            let mut out = Vec::new();
            fn one<T: gojson::Decode + Default + Send + serde::Serialize>(
                doc: &[u8],
                out: &mut Vec<String>,
            ) {
                let mut t = T::default();
                out.push(
                    gojson::unmarshal_into(doc, &mut t)
                        .err()
                        .map(|e| e.to_string())
                        .unwrap_or_default(),
                );
                out.push(js(&t));
            }
            one::<Note>(doc, &mut out);
            one::<Target>(doc, &mut out);
            one::<Delivery>(doc, &mut out);
            one::<CILoad>(doc, &mut out);
            one::<Conversation>(doc, &mut out);
            out
        }
        "job" => {
            let doc = input.as_str().unwrap().as_bytes();
            let mut j = JobEvent::default();
            let err = gojson::unmarshal_into(doc, &mut j)
                .err()
                .map(|e| e.to_string())
                .unwrap_or_default();
            vec![err, js(&j), j.delivered().to_string()]
        }
        "conversation" => {
            let c: Conversation = de(input);
            vec![
                js(&c),
                js(&SaveRequest {
                    id: "c1".into(),
                    version: c.version,
                    state: c.state.clone(),
                }),
                js(&WaitRequest {
                    repo: "o/r".into(),
                    seq: 1 << 63,
                    seconds: 60,
                }),
                js(&Mark {
                    seq: 7,
                    listening: true,
                }),
                js(&ConversationRef {
                    id: "i".into(),
                    session: "s".into(),
                }),
            ]
        }
        "path" => {
            let elems: Vec<String> = de(input);
            let refs: Vec<&str> = elems.iter().map(String::as_str).collect();
            let first = refs.first().copied().unwrap_or("");
            vec![
                gopath::join(&refs),
                gopath::clean(first),
                gopath::ext(first).to_string(),
                b(gopath::is_abs(first)),
                gopath::dir(first),
            ]
        }
        _ => panic!("no op {op}"),
    }
}

/// The notice the Go built from its ops, built the same way here.
fn notice(input: &Value) -> Vec<String> {
    let i: NoticeIn = de(input);
    let mut x = if i.headed {
        Notice::headed(&i.head)
    } else {
        new_notice(&i.head, &i.title, &i.url)
    };
    for op in &i.ops {
        x = match op[0].as_str() {
            "row" => x.row(&op[1], &op[2]),
            "text" => x.text(&op[1], &op[2]),
            "claude" => x.claude(&op[1], &op[2]),
            "link" => x.row(&op[1], &link(&op[2], &i.url)),
            "code" => x.claude(&op[1], &code(&op[2])),
            _ => x,
        };
    }
    let text = x.to_string();
    let with: Vec<[&str; 2]> = i
        .with
        .iter()
        .map(|w| [w[0].as_str(), w[1].as_str()])
        .collect();
    vec![text.clone(), with_claude(&text, &with)]
}

/// A difference already explained, by its name, or none for one that isn't.
fn known(_op: &str, _i: usize, go: &str, rust: &str) -> Option<&'static str> {
    if go.contains(r"\ufffd") && go.replace(r"\ufffd", "\u{FFFD}") == rust {
        // A commit cut mid-character: Go keeps the broken bytes, which its JSON writes as
        // an escaped U+FFFD; the Rust holds U+FFFD, which its JSON writes as itself. Both
        // read back the same.
        return Some(r"a non-ASCII sha cut mid-character, written as \ufffd by Go");
    }
    None
}

#[test]
fn compare_with_go() {
    let Ok(dir) = std::env::var("CMP_DIR") else {
        return;
    };
    if dir.is_empty() {
        return;
    }
    let cases: Vec<Value> =
        serde_json::from_slice(&std::fs::read(format!("{dir}/cases.json")).unwrap()).unwrap();
    let mut counts: std::collections::BTreeMap<String, (usize, usize)> = Default::default();
    let mut explained: std::collections::BTreeMap<&'static str, usize> = Default::default();
    for c in &cases {
        let op = c["op"].as_str().unwrap();
        let input = &c["in"];
        let go: Vec<String> = c["out"]
            .as_array()
            .unwrap()
            .iter()
            .map(|v| v.as_str().unwrap().to_string())
            .collect();
        let rust = answer(op, input);
        let e = counts.entry(op.to_string()).or_default();
        e.0 += 1;
        let mut unexplained = go.len() != rust.len();
        for (i, (g, r)) in go.iter().zip(rust.iter()).enumerate() {
            if g != r {
                match known(op, i, g, r) {
                    Some(k) => *explained.entry(k).or_default() += 1,
                    None => unexplained = true,
                }
            }
        }
        if unexplained {
            e.1 += 1;
            if e.1 <= 3 {
                for (i, (g, r)) in go.iter().zip(rust.iter()).enumerate() {
                    if g != r {
                        println!("DIFF {op}[{i}] in {input}\n  go:   {g:?}\n  rust: {r:?}");
                    }
                }
            }
        }
    }
    let total: usize = counts.values().map(|c| c.0).sum();
    let diffs: usize = counts.values().map(|c| c.1).sum();
    for (op, (n, d)) in &counts {
        println!("{op}: {n} cases, {d} differ");
    }
    for (k, n) in &explained {
        println!("explained, {n} answers: {k}");
    }
    println!("{total} cases compared, {diffs} differ unexplained");
    assert_eq!(diffs, 0, "{diffs} of {total} cases differ from the Go");
}
