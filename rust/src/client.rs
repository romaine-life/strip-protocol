//! The client: `call` over strip-owner's socket, starting it where this process may; a call
//! whose connection drops, as when strip-owner restarts under it, dials again and asks
//! again (AGT-88); holds that last as long as their connection (AHT-69).

use crate::wire::{HoldRequest, Mark, Request, Response, WaitRequest};
use crate::{Error, gopath};
use gojson::{Decode, Json, RawMessage};
use socket2::{Domain, SockAddr, Socket, Type};
use std::io::{Read, Write};
use std::net::Shutdown;
use std::sync::{Arc, Mutex, RwLock};
use std::time::{Duration, Instant};

/// What answers `call` and `hold` inside this process instead of over the socket:
/// strip-owner's own server, and tests.
pub trait Local: Send + Sync {
    /// The answer to method with params, as JSON, or the error it is.
    fn dispatch(&self, method: &str, params: &[u8]) -> Result<Vec<u8>, String>;
    /// Holds h's session until the returned release is called.
    fn hold(&self, h: HoldRequest) -> Box<dyn FnOnce() + Send>;
}

static LOCAL: RwLock<Option<Arc<dyn Local>>> = RwLock::new(None);

/// Makes this process answer its own calls; none goes back to the socket.
pub fn use_local(s: Option<Arc<dyn Local>>) {
    *LOCAL.write().unwrap_or_else(|e| e.into_inner()) = s;
}

fn local() -> Option<Arc<dyn Local>> {
    LOCAL.read().unwrap_or_else(|e| e.into_inner()).clone()
}

/// The one place a tool reaches the owner.
pub fn socket_path() -> String {
    gopath::join(&[&crate::dir(), "owner.sock"])
}

/// How long a call waits for each answer.
pub const CALL_TIMEOUT: Duration = Duration::from_secs(15);

/// The client's settings tests change: how strip-owner is started, how often connect tries,
/// and how long a dropped call keeps dialing.
pub(crate) struct Settings {
    pub start_owner: Arc<dyn Fn() -> Result<(), Error> + Send + Sync>,
    pub dial_attempts: usize,
    pub restart_within: Duration,
    pub redial_pause: Duration,
}

pub(crate) static SETTINGS: Mutex<Option<Settings>> = Mutex::new(None);

fn with_settings<T>(f: impl FnOnce(&mut Settings) -> T) -> T {
    let mut s = SETTINGS.lock().unwrap_or_else(|e| e.into_inner());
    let s = s.get_or_insert_with(|| Settings {
        start_owner: Arc::new(crate::start),
        dial_attempts: 100,
        restart_within: Duration::from_secs(120),
        redial_pause: Duration::from_millis(50),
    });
    f(s)
}

/// How long a call whose connection dropped keeps dialing for strip-owner to answer again
/// before it fails: Go's RestartWithin, 2 minutes.
pub fn restart_within() -> Duration {
    with_settings(|s| s.restart_within)
}

/// Sets restart_within.
pub fn set_restart_within(d: Duration) {
    with_settings(|s| s.restart_within = d)
}

/// Go's `%v` of a Duration, for the few the client names: `2m0s`, `1s`, `500ms`.
pub(crate) fn go_duration(d: Duration) -> String {
    let ns = d.as_nanos();
    if ns == 0 {
        return "0s".to_string();
    }
    if ns < 1_000_000_000 {
        let (unit, div) = if ns < 1_000 {
            ("ns", 1)
        } else if ns < 1_000_000 {
            ("µs", 1_000)
        } else {
            ("ms", 1_000_000)
        };
        return format!("{}{unit}", trim_frac(ns, div));
    }
    let secs = d.as_secs();
    let frac = d.subsec_nanos() as u128;
    let (h, m, s) = (secs / 3600, secs / 60 % 60, secs % 60);
    let sec = trim_frac(s as u128 * 1_000_000_000 + frac, 1_000_000_000);
    if h > 0 {
        format!("{h}h{m}m{sec}s")
    } else if m > 0 {
        format!("{m}m{sec}s")
    } else {
        format!("{sec}s")
    }
}

fn trim_frac(v: u128, div: u128) -> String {
    let whole = v / div;
    let mut frac = v % div;
    if frac == 0 {
        return whole.to_string();
    }
    let mut digits = div.to_string().len() - 1;
    let mut s = String::new();
    while frac > 0 && digits > 0 {
        let p = 10u128.pow(digits as u32 - 1);
        s.push(char::from(b'0' + (frac / p) as u8));
        frac %= p;
        digits -= 1;
    }
    format!("{whole}.{}", s.trim_end_matches('0'))
}

