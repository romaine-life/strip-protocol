//! Finding a house program where at-update installed it (AHT-231), and having the world start
//! a role of its own.

use crate::{Error, gopath};
use at_language::{World, WorldError};

/// The path of the house program name ("strip-owner", "strip"), where the house says it
/// is installed: first every app's current folder at-update has registered, then this
/// process's PATH. On Windows name gets .exe.
pub fn find(name: &str) -> Result<String, Error> {
    find_in(name, &registered())
}

/// Each installed app and the folder at-update registered for it, as at-update answers
/// `at-update list` (AU-11; its record is its own store, which nothing else reads); none
/// where at-update isn't installed or can't answer.
fn registered() -> Vec<(String, String)> {
    let files = std::env::var("ProgramFiles").unwrap_or_else(|_| r"C:\Program Files".into());
    let exe = gopath::join(&[&files, "at-home", "at-update", "current", "at-update.exe"]);
    if !cfg!(windows) || std::fs::metadata(&exe).is_err() {
        return Vec::new();
    }
    let mut cmd = std::process::Command::new(&exe);
    cmd.arg("list").stdin(std::process::Stdio::null());
    #[cfg(windows)]
    {
        use std::os::windows::process::CommandExt;
        cmd.creation_flags(0x0800_0000); // CREATE_NO_WINDOW
    }
    match cmd.output() {
        Ok(out) if out.status.success() => listed_paths(&String::from_utf8_lossy(&out.stdout)),
        _ => Vec::new(),
    }
}

/// `at-update list`'s answer: each app and its registered folder (`path`), "" for none.
pub(crate) fn listed_paths(text: &str) -> Vec<(String, String)> {
    let Ok(table) = text.parse::<toml::Table>() else {
        return Vec::new();
    };
    table
        .into_iter()
        .map(|(app, t)| {
            let path = t.get("path").and_then(toml::Value::as_str).unwrap_or("");
            (app, path.to_string())
        })
        .collect()
}

pub(crate) fn find_in(name: &str, registered: &[(String, String)]) -> Result<String, Error> {
    let mut file = name.to_string();
    if cfg!(windows) && gopath::ext(&file).is_empty() {
        file += ".exe";
    }
    let path = in_records(&file, registered);
    if !path.is_empty() {
        return Ok(path);
    }
    match look_path(&file) {
        Ok(p) => Ok(p),
        Err(e) => Err(Error(format!(
            "{file} is in no app's folder in at-update's records (at-update list) and not on this process's PATH: {e}"
        ))),
    }
}

/// file in the first registered app's folder that has it, "" when none has it. The app named
/// for the program comes first; the rest follow by app name.
fn in_records(file: &str, registered: &[(String, String)]) -> String {
    let mut apps: Vec<&(String, String)> = registered.iter().collect();
    apps.sort();
    let own = file.strip_suffix(gopath::ext(file)).unwrap_or(file);
    if let Some(i) = apps.iter().position(|(a, _)| a == own)
        && i > 0
    {
        let a = apps.remove(i);
        apps.insert(0, a);
    }
    for (_, folder) in apps {
        if folder.is_empty() {
            continue;
        }
        let path = gopath::join(&[folder, file]);
        if std::fs::metadata(&path)
            .map(|m| m.is_file())
            .unwrap_or(false)
        {
            return path;
        }
    }
    String::new()
}

/// Go's `exec.LookPath(file)` for a file named without a folder, as find asks it.
pub(crate) fn look_path(file: &str) -> Result<String, String> {
    let quoted = crate::approval::go_quote(file);
    if cfg!(windows) {
        let exts = path_ext();
        if file.contains([':', '\\', '/']) {
            return find_executable(file, &exts).map_err(|e| format!("exec: {quoted}: {e}"));
        }
        let mut dot: Option<String> = None;
        if std::env::var_os("NoDefaultCurrentDirectoryInExePath").is_none()
            && let Ok(f) = find_executable(&gopath::join(&[".", file]), &exts)
        {
            dot = Some(f);
        }
        let path = std::env::var("path").unwrap_or_default();
        for dir in gopath::split_list(&path) {
            if dir.is_empty() {
                continue;
            }
            if let Ok(f) = find_executable(&gopath::join(&[&dir, file]), &exts) {
                if dot.is_some() && !gopath::is_abs(&f) {
                    return Err(format!(
                        "exec: {quoted}: cannot run executable found relative to current directory"
                    ));
                }
                if !gopath::is_abs(&f) {
                    return Err(format!(
                        "exec: {quoted}: cannot run executable found relative to current directory"
                    ));
                }
                return Ok(f);
            }
        }
        if dot.is_some() {
            return Err(format!(
                "exec: {quoted}: cannot run executable found relative to current directory"
            ));
        }
        return Err(format!(
            "exec: {quoted}: executable file not found in %PATH%"
        ));
    }
    if file.contains('/') {
        return if executable(file) {
            Ok(file.to_string())
        } else {
            Err(format!("exec: {quoted}: no such file or directory"))
        };
    }
    let path = std::env::var("PATH").unwrap_or_default();
    for dir in gopath::split_list(&path) {
        let dir = if dir.is_empty() { ".".to_string() } else { dir };
        let p = gopath::join(&[&dir, file]);
        if executable(&p) {
            if !gopath::is_abs(&p) {
                return Err(format!(
                    "exec: {quoted}: cannot run executable found relative to current directory"
                ));
            }
            return Ok(p);
        }
    }
    Err(format!(
        "exec: {quoted}: executable file not found in $PATH"
    ))
}

