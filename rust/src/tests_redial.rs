//! redial_test.go and drop_windows_test.go, carried over: a fake strip-owner on the test's
//! own socket, stopped and started again under calls as a restart does.

use crate::client::{SETTINGS, Settings, dropped};
use crate::*;
use socket2::{Domain, SockAddr, Socket, Type};
use std::io::{Read, Write};
use std::net::Shutdown;
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::mpsc::{Receiver, Sender, channel};
use std::sync::{Arc, Mutex, MutexGuard};
use std::time::{Duration, Instant};

type Answer = Arc<dyn Fn(&Owner, &Arc<Socket>, &Request) + Send + Sync>;

/// A strip-owner on the test's socket: answer decides what each request gets, and stop is a
/// restart's first half, its listener and every connection gone.
pub(crate) struct Owner {
    stopped: Arc<AtomicBool>,
    asked: Mutex<Vec<Request>>,
    conns: Mutex<Vec<Arc<Socket>>>,
    heard: Mutex<Receiver<Request>>,
}

/// The test's own socket, with strip-owner never started for real and a short restart
/// allowance; held for the test's whole run, as it changes what every call reads.
pub(crate) struct TestSocket {
    _env: MutexGuard<'static, ()>,
    base: std::path::PathBuf,
}

impl Drop for TestSocket {
    fn drop(&mut self) {
        *SETTINGS.lock().unwrap_or_else(|e| e.into_inner()) = None;
        let _ = std::fs::remove_dir_all(&self.base);
    }
}

pub(crate) fn test_socket(within: Duration) -> TestSocket {
    let env = crate::tests::ENV.lock().unwrap_or_else(|e| e.into_inner());
    static N: std::sync::atomic::AtomicUsize = std::sync::atomic::AtomicUsize::new(0);
    let base = std::env::temp_dir().join(format!(
        "rd{}-{}",
        std::process::id(),
        N.fetch_add(1, Ordering::SeqCst)
    ));
    let _ = std::fs::remove_dir_all(&base);
    // SAFETY: every test that reads the environment holds ENV.
    unsafe { std::env::set_var("XDG_STATE_HOME", &base) };
    std::fs::create_dir_all(dir()).unwrap();
    *SETTINGS.lock().unwrap_or_else(|e| e.into_inner()) = Some(Settings {
        await_owner: Arc::new(told_when_listening),
        await_by_host: Arc::new(|_| Err(Error("the test has no host".to_string()))),
        restart_within: within,
    });
    TestSocket { _env: env, base }
}

/// How many times a test's owner has started listening, and the signal that it has: the
/// test's stand-in for the world's channel strip-owner serve signals.
static LISTENED: (Mutex<u64>, std::sync::Condvar) = (Mutex::new(0), std::sync::Condvar::new());

/// The test's await_owner: one already listening is answered at once, as the world's
/// subscription and the check after it do; otherwise it waits to be told, up to within
/// (zero: as long as it takes).
fn told_when_listening(within: Duration) -> Result<(), Error> {
    let (count, cv) = &LISTENED;
    let mut n = count.lock().unwrap_or_else(|e| e.into_inner());
    let before = *n;
    if let Ok(c) = crate::client::Conn::open(&socket_path()) {
        c.close();
        return Ok(());
    }
    let until = Instant::now() + within;
    while *n == before {
        if within.is_zero() {
            n = cv.wait(n).unwrap_or_else(|e| e.into_inner());
            continue;
        }
        let left = until.saturating_duration_since(Instant::now());
        if left.is_zero() {
            return Err(Error(format!(
                "strip-owner didn't start listening within {}",
                crate::client::go_duration(within)
            )));
        }
        n = cv
            .wait_timeout(n, left)
            .unwrap_or_else(|e| e.into_inner())
            .0;
    }
    Ok(())
}

