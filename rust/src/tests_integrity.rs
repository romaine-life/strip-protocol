//! integrity_windows_test.go, carried over: a copy of this test binary run at Low
//! integrity, as a Claude session's tools run, finds no owner and starts none; one at Medium
//! starts it.

use crate::client::{SETTINGS, Settings};
use crate::*;
use std::sync::Arc;
use std::sync::atomic::{AtomicBool, Ordering};
use std::time::Duration;

/// Names the scenario a copy of this test binary runs at Low integrity.
const LOW_HELPER: &str = "RECORDS_LOW_HELPER";

/// Settings whose world wait says whether the owner was started, and starts none; a caller
/// below Medium asks its host for real (this test binary, in no world's folder, has none).
fn counting(started: Arc<AtomicBool>) -> Settings {
    Settings {
        await_owner: Arc::new(move |_| {
            started.store(true, Ordering::SeqCst);
            Err(Error("not started".to_string()))
        }),
        await_by_host: Arc::new(crate::awaiting::await_through_host),
        restart_within: Duration::from_secs(1),
    }
}

/// The Low side of the test below, run only by run_low.
#[test]
fn low_helper() {
    let _env = crate::tests::ENV.lock().unwrap_or_else(|e| e.into_inner());
    let Ok(scenario) = std::env::var(LOW_HELPER) else {
        return;
    };
    assert!(
        own_level() < LEVEL_MEDIUM,
        "the helper runs at {:#x}, not Low",
        own_level()
    );
    assert_eq!(scenario, "no-owner", "no scenario {scenario}");
    let started = Arc::new(AtomicBool::new(false));
    *SETTINGS.lock().unwrap() = Some(counting(started.clone()));
    let err = call_discard("changed", &None::<()>).expect_err("a call with no owner worked");
    assert!(
        !started.load(Ordering::SeqCst),
        "a Low process started strip-owner"
    );
    assert!(
        err.0.contains("no at-claude host"),
        "a Low process finding no owner and no host said {err}"
    );
}

/// Runs scenario in a copy of this test binary at Low integrity, with state as its
/// XDG_STATE_HOME; its failing fails the test.
fn run_low(scenario: &str, state: &str) {
    use windows_sys::Win32::Foundation::{CloseHandle, HANDLE, WAIT_OBJECT_0};
    use windows_sys::Win32::Security::{
        CreateWellKnownSid, DuplicateTokenEx, SID_AND_ATTRIBUTES, SecurityImpersonation,
        SetTokenInformation, TOKEN_ADJUST_DEFAULT, TOKEN_ASSIGN_PRIMARY, TOKEN_DUPLICATE,
        TOKEN_MANDATORY_LABEL, TOKEN_QUERY, TokenIntegrityLevel, TokenPrimary, WinLowLabelSid,
    };
    use windows_sys::Win32::System::Threading::{
        CREATE_NO_WINDOW, CreateProcessAsUserW, GetCurrentProcess, GetExitCodeProcess, INFINITE,
        OpenProcessToken, PROCESS_INFORMATION, STARTUPINFOW, WaitForSingleObject,
    };
    // SAFETY: each call below is given buffers of the sizes it is told, and every handle
    // opened is closed.
    unsafe {
        let mut own: HANDLE = std::ptr::null_mut();
        assert_ne!(
            OpenProcessToken(
                GetCurrentProcess(),
                TOKEN_DUPLICATE | TOKEN_QUERY | TOKEN_ADJUST_DEFAULT | TOKEN_ASSIGN_PRIMARY,
                &mut own
            ),
            0
        );
        let mut low: HANDLE = std::ptr::null_mut();
        assert_ne!(
            DuplicateTokenEx(
                own,
                0,
                std::ptr::null(),
                SecurityImpersonation,
                TokenPrimary,
                &mut low
            ),
            0
        );
        let mut sid = [0u8; 68];
        let mut n = sid.len() as u32;
        assert_ne!(
            CreateWellKnownSid(
                WinLowLabelSid,
                std::ptr::null_mut(),
                sid.as_mut_ptr().cast(),
                &mut n
            ),
            0
        );
        let label = TOKEN_MANDATORY_LABEL {
            Label: SID_AND_ATTRIBUTES {
                Sid: sid.as_mut_ptr().cast(),
                Attributes: 0x20, // SE_GROUP_INTEGRITY
            },
        };
        let size = std::mem::size_of::<TOKEN_MANDATORY_LABEL>() as u32 + n;
        assert_ne!(
            SetTokenInformation(
                low,
                TokenIntegrityLevel,
                (&label as *const TOKEN_MANDATORY_LABEL).cast(),
                size
            ),
            0
        );
        let exe = std::env::current_exe().unwrap();
        let line = format!(
            "\"{}\" --exact tests_integrity::low_helper --test-threads=1",
            exe.display()
        );
        let mut line: Vec<u16> = line.encode_utf16().chain([0]).collect();
        // The child takes this process's environment, with the scenario and its state.
        std::env::set_var(LOW_HELPER, scenario);
        std::env::set_var("XDG_STATE_HOME", state);
        let mut si: STARTUPINFOW = std::mem::zeroed();
        si.cb = std::mem::size_of::<STARTUPINFOW>() as u32;
        let mut pi: PROCESS_INFORMATION = std::mem::zeroed();
        let ok = CreateProcessAsUserW(
            low,
            std::ptr::null(),
            line.as_mut_ptr(),
            std::ptr::null(),
            std::ptr::null(),
            0,
            CREATE_NO_WINDOW,
            std::ptr::null(),
            std::ptr::null(),
            &si,
            &mut pi,
        );
        std::env::remove_var(LOW_HELPER);
        assert_ne!(
            ok,
            0,
            "starting the Low helper: {}",
            std::io::Error::last_os_error()
        );
        assert_eq!(WaitForSingleObject(pi.hProcess, INFINITE), WAIT_OBJECT_0);
        let mut code = 0u32;
        GetExitCodeProcess(pi.hProcess, &mut code);
        CloseHandle(pi.hProcess);
        CloseHandle(pi.hThread);
        CloseHandle(low);
        CloseHandle(own);
        assert_eq!(code, 0, "the Low helper's {scenario} failed");
    }
}

// A Low process that finds no owner, and has no at-claude host to wait for it, says so at
// once and starts none; one at Medium or above has the world start one.
#[test]
fn only_medium_starts_the_owner() {
    if std::env::var(LOW_HELPER).is_ok() {
        return;
    }
    let _env = crate::tests::ENV.lock().unwrap_or_else(|e| e.into_inner());
    let base = std::env::temp_dir().join(format!("lo{}", std::process::id()));
    std::fs::create_dir_all(&base).unwrap();
    let state = base.to_string_lossy().into_owned();
    run_low("no-owner", &state);
    if own_level() < LEVEL_MEDIUM {
        let _ = std::fs::remove_dir_all(&base);
        return;
    }
    // SAFETY: the tests that read the environment hold ENV.
    unsafe { std::env::set_var("XDG_STATE_HOME", &state) };
    let started = Arc::new(AtomicBool::new(false));
    *SETTINGS.lock().unwrap() = Some(counting(started.clone()));
    let got = call_discard("changed", &None::<()>);
    *SETTINGS.lock().unwrap() = None;
    let _ = std::fs::remove_dir_all(&base);
    assert!(got.is_err(), "no owner answered, yet the call worked");
    assert!(
        started.load(Ordering::SeqCst),
        "a Medium process finding no owner didn't start one"
    );
}
