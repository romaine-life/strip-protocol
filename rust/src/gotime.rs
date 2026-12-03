//! Times as the strip says them, worked as Go's `time` package works them: a Duration's
//! nanoseconds wrap past int64 as Go's multiplication does, and Round rounds half away from
//! zero.

use jiff::Zoned;
use jiff::tz::TimeZone;

const SECOND: i64 = 1_000_000_000;
const MINUTE: i64 = 60 * SECOND;
const HOUR: i64 = 60 * MINUTE;

/// Go's `Duration.Round(m)`.
fn round(d: i64, m: i64) -> i64 {
    if m <= 0 {
        return d;
    }
    let mut r = d % m;
    let less_than_half = |r: i64, m: i64| (r as u64).wrapping_add(r as u64) < m as u64;
    if d < 0 {
        r = -r;
        if less_than_half(r, m) {
            return d + r;
        }
        let d1 = d.wrapping_sub(m).wrapping_add(r);
        if d1 < d {
            return d1;
        }
        return i64::MIN;
    }
    if less_than_half(r, m) {
        return d - r;
    }
    let d1 = d.wrapping_add(m).wrapping_sub(r);
    if d1 > d {
        return d1;
    }
    i64::MAX
}

/// Go's `Duration.Minutes()`.
fn minutes(d: i64) -> f64 {
    (d / MINUTE) as f64 + (d % MINUTE) as f64 / 60e9
}

/// Go's `Duration.Hours()`.
fn hours(d: i64) -> f64 {
    (d / HOUR) as f64 + (d % HOUR) as f64 / (60.0 * 60.0 * 1e9)
}

/// Go's `int(f)` of a float: toward zero, and what amd64's conversion gives out of range.
fn go_int(f: f64) -> i64 {
    if f.is_nan() || f >= 9.223_372_036_854_776e18 || f < -9.223_372_036_854_776e18 {
        return i64::MIN;
    }
    f as i64
}

/// Seconds as the strip says them: `45s`, `12m`, `1h05m`.
pub fn took(seconds: i64) -> String {
    let d = seconds.wrapping_mul(SECOND);
    if d < MINUTE {
        return format!("{seconds}s");
    }
    if d < HOUR {
        return format!("{}m", go_int(minutes(round(d, MINUTE))));
    }
    let m = go_int(minutes(d));
    format!("{}h{:02}m", go_int(hours(d)), m.wrapping_rem(60))
}

/// The zone Go's `time.Local` stands for: this PC's. On Windows Go builds it from the PC's
/// time zone information, its current rule for every year, not from the IANA database's
/// history, so a time before the rule changed (US 2007) reads as Go reads it.
pub fn local() -> TimeZone {
    static LOCAL: std::sync::OnceLock<TimeZone> = std::sync::OnceLock::new();
    LOCAL.get_or_init(system_zone).clone()
}

#[cfg(not(windows))]
fn system_zone() -> TimeZone {
    TimeZone::system()
}

#[cfg(windows)]
fn system_zone() -> TimeZone {
    use windows_sys::Win32::System::Time::{GetTimeZoneInformation, TIME_ZONE_INFORMATION};
    // SAFETY: zeroed plain data the call fills.
    let mut i: TIME_ZONE_INFORMATION = unsafe { std::mem::zeroed() };
    // SAFETY: i is the structure the call takes.
    if unsafe { GetTimeZoneInformation(&mut i) } == u32::MAX {
        return TimeZone::UTC;
    }
    let offset = |minutes: i32| {
        let sign = if minutes < 0 { "-" } else { "+" };
        let m = minutes.unsigned_abs();
        format!("{sign}{}:{:02}", m / 60, m % 60)
    };
    if i.StandardDate.wMonth == 0 {
        return TimeZone::posix(&format!("<STD>{}", offset(i.Bias))).unwrap_or(TimeZone::UTC);
    }
    let rule = |d: &windows_sys::Win32::Foundation::SYSTEMTIME| {
        format!(
            "M{}.{}.{}/{}:{:02}:{:02}",
            d.wMonth, d.wDay, d.wDayOfWeek, d.wHour, d.wMinute, d.wSecond
        )
    };
    let tz = format!(
        "<STD>{}<DST>{},{},{}",
        offset(i.Bias + i.StandardBias),
        offset(i.Bias + i.DaylightBias),
        rule(&i.DaylightDate),
        rule(&i.StandardDate)
    );
    TimeZone::posix(&tz).unwrap_or(TimeZone::UTC)
}

/// A moment as the post says it: the time of day, with the date on a day other than now's,
/// both in now's zone.
pub fn clock_at(at: i64, now: &Zoned) -> String {
    let Ok(ts) = jiff::Timestamp::from_second(at) else {
        return String::new();
    };
    let t = ts.to_zoned(now.time_zone().clone());
    let hour = match t.hour() % 12 {
        0 => 12,
        h => h,
    };
    let ampm = if t.hour() < 12 { "AM" } else { "PM" };
    let clock = format!("{hour}:{:02} {ampm}", t.minute());
    if t.day_of_year() == now.day_of_year() && t.year() == now.year() {
        return clock;
    }
    const MONTHS: [&str; 12] = [
        "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec",
    ];
    format!("{} {} {clock}", MONTHS[t.month() as usize - 1], t.day())
}

/// now at the Unix second `at`, in this PC's zone, as Go's `time.Unix(at, 0)` is.
pub fn unix_local(at: i64) -> Zoned {
    jiff::Timestamp::from_second(at)
        .unwrap_or(jiff::Timestamp::UNIX_EPOCH)
        .to_zoned(local())
}

#[cfg(test)]
mod tests {
    use super::*;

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
        ] {
            assert_eq!(took(s), want, "{s}");
        }
    }
}