/// Reads one request line from c.
fn read_request(c: &Socket) -> Option<Request> {
    let mut buf = Vec::new();
    let mut b = [0u8; 4096];
    loop {
        if let Ok(r) = gojson::decode_first::<Request>(&buf, None) {
            return Some(r);
        }
        match (&*c).read(&mut b) {
            Ok(0) | Err(_) => return None,
            Ok(n) => buf.extend_from_slice(&b[..n]),
        }
    }
}

pub(crate) fn listen_owner(answer: Answer) -> Arc<Owner> {
    let path = socket_path();
    let _ = std::fs::remove_file(&path);
    let l = Socket::new(Domain::UNIX, Type::STREAM, None).unwrap();
    l.bind(&SockAddr::unix(&path).unwrap()).unwrap();
    l.listen(16).unwrap();
    l.set_nonblocking(true).unwrap();
    // Listening, it says so, as strip-owner serve signals in its world.
    {
        let (count, cv) = &LISTENED;
        *count.lock().unwrap_or_else(|e| e.into_inner()) += 1;
        cv.notify_all();
    }
    let (tx, rx): (Sender<Request>, Receiver<Request>) = channel();
    let o = Arc::new(Owner {
        stopped: Arc::new(AtomicBool::new(false)),
        asked: Mutex::new(Vec::new()),
        conns: Mutex::new(Vec::new()),
        heard: Mutex::new(rx),
    });
    let owner = o.clone();
    std::thread::spawn(move || {
        while !owner.stopped.load(Ordering::SeqCst) {
            let c = match l.accept() {
                Ok((c, _)) => Arc::new(c),
                Err(_) => {
                    std::thread::sleep(Duration::from_millis(5));
                    continue;
                }
            };
            let _ = c.set_nonblocking(false);
            let (owner, tx, answer) = (owner.clone(), tx.clone(), answer.clone());
            std::thread::spawn(move || {
                let Some(r) = read_request(&c) else {
                    let _ = c.shutdown(Shutdown::Both);
                    return;
                };
                owner.asked.lock().unwrap().push(r.clone());
                owner.conns.lock().unwrap().push(c.clone());
                let _ = tx.send(r.clone());
                answer(&owner, &c, &r);
            });
        }
        drop(l);
        let _ = std::fs::remove_file(&path);
    });
    o
}

impl Owner {
    /// strip-owner exiting: no listener, and every open connection closed under its caller.
    pub(crate) fn stop(&self) {
        self.stopped.store(true, Ordering::SeqCst);
        for c in self.conns.lock().unwrap().iter() {
            let _ = c.shutdown(Shutdown::Both);
        }
        // The listener goes on its thread's next turn.
        std::thread::sleep(Duration::from_millis(30));
    }

    fn count(&self, method: &str) -> usize {
        self.asked
            .lock()
            .unwrap()
            .iter()
            .filter(|r| r.method == method)
            .count()
    }

    /// The next request the owner hears.
    pub(crate) fn wait_for(&self) -> Request {
        self.heard
            .lock()
            .unwrap()
            .recv_timeout(Duration::from_secs(10))
            .expect("the owner heard nothing")
    }
}

impl Drop for Owner {
    fn drop(&mut self) {
        self.stop();
    }
}

pub(crate) fn reply<T: serde::Serialize>(c: &Socket, result: &T) {
    let b = gojson::marshal(result).unwrap();
    let r = Response {
        result: gojson::RawMessage(gojson::Json::parse(&b).ok()),
        error: String::new(),
    };
    let _ = (&*c).write_all(&gojson::encode_line(&r, true).unwrap());
}

/// Keeps the request open, as a wait does, until the owner stops.
fn hang() -> Answer {
    Arc::new(|_, _, _| {})
}

fn params<T: gojson::Decode + Default + Send>(r: &Request) -> T {
    gojson::from_raw(&r.params).unwrap()
}