#[cfg(unix)]
fn executable(p: &str) -> bool {
    use std::os::unix::fs::PermissionsExt;
    std::fs::metadata(p)
        .map(|m| !m.is_dir() && m.permissions().mode() & 0o111 != 0)
        .unwrap_or(false)
}

#[cfg(not(unix))]
fn executable(p: &str) -> bool {
    std::fs::metadata(p).map(|m| !m.is_dir()).unwrap_or(false)
}

/// PATHEXT's extensions, lower-cased, Go's default where it is unset.
fn path_ext() -> Vec<String> {
    let x = std::env::var("PATHEXT").unwrap_or_default();
    let mut exts: Vec<String> = x
        .to_lowercase()
        .split(';')
        .filter(|e| !e.is_empty())
        .map(|e| {
            if e.starts_with('.') {
                e.to_string()
            } else {
                format!(".{e}")
            }
        })
        .collect();
    if exts.is_empty() {
        exts = [".com", ".exe", ".bat", ".cmd"]
            .map(str::to_string)
            .to_vec();
    }
    exts
}

fn chk_stat(f: &str) -> Result<(), String> {
    match std::fs::metadata(f) {
        Ok(m) if m.is_dir() => Err("permission denied".to_string()),
        Ok(_) => Ok(()),
        Err(_) => Err("file does not exist".to_string()),
    }
}

fn has_ext(file: &str) -> bool {
    let b = file.as_bytes();
    match file.rfind('.') {
        None => false,
        Some(i) => !b[i..].iter().any(|c| *c == b'\\' || *c == b'/'),
    }
}

/// Go's findExecutable on Windows: the file as named, then with each of PATHEXT's
/// extensions.
fn find_executable(file: &str, exts: &[String]) -> Result<String, String> {
    if exts.is_empty() {
        return chk_stat(file).map(|_| file.to_string());
    }
    if has_ext(file) && chk_stat(file).is_ok() {
        return Ok(file.to_string());
    }
    for e in exts {
        let f = format!("{file}{e}");
        if chk_stat(&f).is_ok() {
            return Ok(f);
        }
    }
    Err("file does not exist".to_string())
}

/// The PC's one world, Nelson's, which a caller outside every world reaches the owner through,
/// as every caller did before worlds told a process it is theirs.
pub const PC_WORLD: &str = "at";

/// What the language's connect_caller says when every world was asked and none counts the
/// process as its own (Go's ErrNoWorld; the Rust side has no variant of its own for it).
const IN_NO_WORLD: &str = "this process is in no world";

/// Connects to the world that starts the owner for this caller, and names it (Go's
/// ownerWorld): the world the caller runs in, which counts it as its own (connect_caller), so a
/// caller in a world not named at has the owner started there. A caller no world counts as its
/// own, with every world asked (a command over SSH, a scheduled task, a hook of a Claude
/// outside the world), reaches the PC's world; one that a world couldn't be asked about is an
/// error, never a guess.
pub fn owner_world() -> Result<(World, String), WorldError> {
    match World::connect_caller() {
        Ok(mine) => Ok((mine.world, mine.name)),
        Err(WorldError::Closed(why)) if why == IN_NO_WORLD => World::connect(PC_WORLD)
            .map(|w| (w, PC_WORLD.to_string()))
            .map_err(|e| {
                WorldError::Closed(format!(
                    "this process is in no world, and the PC's world {PC_WORLD} can't be reached: {e}"
                ))
            }),
        Err(e) => Err(e),
    }
}