/// A connection to strip-owner, with the deadline its exchange runs to.
pub(crate) struct Conn {
    sock: Arc<Socket>,
    deadline: Option<Instant>,
}

/// Go's wording of an operating system error: its message, without Rust's "(os error N)".
pub(crate) fn os_text(e: &std::io::Error) -> String {
    let s = e.to_string();
    match s.rfind(" (os error ") {
        Some(i) if s.ends_with(')') => s[..i].to_string(),
        _ => s,
    }
}

fn dial_socket(path: &str) -> std::io::Result<Socket> {
    let sock = Socket::new(Domain::UNIX, Type::STREAM, None)?;
    sock.connect(&SockAddr::unix(path)?)?;
    Ok(sock)
}

impl Conn {
    fn open(path: &str) -> Result<Conn, String> {
        match dial_socket(path) {
            Ok(s) => Ok(Conn {
                sock: Arc::new(s),
                deadline: None,
            }),
            Err(e) => Err(format!("dial unix {path}: connect: {}", os_text(&e))),
        }
    }

    fn remaining(&self) -> Result<Option<Duration>, std::io::Error> {
        match self.deadline {
            None => Ok(None),
            Some(d) => {
                let left = d.saturating_duration_since(Instant::now());
                if left.is_zero() {
                    return Err(std::io::Error::new(
                        std::io::ErrorKind::TimedOut,
                        "i/o timeout",
                    ));
                }
                Ok(Some(left))
            }
        }
    }

    /// Writes all of b, or says how much went before it failed.
    fn write_all(&self, b: &[u8]) -> Result<(), (usize, std::io::Error)> {
        let mut n = 0;
        while n < b.len() {
            let left = self.remaining().map_err(|e| (n, e))?;
            self.sock.set_write_timeout(left).map_err(|e| (n, e))?;
            match (&*self.sock).write(&b[n..]) {
                Ok(0) => return Err((n, std::io::ErrorKind::WriteZero.into())),
                Ok(k) => n += k,
                Err(e) if e.kind() == std::io::ErrorKind::Interrupted => {}
                Err(e) => return Err((n, timeout_or(e))),
            }
        }
        Ok(())
    }

    fn read(&self, buf: &mut [u8]) -> Result<usize, std::io::Error> {
        loop {
            self.sock.set_read_timeout(self.remaining()?)?;
            match (&*self.sock).read(buf) {
                Err(e) if e.kind() == std::io::ErrorKind::Interrupted => {}
                Err(e) => return Err(timeout_or(e)),
                Ok(n) => return Ok(n),
            }
        }
    }

    fn close(&self) {
        let _ = self.sock.shutdown(Shutdown::Both);
    }
}

/// A read or write past its deadline as Go's "i/o timeout".
fn timeout_or(e: std::io::Error) -> std::io::Error {
    if matches!(
        e.kind(),
        std::io::ErrorKind::TimedOut | std::io::ErrorKind::WouldBlock
    ) {
        return std::io::Error::new(std::io::ErrorKind::TimedOut, "i/o timeout");
    }
    e
}

/// How an exchange failed: the connection ending under it, or anything else.
#[derive(Debug)]
pub(crate) struct ExchangeError {
    pub text: String,
    pub dropped: bool,
}

/// Whether err is the connection ending under a call, not an answer or the call's own
/// deadline.
pub(crate) fn dropped(e: &std::io::Error) -> bool {
    use std::io::ErrorKind::*;
    if matches!(
        e.kind(),
        UnexpectedEof | ConnectionReset | ConnectionAborted | BrokenPipe
    ) {
        return true;
    }
    match e.raw_os_error() {
        Some(code) => dropped_errno(code),
        None => false,
    }
}

#[cfg(windows)]
fn dropped_errno(code: i32) -> bool {
    // Winsock's reset, abort and shutdown, and the overlapped I/O errors reads report for
    // the same: ERROR_NETNAME_DELETED, ERROR_CONNECTION_ABORTED, ERROR_BROKEN_PIPE,
    // ERROR_NO_DATA.
    matches!(code, 10054 | 10053 | 10058 | 64 | 1236 | 109 | 232)
}

#[cfg(not(windows))]
fn dropped_errno(code: i32) -> bool {
    code == libc::ECONNRESET || code == libc::ECONNABORTED || code == libc::EPIPE
}