// A watch's wait survives strip-owner restarting under it: the wait ends with the new
// owner's count, so the watch reads the PR again and waits from there.
#[test]
fn a_wait_survives_a_restart() {
    let _s = test_socket(Duration::from_secs(10));
    let first = listen_owner(Arc::new(|_, c, r| {
        if r.method == "mark" {
            reply(
                c,
                &Mark {
                    seq: 7,
                    listening: true,
                },
            );
        }
    }));
    let mut m = Mark::default();
    call("mark", "ordos/pr", &mut m).unwrap();
    assert_eq!(m.seq, 7);
    first.wait_for();
    let (tx, rx) = channel();
    std::thread::spawn(move || {
        let mut seq: u64 = 0;
        let w = WaitRequest {
            repo: "ordos/pr".into(),
            seq: 7,
            seconds: 60,
        };
        let err = call_for(Duration::from_secs(60), "wait", &w, &mut seq);
        let _ = tx.send((seq, err));
    });
    assert_eq!(first.wait_for().method, "wait");
    first.stop();
    std::thread::sleep(Duration::from_millis(300));
    let second = listen_owner(Arc::new(|_, c, r| {
        if r.method == "mark" {
            reply(
                c,
                &Mark {
                    seq: 2,
                    listening: true,
                },
            );
        }
    }));
    let (seq, err) = rx
        .recv_timeout(Duration::from_secs(10))
        .expect("the wait never ended");
    err.expect("the wait failed across the restart");
    assert_eq!(
        seq, 2,
        "the wait ended with seq {seq}, not the new owner's 2"
    );
    let r = second.wait_for();
    let repo: String = params(&r);
    assert!(
        r.method == "mark" && repo == "ordos/pr",
        "{} {repo}",
        r.method
    );
}

// A pr-wake hook's wait is waited again on the owner that comes back.
#[test]
fn a_wake_wait_survives_a_restart() {
    let _s = test_socket(Duration::from_secs(10));
    let first = listen_owner(hang());
    let (tx, rx) = channel();
    std::thread::spawn(move || {
        let text = match wait_wake("s1") {
            Ok(t) => t,
            Err(e) => format!("error: {e}"),
        };
        let _ = tx.send(text);
    });
    first.wait_for();
    first.stop();
    let _second = listen_owner(Arc::new(|_, c, _| reply(c, &"wake up")));
    let text = rx
        .recv_timeout(Duration::from_secs(10))
        .expect("the wake wait never ended");
    assert_eq!(text, "wake up");
}

// A tool's hold is held again on the owner that comes back, and let go there.
#[test]
fn a_hold_is_held_again_after_a_restart() {
    let _s = test_socket(Duration::from_secs(10));
    let holding: Answer = Arc::new(|_, c, _| reply(c, &true));
    let first = listen_owner(holding.clone());
    let release = hold("s1", "pull-request watch r#1").unwrap();
    first.wait_for();
    first.stop();
    let second = listen_owner(holding);
    let r = second.wait_for();
    let h: HoldRequest = params(&r);
    assert!(
        r.method == "hold" && h.session == "s1" && h.label == "pull-request watch r#1",
        "{} {h:?}",
        r.method
    );
    release.release();
    let c = second.conns.lock().unwrap()[0].clone();
    c.set_read_timeout(Some(Duration::from_secs(5))).unwrap();
    let got = (&*c).read(&mut [0u8; 1]);
    assert!(
        matches!(got, Ok(0))
            || matches!(&got, Err(e) if e.kind() != std::io::ErrorKind::TimedOut && e.kind() != std::io::ErrorKind::WouldBlock),
        "release left the new hold open: {got:?}"
    );
}

// A request that changes something a second time is never asked twice.
#[test]
fn a_state_change_that_drops_is_not_asked_twice() {
    let _s = test_socket(Duration::from_secs(10));
    let o = listen_owner(Arc::new(|_, c, _| {
        let _ = c.shutdown(Shutdown::Both);
    }));
    let g = GiveRequest {
        note: Note {
            repo: "ordos/pr".into(),
            number: 1,
            ..Note::default()
        },
        from: "a".into(),
        to: "b".into(),
    };
    let err = call_discard("give", &g).expect_err("a give whose connection dropped worked");
    assert!(err.0.contains("give isn't asked twice"), "{err}");
    std::thread::sleep(Duration::from_millis(200));
    assert_eq!(o.count("give"), 1);
}