/// Has the world this caller runs in (owner_world) start the owner, strip-owner serve, as a
/// role of its own, ready once it says it listens, and doesn't wait for it. One started while
/// another runs ends at once; while another is leaving, it waits to take its place
/// (strip-owner's serve). A caller that needs the owner up waits for it with await_owner
/// instead.
pub fn start() -> Result<(), Error> {
    let (w, _) = owner_world().map_err(|e| Error(format!("starting strip-owner: {e}")))?;
    crate::awaiting::start_owner_in(&w).map(|_| ())
}

/// Has the world this process is in start its role name with args, and doesn't wait for it
/// (start_in).
pub fn role_start(name: &str, args: &[&str]) -> Result<(), Error> {
    start_in(|| World::connect_caller().map(|m| m.world), name, args)
}

/// role_start, by the name it had while every program shipped beside strip-owner.
#[deprecated(note = "use role_start")]
pub fn start_beside(name: &str, args: &[&str]) -> Result<(), Error> {
    role_start(name, args)
}

/// Asks a world to start role name with args (at_language::role::start). Every program that
/// reaches strip-owner is a role of the world's one executable, so the world runs the role from
/// its own build's ordos.exe, never a program found by name (ordos.md 2.1). And the world starts
/// it, in a container of its own the world owns, rather than this process starting it detached:
/// a process that must outlive its starter asks the world to start it as a role, and never
/// leaves its starter's job or console (kb ordos-container-is-lifetime).
fn start_in(
    world: impl FnOnce() -> Result<World, WorldError>,
    name: &str,
    args: &[&str],
) -> Result<(), Error> {
    let w = world().map_err(|e| Error(format!("starting {name}: {e}")))?;
    at_language::role::start(&w, name, args)
        .map(|_| ())
        .map_err(|e| Error(format!("starting {name}: {e}")))
}

#[cfg(test)]
mod tests {
    use super::*;

    /// A temp folder of its own, removed when dropped.
    pub(crate) struct Temp(pub std::path::PathBuf);

    impl Temp {
        pub fn new(tag: &str) -> Temp {
            static N: std::sync::atomic::AtomicUsize = std::sync::atomic::AtomicUsize::new(0);
            let n = N.fetch_add(1, std::sync::atomic::Ordering::SeqCst);
            let p = std::env::temp_dir().join(format!("sp-{tag}-{}-{n}", std::process::id()));
            let _ = std::fs::remove_dir_all(&p);
            std::fs::create_dir_all(&p).unwrap();
            Temp(p)
        }
        pub fn s(&self) -> String {
            self.0.to_string_lossy().into_owned()
        }
    }

    impl Drop for Temp {
        fn drop(&mut self) {
            let _ = std::fs::remove_dir_all(&self.0);
        }
    }

    /// at-update v0.1.87's `list`, cut to an app with a registered folder and a mod.
    #[test]
    fn listed_paths_reads_at_update_list() {
        let text = r#"[strip-owner]
repo = "ordos/strip-owner"
tag = "v0.1.80"
kind = "program"
entry = "strip-owner.exe"
folder = 'C:\Program Files\at-home\strip-owner\current'
path = 'C:\Program Files\at-home\strip-owner\current'

[[strip-owner.logs]]
app = "strip-owner"
path = '%LOCALAPPDATA%\strip-owner\strip-owner.log'

[spirelens]
repo = "romaine-life/spirelens"
tag = "v0.5.16"
kind = "sts2-mod"
"#;
        let mut got = listed_paths(text);
        got.sort();
        assert_eq!(
            got,
            [
                ("spirelens".to_string(), String::new()),
                (
                    "strip-owner".to_string(),
                    r"C:\Program Files\at-home\strip-owner\current".to_string()
                ),
            ]
        );
        assert!(listed_paths("[x\n").is_empty());
    }

