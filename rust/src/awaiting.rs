//! await.go, carried over: a caller that finds no owner listening waits to be told it is, and
//! then dials once: our own pieces never poll each other (kb
//! ordos-no-polling-between-our-pieces). strip-owner serve signals OWNER_CHANNEL in its world
//! once it listens, and tells the world it is ready (RoleReady), which answers a RoleWait on
//! the copy a caller started.

use crate::Error;
use crate::client::{go_duration, socket_path};
use at_language::event;
use at_language::{
    EventKind, Program, RoleReadiness, RoleStart, RoleState, RoleWait, Subscribe, World,
};
use std::sync::Arc;
use std::sync::mpsc::{RecvTimeoutError, channel};
use std::time::{Duration, Instant};

/// The channel strip-owner serve signals in its world (Signal, wait-for -S) once it listens.
pub const OWNER_CHANNEL: &str = "strip-owner";

/// Has `w` start the owner, strip-owner serve, as a role of its own, ready once it says it
/// listens.
pub(crate) fn start_owner_in(w: &World) -> Result<at_language::RoleInstance, Error> {
    w.role_start(RoleStart {
        program: Some(Program {
            argv: vec!["strip-owner".to_string(), "serve".to_string()],
            ..Default::default()
        }),
        role: true,
        readiness: RoleReadiness::Told as i32,
        ..Default::default()
    })
    .map_err(|e| Error(format!("starting strip-owner: {e}")))
}

/// What the waits told.
enum Told {
    Listening,
    WorldEnded,
    State(RoleState),
}

/// Returns once strip-owner listens, having its world start it if none is running, or fails
/// once `within` passes (zero: as long as it takes). It is told, never asks again: it
/// subscribes to the world's signals, starts the owner, and waits for the owner's signal, or
/// for the copy it started to say it is ready or to end. The caller needs the world, so it
/// runs at Medium integrity or above; at-claude's host waits this way for its Low session's
/// tools.
pub fn await_owner(within: Duration) -> Result<(), Error> {
    let path = socket_path();
    let (w, world) = crate::find::owner_world().map_err(|e| {
        Error(format!(
            "strip-owner isn't answering at {path}, and the world this runs in, which starts it, can't be reached: {e}"
        ))
    })?;
    let w = Arc::new(w);
    let result = await_in(&w, &world, within);
    // Closing the connection ends the subscription and the role's wait with it.
    w.close();
    result
}

fn await_in(w: &Arc<World>, world: &str, within: Duration) -> Result<(), Error> {
    let sub = w
        .subscribe(Subscribe {
            events: vec![EventKind::EventChannelSignalled as i32],
            ..Default::default()
        })
        .map_err(|e| Error(format!("waiting for strip-owner in the world {world}: {e}")))?;
    // An owner that started listening before the world took the subscription signalled
    // already, so it is asked once now; one that hasn't will signal.
    if let Ok(c) = crate::client::Conn::open(&socket_path()) {
        c.close();
        return Ok(());
    }
    let started = start_owner_in(w)?;
    let (tx, rx) = channel();
    let signals = tx.clone();
    std::thread::spawn(move || {
        for e in sub {
            if let Some(event::Event::ChannelSignalled(s)) = e.event
                && s.channel == OWNER_CHANNEL
            {
                let _ = signals.send(Told::Listening);
                return;
            }
        }
        let _ = signals.send(Told::WorldEnded);
    });
    let waiter = w.clone();
    std::thread::spawn(move || {
        if let Ok(s) = waiter.role_wait(RoleWait {
            instance: started.id,
        }) {
            let _ = tx.send(Told::State(s));
        }
    });
    let until = (!within.is_zero()).then(|| Instant::now() + within);
    loop {
        let told = match until {
            None => rx.recv().map_err(|_| RecvTimeoutError::Disconnected),
            Some(u) => rx.recv_timeout(u.saturating_duration_since(Instant::now())),
        };
        match told {
            Ok(Told::Listening) => return Ok(()),
            Ok(Told::WorldEnded) | Err(RecvTimeoutError::Disconnected) => {
                return Err(Error(format!(
                    "the world {world} ended while strip-owner was awaited"
                )));
            }
            // The copy started says it listens, or ended: with nothing wrong when another
            // owner listened before it could, which it then answers; otherwise its exit and
            // the last of its output say why.
            Ok(Told::State(s)) if s.ready || (s.ended && s.exit == 0) => return Ok(()),
            Ok(Told::State(s)) if s.ended => {
                return Err(Error(format!(
                    "strip-owner ended as it started ({}, exit {}): {}",
                    s.how,
                    s.exit,
                    s.output.trim()
                )));
            }
            Ok(Told::State(_)) => {}
            Err(RecvTimeoutError::Timeout) => {
                return Err(Error(format!(
                    "strip-owner, started by the world {world}, didn't start listening within {}",
                    go_duration(within)
                )));
            }
        }
    }
}

/// Asks this process's own at-claude host to wait for the owner within `within`
/// (`at-claude await-owner`): the host runs at Medium, reaches the world and starts the owner
/// as await_owner does, and answers once it listens. A process with no host of its own, as
/// outside an at-claude window, fails at once.
pub(crate) fn await_through_host(within: Duration) -> Result<(), Error> {
    let mut cmd = at_language::role::command("at-claude").map_err(|e| {
        Error(format!(
            "this process runs below Medium integrity, as a Claude session's tools do, so it can't have the world start the owner, and has no at-claude host to wait for it: {e}"
        ))
    })?;
    cmd.args(["await-owner", "-within", &go_duration(within)]);
    let out = cmd
        .output()
        .map_err(|e| Error(format!("asking at-claude's host: {e}")))?;
    if out.status.success() {
        return Ok(());
    }
    let mut said = String::from_utf8_lossy(&out.stdout).into_owned();
    said.push_str(&String::from_utf8_lossy(&out.stderr));
    let said = said.trim();
    Err(Error(if said.is_empty() {
        format!("at-claude await-owner: {}", out.status)
    } else {
        said.to_string()
    }))
}