// A strip-owner that never comes back fails the call once RestartWithin has passed.
#[test]
fn an_owner_that_never_comes_back_fails_at_the_deadline() {
    let _s = test_socket(Duration::from_secs(1));
    let o = listen_owner(hang());
    let began = Instant::now();
    let (tx, rx) = channel();
    std::thread::spawn(move || {
        let w = WaitRequest {
            repo: "ordos/pr".into(),
            seq: 1,
            seconds: 60,
        };
        let _ = tx.send(call_for_discard(Duration::from_secs(60), "wait", &w));
    });
    o.wait_for();
    o.stop();
    let err = rx
        .recv_timeout(Duration::from_secs(10))
        .expect("the wait outlived its deadline by far")
        .expect_err("the wait worked with no owner");
    assert!(err.0.contains("within 1s"), "{err}");
    assert!(began.elapsed() >= Duration::from_secs(1));
}

// An answer is the call's result, an error answer included: after a drop, the refusal the
// owner answers with is returned, and not asked again.
#[test]
fn an_error_answer_is_not_asked_again() {
    let _s = test_socket(Duration::from_secs(10));
    let once = Arc::new(AtomicBool::new(false));
    let o = listen_owner(Arc::new(move |_, c, _| {
        if !once.swap(true, Ordering::SeqCst) {
            let _ = c.shutdown(Shutdown::Both);
            return;
        }
        let r = Response {
            error: "a PR record needs its URL".into(),
            ..Response::default()
        };
        let _ = (&**c).write_all(&gojson::encode_line(&r, true).unwrap());
    }));
    let n = Note {
        repo: "ordos/pr".into(),
        number: 1,
        ..Note::default()
    };
    let err = call_discard("note", &n).expect_err("the call worked");
    assert_eq!(err.0, "a PR record needs its URL");
    std::thread::sleep(Duration::from_millis(200));
    assert_eq!(o.count("note"), 2);
}

// A drop is the connection ending under the call; the call's own deadline and anything else
// are not.
#[test]
fn what_counts_as_a_drop() {
    use std::io::{Error, ErrorKind};
    for (name, err, drop) in [
        ("EOF", Error::from(ErrorKind::UnexpectedEof), true),
        ("reset", Error::from(ErrorKind::ConnectionReset), true),
        ("broken pipe", Error::from(ErrorKind::BrokenPipe), true),
        (
            "the call's deadline",
            Error::from(ErrorKind::TimedOut),
            false,
        ),
        ("a bad answer", Error::from(ErrorKind::InvalidData), false),
    ] {
        assert_eq!(dropped(&err), drop, "{name}");
    }
}

// Windows reports strip-owner exiting under a read as Winsock's reset.
#[cfg(windows)]
#[test]
fn a_windows_reset_is_a_drop() {
    assert!(dropped(&std::io::Error::from_raw_os_error(10054)));
}

// A caller that finds no owner waits to be told it listens and dials once then, never before
// and never again and again (kb ordos-no-polling-between-our-pieces).
#[test]
fn a_caller_waits_to_be_told_the_owner_listens() {
    let _s = test_socket(Duration::from_secs(10));
    let (tx, rx) = channel();
    std::thread::spawn(move || {
        let _ = tx.send(call_discard("changed", &None::<()>));
    });
    assert!(
        rx.recv_timeout(Duration::from_millis(300)).is_err(),
        "the call ended before any owner listened"
    );
    let o = listen_owner(Arc::new(|_, c, _| reply(c, &None::<()>)));
    let got = rx
        .recv_timeout(Duration::from_secs(10))
        .expect("the call never ended after the owner said it listens");
    assert!(
        got.is_ok(),
        "the call failed once the owner listened: {got:?}"
    );
    assert_eq!(o.count("changed"), 1);
}