    // Find takes a program from the app at-update's records say ships it, whichever app
    // that is now, then from PATH, and says where it looked when neither has it.
    #[test]
    fn find_takes_the_program_from_the_records_then_path() {
        let _env = crate::tests::ENV.lock().unwrap_or_else(|e| e.into_inner());
        let exe = if cfg!(windows) { ".exe" } else { "" };
        let write = |path: &str, body: &str| {
            std::fs::create_dir_all(gopath::dir(path)).unwrap();
            std::fs::write(path, body).unwrap();
            #[cfg(unix)]
            {
                use std::os::unix::fs::PermissionsExt;
                std::fs::set_permissions(path, std::fs::Permissions::from_mode(0o755)).unwrap();
            }
        };
        let records = std::cell::RefCell::new(Vec::<(String, String)>::new());
        let record = |_: &str, app: &str, folder: &str| {
            records
                .borrow_mut()
                .push((app.to_string(), folder.to_string()));
        };
        struct L {
            registered: String,
            tools: String,
            own: String,
            on_path: String,
        }
        type Setup = fn(&L, &dyn Fn(&str, &str), &dyn Fn(&str, &str, &str), &str);
        type Want = fn(&L, &str) -> String;
        let cases: Vec<(&str, Setup, Want)> = vec![
            (
                "in at-home-tools' record",
                |l, w, r, exe| {
                    r(&l.registered, "at-home-tools", &l.tools);
                    w(
                        &gopath::join(&[&l.tools, &format!("strip-owner{exe}")]),
                        "x",
                    );
                    let other = Temp::new("other");
                    r(&l.registered, "pull-request", &other.s());
                    std::mem::forget(other);
                },
                |l, exe| gopath::join(&[&l.tools, &format!("strip-owner{exe}")]),
            ),
            (
                "in its own app's record",
                |l, w, r, exe| {
                    r(&l.registered, "at-home-tools", &l.tools);
                    w(&gopath::join(&[&l.tools, &format!("strip{exe}")]), "x");
                    r(&l.registered, "strip-owner", &l.own);
                    w(&gopath::join(&[&l.own, &format!("strip-owner{exe}")]), "x");
                },
                |l, exe| gopath::join(&[&l.own, &format!("strip-owner{exe}")]),
            ),
            (
                "its own app wins while at-home-tools still ships it too",
                |l, w, r, exe| {
                    r(&l.registered, "at-home-tools", &l.tools);
                    w(
                        &gopath::join(&[&l.tools, &format!("strip-owner{exe}")]),
                        "x",
                    );
                    r(&l.registered, "strip-owner", &l.own);
                    w(&gopath::join(&[&l.own, &format!("strip-owner{exe}")]), "x");
                },
                |l, exe| gopath::join(&[&l.own, &format!("strip-owner{exe}")]),
            ),
            (
                "a record wins over a PATH from before the install",
                |l, w, r, exe| {
                    r(&l.registered, "strip-owner", &l.own);
                    w(&gopath::join(&[&l.own, &format!("strip-owner{exe}")]), "x");
                    w(
                        &gopath::join(&[&l.on_path, &format!("strip-owner{exe}")]),
                        "x",
                    );
                },
                |l, exe| gopath::join(&[&l.own, &format!("strip-owner{exe}")]),
            ),
            (
                "no record has it, PATH does",
                |l, w, r, exe| {
                    r(&l.registered, "at-home-tools", &l.tools);
                    r(&l.registered, "broken", "");
                    w(
                        &gopath::join(&[&l.on_path, &format!("strip-owner{exe}")]),
                        "x",
                    );
                },
                |l, exe| gopath::join(&[&l.on_path, &format!("strip-owner{exe}")]),
            ),
            (
                "no records at all, PATH has it",
                |l, w, _r, exe| {
                    let _ = std::fs::remove_dir(&l.registered);
                    w(
                        &gopath::join(&[&l.on_path, &format!("strip-owner{exe}")]),
                        "x",
                    );
                },
                |l, exe| gopath::join(&[&l.on_path, &format!("strip-owner{exe}")]),
            ),
            (
                "found nowhere",
                |l, w, r, exe| {
                    r(&l.registered, "at-home-tools", &l.tools);
                    w(&gopath::join(&[&l.tools, &format!("strip{exe}")]), "x");
                },
                |_, _| String::new(),
            ),
        ];
        let saved_path = std::env::var_os("PATH");
        for (name, setup, want) in cases {
            let (base, tools, own, on_path) = (
                Temp::new("reg"),
                Temp::new("tools"),
                Temp::new("own"),
                Temp::new("path"),
            );
            let l = L {
                registered: gopath::join(&[&base.s(), "registered"]),
                tools: tools.s(),
                own: own.s(),
                on_path: on_path.s(),
            };
            std::fs::create_dir_all(&l.registered).unwrap();
            // SAFETY: the tests that read the environment hold ENV.
            unsafe { std::env::set_var("PATH", &l.on_path) };
            records.borrow_mut().clear();
            setup(&l, &write, &record, exe);
            let got = find_in("strip-owner", &records.borrow());
            let want = want(&l, exe);
            if want.is_empty() {
                let e = got.expect_err(name).to_string();
                assert!(
                    e.contains("at-update list") && e.contains("PATH"),
                    "{name}: {e}"
                );
                continue;
            }
            let got = got.unwrap_or_else(|e| panic!("{name}: {e}"));
            assert!(
                got.eq_ignore_ascii_case(&want),
                "{name}: got {got}, want {want}"
            );
        }
        // SAFETY: as above.
        unsafe {
            match saved_path {
                Some(p) => std::env::set_var("PATH", p),
                None => std::env::remove_var("PATH"),
            }
        }
    }
}