/// The wording of a failed read or write on the socket, as Go's net.OpError has it.
fn op_text(op: &str, path: &str, e: &std::io::Error) -> String {
    if e.kind() == std::io::ErrorKind::TimedOut {
        return format!("{op} unix ->{path}: i/o timeout");
    }
    let call = if cfg!(windows) {
        if op == "read" { "wsarecv" } else { "wsasend" }
    } else {
        op
    };
    format!("{op} unix ->{path}: {call}: {}", os_text(e))
}

/// Sends one request on conn and reads its answer, within timeout when it isn't zero. sent
/// says whether strip-owner can have read the whole request, and so acted on it.
fn exchange(
    conn: &mut Conn,
    timeout: Duration,
    method: &str,
    params: &[u8],
) -> (Result<Response, ExchangeError>, bool) {
    if !timeout.is_zero() {
        conn.deadline = Some(Instant::now() + timeout);
    }
    let path = socket_path();
    let req = Request {
        method: method.to_string(),
        params: RawMessage(Json::parse(params).ok()),
    };
    let mut b = match gojson::marshal(&req) {
        Ok(b) => b,
        Err(e) => {
            return (
                Err(ExchangeError {
                    text: e.to_string(),
                    dropped: false,
                }),
                false,
            );
        }
    };
    b.push(b'\n');
    if let Err((n, e)) = conn.write_all(&b) {
        // Without its closing brace strip-owner can't have decoded the request.
        let dropped = dropped(&e);
        return (
            Err(ExchangeError {
                text: op_text("write", &path, &e),
                dropped,
            }),
            n + 1 >= b.len(),
        );
    }
    (read_answer(conn, &path), true)
}

/// Reads the first JSON value strip-owner answers with, as Go's json.Decoder reads it.
fn read_answer(conn: &Conn, path: &str) -> Result<Response, ExchangeError> {
    let mut buf: Vec<u8> = Vec::new();
    let mut chunk = vec![0u8; 64 << 10];
    loop {
        match gojson::decode_first::<Response>(&buf, None) {
            Ok(r) => return Ok(r),
            Err(e) if e.kind() == gojson::Kind::Eof || e.to_string() == "unexpected EOF" => {}
            Err(e) => {
                return Err(ExchangeError {
                    text: e.to_string(),
                    dropped: false,
                });
            }
        }
        match conn.read(&mut chunk) {
            Ok(0) => {
                let blank = buf
                    .iter()
                    .all(|c| matches!(c, b' ' | b'\t' | b'\r' | b'\n'));
                return Err(ExchangeError {
                    text: if blank { "EOF" } else { "unexpected EOF" }.to_string(),
                    dropped: true,
                });
            }
            Ok(n) => buf.extend_from_slice(&chunk[..n]),
            Err(e) => {
                return Err(ExchangeError {
                    dropped: dropped(&e),
                    text: op_text("read", path, &e),
                });
            }
        }
    }
}

/// Every method strip-owner takes a second time as it took the first (redial.go).
const REPEATABLE: [&str; 16] = [
    "mark",
    "wait",
    "wake",
    "landing",
    "conversation",
    "pr",
    "ci",
    "account-reading",
    "note",
    "land",
    "own",
    "remote-wait",
    "account",
    "changed",
    "check-hold",
    "hold",
];

fn repeatable(method: &str) -> bool {
    REPEATABLE.contains(&method)
}

/// Reaches the owner. A process below Medium integrity never starts one.
fn connect() -> Result<Conn, Error> {
    let path = socket_path();
    let mut err = match Conn::open(&path) {
        Ok(c) => return Ok(c),
        Err(e) => e,
    };
    let may_start = crate::own_level() >= crate::LEVEL_MEDIUM;
    let (attempts, start) = with_settings(|s| (s.dial_attempts, s.start_owner.clone()));
    for attempt in 0..attempts {
        if may_start && attempt % 10 == 0 {
            start()?;
        }
        match Conn::open(&path) {
            Ok(c) => return Ok(c),
            Err(e) => err = e,
        }
        std::thread::sleep(Duration::from_millis(50));
    }
    if !may_start {
        return Err(Error(format!(
            "strip-owner isn't answering at {path}, and this process runs at Low integrity, as a Claude session's tools do, so it doesn't start one (it couldn't open its records): at's server starts strip-owner as it starts, and at-claude's host and any tool Nelson runs start it whenever they find none ({err})"
        )));
    }
    Err(Error(format!(
        "strip-owner isn't answering at {path}: {err}"
    )))
}

