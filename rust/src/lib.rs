//! The Go package `forgejo.romaine.life/romaine-life/strip-protocol` in Rust, beside it in this
//! repository. Empty for now: the repository runs the Rust checks, which need a crate on
//! main, and the package's parts follow, each proven against the Go (ATT-100).

#[cfg(test)]
mod tests {
    /// The crate builds and its tests run, so the Rust checks have something to check.
    #[test]
    fn the_crate_builds() {
        assert_eq!(env!("CARGO_PKG_NAME"), "strip-protocol");
    }
}
