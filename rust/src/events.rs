//! The workflow runs and jobs a pr-events message carries (FORGEJO-56).

use gojson::go_struct;
use std::collections::BTreeMap;

go_struct! {
    /// The workflow run a pr-events run message carries.
    pub struct RunEvent as "records.RunEvent" {
        pub id: i64 = "id" as "int64",
        pub number: i64 = "number" as "int",
        pub workflow: String = "workflow" as "string",
        pub event: String = "event" as "string",
        pub status: String = "status" as "string",
        pub url: String = "url" as "string",
    }
}

go_struct! {
    /// The job a pr-events run message carries when a job changed.
    pub struct JobEvent as "records.JobEvent" {
        pub id: i64 = "id" as "int64",
        pub attempt: i64 = "attempt" as "int",
        pub name: String = "name" as "string",
        pub status: String = "status" as "string",
        /// Go's nil slice is none, written as null.
        pub labels: Option<Vec<String>> = "labels" as "[]string",
        pub url: String = "url" as "string",
        /// The job-level outputs its attempt set (SO-4); Go's nil map is none, written as null.
        pub outputs: Option<BTreeMap<String, String>> = "outputs" as "map[string]string",
    }
}

impl JobEvent {
    /// The job's `delivered` output: what it says it delivered, "" for nothing.
    pub fn delivered(&self) -> &str {
        self.outputs
            .as_ref()
            .and_then(|o| o.get("delivered"))
            .map_or("", String::as_str)
    }
}