/// Dials until strip-owner answers or until passes, a pause apart.
fn redial(until: Instant) -> Result<Conn, Error> {
    loop {
        std::thread::sleep(with_settings(|s| s.redial_pause));
        let c = connect();
        if c.is_ok() || Instant::now() >= until {
            return c;
        }
    }
}

/// Asks strip-owner method over its socket and returns its answer with the connection
/// still open, for a hold; after_drop is a caller whose connection has already dropped.
pub(crate) fn dial(
    timeout: Duration,
    method: &str,
    params: &[u8],
    after_drop: bool,
) -> Result<(Response, Conn), Error> {
    let mut until = Instant::now();
    let mut drop: Option<String> = None;
    if after_drop {
        until = Instant::now() + restart_within();
        drop = Some("its connection had dropped".to_string());
    }
    let (mut ask, mut ask_params) = (method.to_string(), params.to_vec());
    loop {
        let conn = if drop.is_none() {
            connect()
        } else {
            redial(until)
        };
        let mut conn = match conn {
            Ok(c) => c,
            Err(e) => {
                if let Some(d) = &drop {
                    return Err(Error(format!(
                        "strip-owner's connection dropped during {method} ({d}), and it didn't answer again within {}, as it does after a restart: {e}",
                        go_duration(restart_within())
                    )));
                }
                return Err(e);
            }
        };
        let (resp, sent) = exchange(&mut conn, timeout, &ask, &ask_params);
        match resp {
            Ok(mut resp) => {
                if !resp.error.is_empty() {
                    conn.close();
                    return Err(Error(resp.error));
                }
                if ask != method {
                    {
                        let r = mark_as_wait(&resp.result)?;
                        resp.result = r
                    }
                }
                return Ok((resp, conn));
            }
            Err(e) => {
                conn.close();
                if !e.dropped {
                    return Err(Error(format!(
                        "strip-owner didn't answer {method}: {}",
                        e.text
                    )));
                }
                if sent && !repeatable(method) {
                    return Err(Error(format!(
                        "strip-owner's connection dropped after it was asked {method} ({}), as when it restarts, so whether it did it is unknown; {method} isn't asked twice, since a second could do it again or be refused: look at what it was for before running it again",
                        e.text
                    )));
                }
                if drop.is_none() {
                    until = Instant::now() + restart_within();
                }
                drop = Some(e.text);
                if sent && method == "wait" {
                    (ask, ask_params) = wait_as_mark(params);
                }
            }
        }
    }
}

/// The mark request for a wait's repo.
fn wait_as_mark(params: &[u8]) -> (String, Vec<u8>) {
    let mut w = WaitRequest::default();
    let _ = gojson::unmarshal_into(params, &mut w);
    (
        "mark".to_string(),
        gojson::marshal(&w.repo).unwrap_or_default(),
    )
}

/// A mark's answer as a wait's: the repo's seq.
fn mark_as_wait(result: &RawMessage) -> Result<RawMessage, Error> {
    let m: Mark = gojson::from_raw(result).map_err(|e| Error(e.to_string()))?;
    let b = gojson::marshal(&m.seq).map_err(|e| Error(e.to_string()))?;
    Ok(RawMessage(Json::parse(&b).ok()))
}

/// The result's JSON, as Go's RawMessage holds it: none when the answer had none.
fn raw_bytes(r: &RawMessage) -> Option<Vec<u8>> {
    r.0.as_ref().map(|j| j.to_bytes())
}

/// Runs method on the owner and returns its answer's JSON, none where the answer has none:
/// the call Go's Call makes before it fills out.
pub fn call_json(timeout: Duration, method: &str, params: &[u8]) -> Result<Option<Vec<u8>>, Error> {
    if let Some(l) = local() {
        return l.dispatch(method, params).map(Some).map_err(Error);
    }
    let (resp, conn) = dial(timeout, method, params, false)?;
    conn.close();
    Ok(raw_bytes(&resp.result))
}

fn marshal_in<I: serde::Serialize + ?Sized>(input: &I) -> Result<Vec<u8>, Error> {
    gojson::marshal(input).map_err(|e| Error(e.to_string()))
}

/// Go's `json.Unmarshal(result, out)`: none, Go's nil RawMessage, fails as an empty text.
fn fill<O: Decode + Send>(result: Option<Vec<u8>>, out: &mut O) -> Result<(), Error> {
    gojson::unmarshal_into(result.as_deref().unwrap_or_default(), out)
        .map_err(|e| Error(e.to_string()))
}

