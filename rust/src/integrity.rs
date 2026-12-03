//! A process's integrity level, for whom it may ask: on Windows a Claude session and
//! everything it runs are Low; Nelson's own processes are Medium. Elsewhere the socket's
//! folder (0700) is the only gate, and every peer is the user's own.

/// A process's integrity level, its mandatory label's RID (winnt.h).
pub type Level = u32;

pub const LEVEL_LOW: Level = 0x1000;
pub const LEVEL_MEDIUM: Level = 0x2000;

/// This process's integrity level, Medium where there are none; one it can't read counts as
/// Low.
pub fn own_level() -> Level {
    imp::own_level()
}

#[cfg(windows)]
pub use imp::Process;

#[cfg(not(windows))]
mod imp {
    pub fn own_level() -> super::Level {
        super::LEVEL_MEDIUM
    }
}

#[cfg(windows)]
mod imp {
    use super::{LEVEL_LOW, Level};
    use windows_sys::Win32::Foundation::{
        CloseHandle, ERROR_INSUFFICIENT_BUFFER, FILETIME, GetLastError, HANDLE,
    };
    use windows_sys::Win32::Security::{
        GetSidSubAuthority, GetSidSubAuthorityCount, GetTokenInformation, TOKEN_MANDATORY_LABEL,
        TOKEN_QUERY, TokenIntegrityLevel,
    };
    use windows_sys::Win32::System::Threading::{
        GetProcessTimes, OpenProcess, OpenProcessToken, PROCESS_QUERY_LIMITED_INFORMATION,
        QueryFullProcessImageNameW,
    };

    fn last_error() -> String {
        crate::client::os_text(&std::io::Error::last_os_error())
    }

    /// A token's integrity level, its mandatory label's RID.
    fn token_level(t: HANDLE) -> Result<Level, String> {
        let mut n: u32 = 0;
        // SAFETY: asking the size only, with no buffer.
        let ok =
            unsafe { GetTokenInformation(t, TokenIntegrityLevel, std::ptr::null_mut(), 0, &mut n) };
        // SAFETY: reads this thread's last error.
        if ok != 0 || unsafe { GetLastError() } != ERROR_INSUFFICIENT_BUFFER {
            return Err(format!(
                "reading the token's integrity level: {}",
                last_error()
            ));
        }
        let mut b = vec![0u64; (n as usize).div_ceil(8)];
        // SAFETY: b holds n bytes, 8-aligned for the label it receives.
        if unsafe { GetTokenInformation(t, TokenIntegrityLevel, b.as_mut_ptr().cast(), n, &mut n) }
            == 0
        {
            return Err(format!(
                "reading the token's integrity level: {}",
                last_error()
            ));
        }
        // SAFETY: the buffer holds a TOKEN_MANDATORY_LABEL whose SID points inside it.
        unsafe {
            let label = &*(b.as_ptr() as *const TOKEN_MANDATORY_LABEL);
            let sid = label.Label.Sid;
            let count = *GetSidSubAuthorityCount(sid);
            if count == 0 {
                return Err("the token's integrity label has no level".to_string());
            }
            Ok(*GetSidSubAuthority(sid, count as u32 - 1))
        }
    }

    pub fn own_level() -> Level {
        // GetCurrentProcessToken, an inline function in Windows' headers: the pseudo-handle
        // -4, which needs no closing.
        token_level(-4isize as HANDLE).unwrap_or(LEVEL_LOW)
    }

    /// A process held open: while it is, its id can't pass to another process.
    pub struct Process {
        pub pid: i64,
        h: HANDLE,
    }

    // The handle is only passed to the kernel.
    unsafe impl Send for Process {}
    unsafe impl Sync for Process {}

    impl Process {
        /// Holds process pid open to read it; dropping it lets it go.
        pub fn open(pid: i64) -> Result<Process, String> {
            if pid <= 0 || pid > u32::MAX as i64 {
                return Err(format!("no process {pid}"));
            }
            // SAFETY: a plain kernel call; a null handle is the failure.
            let h = unsafe { OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, 0, pid as u32) };
            if h.is_null() {
                return Err(format!("opening process {pid}: {}", last_error()));
            }
            Ok(Process { pid, h })
        }

        /// When the process started.
        pub fn created(&self) -> Result<jiff::Timestamp, String> {
            let z = FILETIME {
                dwLowDateTime: 0,
                dwHighDateTime: 0,
            };
            let (mut c, mut e, mut k, mut u) = (z, z, z, z);
            // SAFETY: four FILETIMEs to fill.
            if unsafe { GetProcessTimes(self.h, &mut c, &mut e, &mut k, &mut u) } == 0 {
                return Err(format!(
                    "reading process {}'s start: {}",
                    self.pid,
                    last_error()
                ));
            }
            let ticks = (c.dwHighDateTime as i64) << 32 | c.dwLowDateTime as i64;
            // 100-ns ticks since 1601, as Go's Filetime.Nanoseconds counts them.
            let ns = (ticks - 116_444_736_000_000_000) * 100;
            jiff::Timestamp::from_nanosecond(ns as i128).map_err(|e| e.to_string())
        }

        /// The full path of the program the process runs.
        pub fn image(&self) -> Result<String, String> {
            let mut buf = vec![0u16; 32768];
            let mut n = buf.len() as u32;
            // SAFETY: buf holds n characters.
            if unsafe { QueryFullProcessImageNameW(self.h, 0, buf.as_mut_ptr(), &mut n) } == 0 {
                return Err(format!(
                    "reading process {}'s program: {}",
                    self.pid,
                    last_error()
                ));
            }
            Ok(String::from_utf16_lossy(&buf[..n as usize]))
        }

        /// The id of the process that started this one.
        pub fn parent(&self) -> Result<i64, String> {
            use windows_sys::Wdk::System::Threading::{
                NtQueryInformationProcess, ProcessBasicInformation,
            };
            use windows_sys::Win32::System::Threading::PROCESS_BASIC_INFORMATION;
            // SAFETY: zeroed plain data, filled by the call.
            let mut info: PROCESS_BASIC_INFORMATION = unsafe { std::mem::zeroed() };
            // SAFETY: info is the size passed.
            let status = unsafe {
                NtQueryInformationProcess(
                    self.h,
                    ProcessBasicInformation,
                    (&mut info as *mut PROCESS_BASIC_INFORMATION).cast(),
                    std::mem::size_of::<PROCESS_BASIC_INFORMATION>() as u32,
                    std::ptr::null_mut(),
                )
            };
            if status < 0 {
                return Err(format!(
                    "reading process {}'s parent: NTSTATUS 0x{:08x}",
                    self.pid, status as u32
                ));
            }
            Ok(info.InheritedFromUniqueProcessId as i64)
        }

        /// The process's integrity level; one that can't be read is Low.
        pub fn level(&self) -> Level {
            self.read_level().unwrap_or(LEVEL_LOW)
        }

        /// The process's integrity level, or why it can't be read.
        pub fn read_level(&self) -> Result<Level, String> {
            let mut t: HANDLE = std::ptr::null_mut();
            // SAFETY: t receives the token.
            if unsafe { OpenProcessToken(self.h, TOKEN_QUERY, &mut t) } == 0 {
                return Err(format!(
                    "opening process {}'s token: {}",
                    self.pid,
                    last_error()
                ));
            }
            let level = token_level(t);
            // SAFETY: t is ours.
            unsafe { CloseHandle(t) };
            level
        }
    }

    impl Drop for Process {
        fn drop(&mut self) {
            // SAFETY: h is ours.
            unsafe { CloseHandle(self.h) };
        }
    }
}