/// Runs method on the owner, starting it if it isn't running and this process runs at
/// Medium integrity or above, and fills out from its answer.
pub fn call<I: serde::Serialize + ?Sized, O: Decode + Send>(
    method: &str,
    input: &I,
    out: &mut O,
) -> Result<(), Error> {
    call_for(CALL_TIMEOUT, method, input, out)
}

/// call with no answer wanted: Go's Call with a nil out.
pub fn call_discard<I: serde::Serialize + ?Sized>(method: &str, input: &I) -> Result<(), Error> {
    call_for_discard(CALL_TIMEOUT, method, input)
}

/// call for a request that takes as long as it takes, such as a wait: timeout bounds each
/// answer.
pub fn call_for<I: serde::Serialize + ?Sized, O: Decode + Send>(
    timeout: Duration,
    method: &str,
    input: &I,
    out: &mut O,
) -> Result<(), Error> {
    let params = marshal_in(input)?;
    let result = call_json(timeout, method, &params)?;
    fill(result, out)
}

/// call_for with no answer wanted.
pub fn call_for_discard<I: serde::Serialize + ?Sized>(
    timeout: Duration,
    method: &str,
    input: &I,
) -> Result<(), Error> {
    let params = marshal_in(input)?;
    call_json(timeout, method, &params).map(|_| ())
}

/// Waits for session's next wake, "" when a newer hook took over.
pub fn wait_wake(session: &str) -> Result<String, Error> {
    let params = marshal_in(session)?;
    let (resp, conn) = dial(Duration::ZERO, "wake", &params, false)?;
    conn.close();
    let mut text = String::new();
    fill(raw_bytes(&resp.result), &mut text)?;
    Ok(text)
}

/// A hold over the socket: the connection that holds it now, and whether its caller let it
/// go.
struct Held {
    sock: Option<Arc<Socket>>,
    let_go: bool,
}

/// A held session, let go by `release` or when the process ends however it ends.
pub struct Release(Box<dyn FnOnce() + Send>);

impl Release {
    pub fn release(self) {
        (self.0)()
    }
}

/// Holds session's window while the caller runs: until release, or until the process ends.
pub fn hold(session: &str, label: &str) -> Result<Release, Error> {
    let h = HoldRequest {
        session: session.to_string(),
        label: label.to_string(),
    };
    let params = marshal_in(&h)?;
    if let Some(l) = local() {
        let mut h = HoldRequest::default();
        let _ = gojson::unmarshal_into(&params, &mut h);
        return Ok(Release(l.hold(h)));
    }
    let (_, conn) = dial(CALL_TIMEOUT, "hold", &params, false)?;
    let held = Arc::new(Mutex::new(Held {
        sock: Some(conn.sock.clone()),
        let_go: false,
    }));
    let keeper = held.clone();
    std::thread::spawn(move || keep(keeper, conn.sock, params));
    Ok(Release(Box::new(move || {
        let mut h = held.lock().unwrap_or_else(|e| e.into_inner());
        h.let_go = true;
        if let Some(s) = h.sock.take() {
            let _ = s.shutdown(Shutdown::Both);
        }
    })))
}

/// Holds again each time the connection ends while the caller still holds, until a hold
/// fails.
fn keep(held: Arc<Mutex<Held>>, mut sock: Arc<Socket>, params: Vec<u8>) {
    loop {
        let _ = sock.set_read_timeout(None);
        let mut buf = [0u8; 4096];
        loop {
            match (&*sock).read(&mut buf) {
                Ok(0) => break,
                Ok(_) => {}
                Err(e) if e.kind() == std::io::ErrorKind::Interrupted => {}
                Err(_) => break,
            }
        }
        if held.lock().unwrap_or_else(|e| e.into_inner()).let_go {
            return;
        }
        let next = match dial(CALL_TIMEOUT, "hold", &params, true) {
            Ok((_, c)) => c,
            Err(_) => return,
        };
        let mut h = held.lock().unwrap_or_else(|e| e.into_inner());
        if h.let_go {
            next.close();
            return;
        }
        h.sock = Some(next.sock.clone());
        sock = next.sock;
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn durations_are_said_as_go_says_them() {
        assert_eq!(go_duration(Duration::from_secs(120)), "2m0s");
        assert_eq!(go_duration(Duration::from_secs(1)), "1s");
        assert_eq!(go_duration(Duration::from_millis(500)), "500ms");
        assert_eq!(go_duration(Duration::from_millis(1500)), "1.5s");
        assert_eq!(go_duration(Duration::from_secs(3661)), "1h1m1s");
    }
}
