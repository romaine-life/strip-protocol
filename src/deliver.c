// A PR handed over isn't finished when it merges: strip-owner follows it until it is delivered
// (AHT-69). The Go's deliver.go, its words kept exactly.
#include "internal.h"

// template with each {n} replaced by args[n], appended to out: the Rust's format! strings, kept
// whole so their words read as they did.
static void fill(struct buf *out, const char *template, const str *args) {
    for (size_t i = 0; template[i] != 0;) {
        if (template[i] == '{' && template[i + 1] >= '0' && template[i + 1] <= '9' && template[i + 2] == '}') {
            buf_put(out, args[template[i + 1] - '0']);
            i += 3;
            continue;
        }
        buf_put_byte(out, template[i]);
        i++;
    }
}

int64_t sproto_usual_of(struct sproto_usual usual, str repo, str stage) {
    return usual.seconds == nullptr ? 0 : usual.seconds(usual.context, repo, stage);
}

void sproto_step_key(str stage, str repo, struct buf *out) {
    buf_put(out, stage);
    buf_put_byte(out, ' ');
    buf_put(out, repo);
}

// ---- when and how long

// Days since 1970-01-01 to the civil date (Howard Hinnant's days_from_civil, inverted).
static void civil(int64_t days, int64_t *year, int *month, int *day) {
    days += 719468;
    int64_t era = (days >= 0 ? days : days - 146096) / 146097;
    int64_t doe = days - era * 146097;
    int64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    int64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    int64_t mp = (5 * doy + 2) / 153;
    *day = (int)(doy - (153 * mp + 2) / 5 + 1);
    *month = (int)(mp < 10 ? mp + 3 : mp - 9);
    *year = yoe + era * 400 + (*month <= 2 ? 1 : 0);
}

static int64_t floor_div(int64_t a, int64_t b) {
    int64_t q = a / b;
    return (a % b != 0 && (a < 0) != (b < 0)) ? q - 1 : q;
}

void sproto_clock_at(int64_t at, struct sproto_clock now, struct buf *out) {
    int32_t (*offset)(int64_t) = now.offset != nullptr ? now.offset : platform_utc_offset;
    int64_t local = at + offset(at);
    int64_t here = now.now + offset(now.now);
    int64_t day = floor_div(local, 86400);
    int64_t today = floor_div(here, 86400);
    int64_t second = local - day * 86400;
    int hour = (int)(second / 3600);
    int minute = (int)(second / 60 % 60);
    int hour12 = hour % 12 == 0 ? 12 : hour % 12;
    const char *half = hour < 12 ? "AM" : "PM";
    if (day == today) {
        buf_format(out, "%d:%02d %s", hour12, minute, half);
        return;
    }
    static const char *const months[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                         "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    int64_t year;
    int month;
    int mday;
    civil(day, &year, &month, &mday);
    buf_format(out, "%s %d %d:%02d %s", months[month - 1], mday, hour12, minute, half);
}

void sproto_took(int64_t seconds, struct buf *out) {
    // A Duration's nanoseconds, wrapping past int64 as Go's multiplication does.
    int64_t d = (int64_t)((uint64_t)seconds * UINT64_C(1000000000));
    const int64_t minute = INT64_C(60000000000);
    const int64_t hour = 60 * minute;
    if (d < minute) {
        buf_format(out, "%llds", (long long)seconds);
        return;
    }
    if (d < hour) {
        // Go's Round(Minute): halves away from zero.
        int64_t r = d % minute;
        int64_t rounded = r + r < minute ? d - r : d + (minute - r);
        buf_format(out, "%lldm", (long long)(rounded / minute));
        return;
    }
    buf_format(out, "%lldh%02lldm", (long long)(d / hour), (long long)(d / minute % 60));
}

// ---- a PC's result

void sproto_pc_result_text(const struct sproto_pc_result *r, str tool, struct buf *out) {
    struct buf runs;
    buf_init(&runs, alloc_heap());
    if (r->runs.len > 0) {
        buf_put(&runs, STR(", runs "));
        buf_put(&runs, buf_str(&r->runs));
    }
    buf_put(out, tool);
    if (r->version.len > 0) {
        buf_put_byte(out, ' ');
        buf_put(out, buf_str(&r->version));
    } else if (r->failed.len > 0) {
        buf_put(out, STR(": failed"));
        buf_put(out, buf_str(&runs));
    } else if (r->away) {
        buf_put(out, STR(": checked out"));
        buf_put(out, buf_str(&runs));
    } else {
        buf_put(out, STR(": no word"));
        buf_put(out, buf_str(&runs));
    }
    buf_drop(&runs);
}

// The PC is still being waited for.
static bool pc_waited(const struct sproto_pc_result *r) {
    return r->version.len == 0 && r->failed.len == 0 && !r->away;
}

// ---- a target's way

// The module and version a target needs, the version cut to 7 where it is a commit.
struct needs {
    str module;
    struct buf version;
    bool commit;
};

static void needs_of(const struct sproto_target *t, struct needs *out) {
    str version;
    (void)sproto_cut(buf_str(&t->needs), STR(" "), &out->module, &version);
    out->commit = version.len == 40;
    buf_init(&out->version, alloc_heap());
    if (out->commit) {
        sproto_short(version, 7, &out->version);
    } else {
        buf_put(&out->version, version);
    }
}

str sproto_target_applier_name(const struct sproto_target *t) {
    return t->applier.len == 0 ? STR("homesvc/nas") : buf_str(&t->applier);
}

void sproto_target_apps_name(const struct sproto_target *t, struct buf *out) {
    if (t->apps.len <= 2) {
        for (size_t i = 0; i < t->apps.len; i++) {
            if (i > 0) {
                buf_put(out, STR(" and "));
            }
            buf_put(out, buf_str(&t->apps.items[i]));
        }
        return;
    }
    str base = sproto_path_base(buf_str(&t->repo));
    buf_format(out, "%.*s's %zu apps", (int)base.len, base.ptr, t->apps.len);
}

str sproto_target_installer(const struct sproto_target *t) {
    (void)t;
    return STR("at-update");
}

static str delivery_job(void) {
    return STR("pipeline-templates' release suite, job deliver");
}

static void waiting_set(struct sproto_waiting *w, str step, str stage) {
    w->step = step;
    w->stage = stage;
}

void sproto_target_waiting(const struct sproto_target *t, struct allocator *a, struct sproto_waiting *w) {
    buf_init(&w->doing, a);
    buf_init(&w->subject, a);
    w->step = STR("");
    w->stage = STR("");
    str name = sproto_path_base(buf_str(&t->repo));
    if (!t->released && t->needs.len > 0) {
        struct needs nd;
        needs_of(t, &nd);
        str module = sproto_path_base(nd.module);
        str version = buf_str(&nd.version);
        if (nd.commit && t->started == 0 && !t->queue_bumps) {
            fill(&w->doing, "Forgejo copying {0} {1}", (str[]){module, version});
            fill(&w->subject, "{0} {1}", (str[]){module, version});
            waiting_set(w, STR(SPROTO_STEP_COPYING), STR(SPROTO_STAGE_DOWNSTREAM));
        } else {
            fill(&w->doing, "{0} taking {1} {2}", (str[]){name, module, version});
            fill(&w->subject, "{0} \xE2\x86\x90 {1} {2}", (str[]){name, module, version});
            waiting_set(w, STR(SPROTO_STEP_TAKING), STR(SPROTO_STAGE_DOWNSTREAM));
        }
        buf_drop(&nd.version);
        return;
    }
    if (!t->released) {
        fill(&w->doing, "releasing {0}", (str[]){name});
        buf_put(&w->subject, name);
        waiting_set(w, STR(SPROTO_STEP_RELEASING), STR(SPROTO_STAGE_RELEASE));
        return;
    }
    if (!t->deployed && t->apps.len > 0) {
        sproto_target_apps_name(t, &w->doing);
        buf_put(&w->doing, STR(" rolling out on the cluster"));
        sproto_target_apps_name(t, &w->subject);
        waiting_set(w, STR(SPROTO_STEP_ROLLING_OUT), STR(SPROTO_STAGE_CLUSTER));
        return;
    }
    if (!t->deployed) {
        fill(&w->doing, "reading the cluster for {0}", (str[]){name});
        buf_put(&w->subject, name);
        waiting_set(w, STR(SPROTO_STEP_READING), STR(SPROTO_STAGE_CLUSTER));
        return;
    }
    if (t->applier.len > 0 && !t->applied) {
        fill(&w->doing, "{0} applying {1}", (str[]){buf_str(&t->applier), name});
        buf_put(&w->subject, name);
        waiting_set(w, STR(SPROTO_STEP_APPLYING), STR(SPROTO_STAGE_APPLY));
        return;
    }
    if (t->tool.len > 0 && !t->done) {
        fill(&w->doing, "installing {0} {1}", (str[]){buf_str(&t->tool), buf_str(&t->tag)});
        bool first = true;
        for (size_t i = 0; i < t->pcs.len; i++) {
            if (!pc_waited(&t->pcs.items[i])) {
                continue;
            }
            buf_put(&w->doing, first ? STR(" on ") : STR(", "));
            buf_put(&w->doing, buf_str(&t->pcs.items[i].name));
            first = false;
        }
        fill(&w->subject, "{0} {1}", (str[]){buf_str(&t->tool), buf_str(&t->tag)});
        waiting_set(w, STR(SPROTO_STEP_INSTALLING), STR(SPROTO_STAGE_INSTALL));
    }
}

void sproto_waiting_drop(struct sproto_waiting *w) {
    buf_drop(&w->doing);
    buf_drop(&w->subject);
}

void sproto_target_step(const struct sproto_target *t, struct buf *doing, struct buf *stage) {
    struct sproto_waiting w;
    sproto_target_waiting(t, alloc_heap(), &w);
    buf_put(doing, buf_str(&w.doing));
    buf_put(stage, w.stage);
    sproto_waiting_drop(&w);
}

void sproto_target_does(const struct sproto_target *t, struct buf *out) {
    struct sproto_waiting w;
    sproto_target_waiting(t, alloc_heap(), &w);
    sproto_target_does_stage(t, w.stage, out);
    sproto_waiting_drop(&w);
}

// What releasing the target does.
static void releases(const struct sproto_target *t, struct buf *out) {
    str name = sproto_path_base(buf_str(&t->repo));
    str installer = sproto_target_installer(t);
    if (t->delivers) {
        fill(out,
             "the release run on {0}'s main publishes its release, then runs {1} on every home PC its at-app.json "
             "targets ({2}) and passes only once each targeted PC's {1} has taken the release, a PC "
             "home-sync/checked-out.json lists as away excepted",
             (str[]){name, installer, delivery_job()});
        return;
    }
    fill(out,
         "the runs on {0}'s main publish a release carrying the change, or apply it, as each run's jobs report "
         "(their delivered output), or strip-owner starts its release workflow where only a start runs it; when they "
         "pass having released nothing of it, its main CI stands for its release; a failed run is carried only by a "
         "later run of its workflow, on a commit holding the change, that delivered it",
         (str[]){name});
}

void sproto_target_does_stage(const struct sproto_target *t, str stage, struct buf *out) {
    str name = sproto_path_base(buf_str(&t->repo));
    str installer = sproto_target_installer(t);
    struct buf rel;
    buf_init(&rel, alloc_heap());
    if (sproto_is(stage, SPROTO_STAGE_DOWNSTREAM)) {
        struct needs nd;
        needs_of(t, &nd);
        struct buf wants;
        buf_init(&wants, alloc_heap());
        fill(&wants, "{0} {1}", (str[]){sproto_path_base(nd.module), buf_str(&nd.version)});
        releases(t, &rel);
        if (t->queue_bumps) {
            fill(out,
                 "anvil writes {0}'s dependency bump to {1} onto its main as one commit once that release is tagged, "
                 "or says on the PR it landed why it couldn't; strip-owner reads {0}'s main on each look, which a push "
                 "there brings, until its go.mod requires {1} or newer; then {2}",
                 (str[]){name, buf_str(&wants), buf_str(&rel)});
        } else {
            if (nd.commit && t->started == 0 && !t->released) {
                fill(out,
                     "Forgejo's copy of {0} has to hold commit {1} before strip-owner starts {2}'s take-up; then ",
                     (str[]){nd.module, buf_str(&nd.version), name});
            }
            fill(out,
                 "{0}'s take-up run opens a PR moving its go.mod to {1}, which Forgejo's scheduled merge lands on its "
                 "main; then {2}",
                 (str[]){name, buf_str(&wants), buf_str(&rel)});
        }
        buf_drop(&wants);
        buf_drop(&nd.version);
    } else if (sproto_is(stage, SPROTO_STAGE_RELEASE)) {
        releases(t, out);
    } else if (sproto_is(stage, SPROTO_STAGE_CLUSTER)) {
        if (t->apps.len == 0) {
            fill(out,
                 "strip-owner reads the cluster's Argo CD apps for any built from {0}; with none, nothing on the "
                 "cluster is waited for",
                 (str[]){name});
        } else {
            struct buf apps;
            buf_init(&apps, alloc_heap());
            sproto_target_apps_name(t, &apps);
            fill(out,
                 "Argo CD syncs {0} to a commit holding the change; the step ends when each is Synced and Healthy and "
                 "runs {1}'s images at their releases or later",
                 (str[]){buf_str(&apps), name});
            buf_drop(&apps);
        }
    } else if (sproto_is(stage, SPROTO_STAGE_APPLY)) {
        fill(out,
             "{0} applies {1} where it runs and reports each apply on ntfy's activity topic; the step ends at a report "
             "naming a commit that holds the change as applied",
             (str[]){sproto_target_applier_name(t), name});
    } else if (sproto_is(stage, SPROTO_STAGE_INSTALL)) {
        struct buf what;
        buf_init(&what, alloc_heap());
        buf_put(&what, t->tool.len == 0 ? name : buf_str(&t->tool));
        if (t->tag.len > 0) {
            buf_put_byte(&what, ' ');
            buf_put(&what, buf_str(&t->tag));
        }
        if (t->pcs.len > 0) {
            fill(out,
                 "{0} on each home PC the app's at-app.json targets (of shell-config-profile-home's "
                 "machine/state.json) installs {1} and says so on ntfy's activity topic; a PC's word is that, or the "
                 "release run's delivery job's line for it naming the app at the release (its cleanup lines aren't its "
                 "result), or once the job ends, its run there finishing; the step ends when every targeted PC has "
                 "installed it, a PC pipeline-templates' home-sync/checked-out.json lists as away not waited for, and "
                 "a PC that failed holds it, told as Install failed, until it takes the release (AGT-81, AGT-84)",
                 (str[]){installer, buf_str(&what)});
        } else {
            fill(out,
                 "{0} installs {1} on this PC; the step ends when this PC's " SPROTO_INSTALLED_RECORD
                 " lists it at that release or later. strip-owner reads no other PC's installs",
                 (str[]){installer, buf_str(&what)});
        }
        if (t->delivers) {
            fill(out, "; the release run's delivery job already ran {0} on every targeted PC", (str[]){installer});
        }
        buf_drop(&what);
    }
    buf_drop(&rel);
}

void sproto_target_did(const struct sproto_target *t, str stage, struct buf *out) {
    str name = sproto_path_base(buf_str(&t->repo));
    str installer = sproto_target_installer(t);
    struct buf pcs;
    buf_init(&pcs, alloc_heap());
    if (t->delivers) {
        fill(&pcs,
             ", then ran {0} on every home PC its at-app.json targets ({1}), passing only once each targeted PC's {0} "
             "had taken it, a PC home-sync/checked-out.json lists as away excepted",
             (str[]){installer, delivery_job()});
    }
    if (sproto_is(stage, SPROTO_STAGE_RELEASE) || sproto_is(stage, SPROTO_STAGE_DOWNSTREAM)) {
        struct buf s;
        buf_init(&s, alloc_heap());
        if (t->needs.len > 0) {
            struct needs nd;
            needs_of(t, &nd);
            fill(&s, "{0}'s main took up {1} {2}; ", (str[]){name, sproto_path_base(nd.module), buf_str(&nd.version)});
            buf_drop(&nd.version);
        }
        str sv = buf_str(&s);
        if (t->tag.len > 0) {
            fill(out, "{0}{1}'s release run published {2}{3}", (str[]){sv, name, buf_str(&t->tag), buf_str(&pcs)});
        } else if (t->unreleased.len > 0) {
            fill(out, "{0}its run passed and made no release of it, so nothing of {1} is released or installed",
                 (str[]){sv, name});
        } else if (t->held.len > 0 && t->needs.len == 0) {
            fill(out,
                 "the run on {0}'s merge commit failed; strip-owner counted {1} as its release, as running a commit "
                 "that holds the change",
                 (str[]){name, buf_str(&t->held)});
        } else if (sproto_is(buf_str(&t->delivered), "applied") && t->needs.len == 0) {
            fill(out, "the tofu apply in the run on {0}'s merge commit applied it, as that run's job reported",
                 (str[]){name});
        } else if (sproto_is(buf_str(&t->delivered), "none") && t->needs.len == 0) {
            fill(out, "the runs on {0}'s merge commit passed and reported nothing in the change to deliver",
                 (str[]){name});
        } else {
            fill(out, "{0}the runs on {1}'s main passed without a release of it, so its main CI stands for its release",
                 (str[]){sv, name});
        }
        buf_drop(&s);
    } else if (sproto_is(stage, SPROTO_STAGE_CLUSTER)) {
        struct buf apps;
        buf_init(&apps, alloc_heap());
        sproto_target_apps_name(t, &apps);
        fill(out, "Argo CD ran {0} Synced and Healthy at a commit holding the change", (str[]){buf_str(&apps)});
        buf_drop(&apps);
    } else if (sproto_is(stage, SPROTO_STAGE_APPLY)) {
        fill(out, "{0} reported on ntfy's activity topic applying a commit that holds the change",
             (str[]){sproto_target_applier_name(t)});
    } else if (sproto_is(stage, SPROTO_STAGE_INSTALL)) {
        if (t->pcs.len > 0) {
            fill(out,
                 "each targeted home PC's result, in the rows above, is its {0}'s word on ntfy's activity topic or the "
                 "release run's delivery job's line for it: installed, or checked out, which takes the release at that "
                 "PC's next catch-up; every other targeted PC took it (AGT-84)",
                 (str[]){installer});
        } else {
            str tool = t->tool.len == 0 ? name : buf_str(&t->tool);
            fill(out,
                 "this PC's " SPROTO_INSTALLED_RECORD " listed {0} at {1} or later; strip-owner read no other PC's "
                 "installs",
                 (str[]){tool, buf_str(&t->tag)});
            if (t->delivers) {
                buf_put(out, STR(": the other targeted PCs, but any listed away, took it in the release run's "
                                 "delivery job"));
            }
        }
    }
    buf_drop(&pcs);
}

void sproto_target_ahead(const struct sproto_target *t, struct buf *out) {
    str name = sproto_path_base(buf_str(&t->repo));
    struct sproto_waiting w;
    sproto_target_waiting(t, alloc_heap(), &w);
    str stage = w.stage;
    if (stage.len == 0) {
        sproto_waiting_drop(&w);
        return;
    }
    bool first = true;
    struct buf step;
    buf_init(&step, alloc_heap());
#define AHEAD_STEP()                                                                                               \
    do {                                                                                                           \
        if (!first) {                                                                                              \
            buf_put(out, STR("; then "));                                                                          \
        }                                                                                                          \
        buf_put(out, buf_str(&step));                                                                              \
        buf_clear(&step);                                                                                          \
        first = false;                                                                                             \
    } while (0)
    if (sproto_is(stage, SPROTO_STAGE_DOWNSTREAM) || sproto_is(stage, SPROTO_STAGE_RELEASE)) {
        buf_put(&step, STR("any repo whose go.mod requires its Go module takes the release up, each followed the "
                           "same way"));
        AHEAD_STEP();
    }
    bool cluster = sproto_is(stage, SPROTO_STAGE_CLUSTER);
    bool apply = sproto_is(stage, SPROTO_STAGE_APPLY);
    bool install = sproto_is(stage, SPROTO_STAGE_INSTALL);
    if (!cluster && !apply && !install) {
        if (t->apps.len > 0) {
            sproto_target_apps_name(t, &step);
            buf_put(&step, STR(" rolling it out on the cluster"));
        } else {
            fill(&step, "the cluster's Argo CD apps built from {0}, if any, rolling it out", (str[]){name});
        }
        AHEAD_STEP();
    }
    if (!apply && !install) {
        if (t->applier.len > 0) {
            fill(&step, "{0} applying it", (str[]){buf_str(&t->applier)});
        } else {
            fill(&step,
                 "what applies {0} where it runs, if anything does (homesvc on the NAS, or the applier its fleet entry "
                 "names), applying it",
                 (str[]){name});
        }
        AHEAD_STEP();
    }
    if (!install) {
        fill(&step, "{0} installing it on each home PC its at-app.json targets, where it is an app",
             (str[]){sproto_target_installer(t)});
        AHEAD_STEP();
    }
    buf_put(&step, STR("Release complete, once every repo the change reaches is done"));
    AHEAD_STEP();
#undef AHEAD_STEP
    buf_drop(&step);
    sproto_waiting_drop(&w);
}

void sproto_target_facts(const struct sproto_target *t, struct buf *does, struct buf *then) {
    sproto_target_does(t, does);
    sproto_target_ahead(t, then);
}

static void push_step(struct sproto_steps_done *out, struct allocator *a, str stage, int64_t at, int64_t took) {
    struct sproto_step_done *s = DECL_PUSH(*out, a);
    buf_init(&s->stage, a);
    buf_put(&s->stage, stage);
    s->at = at;
    s->took = took;
}

void sproto_target_steps_done(const struct sproto_target *t, struct allocator *a, struct sproto_steps_done *out) {
    if (t->steps.len > 0) {
        for (size_t i = 0; i < t->steps.len; i++) {
            push_step(out, a, buf_str(&t->steps.items[i].stage), t->steps.items[i].at, t->steps.items[i].took);
        }
        return;
    }
    if (t->released && (t->tag.len > 0 || t->unreleased.len > 0)) {
        push_step(out, a, t->needs.len == 0 ? STR(SPROTO_STAGE_RELEASE) : STR(SPROTO_STAGE_DOWNSTREAM), 0, 0);
    }
    if (t->deployed && t->apps.len > 0) {
        push_step(out, a, STR(SPROTO_STAGE_CLUSTER), 0, 0);
    }
    if (t->applied && t->applied_commit.len > 0) {
        push_step(out, a, STR(SPROTO_STAGE_APPLY), 0, 0);
    }
    if (t->done && t->tool.len > 0) {
        push_step(out, a, STR(SPROTO_STAGE_INSTALL), 0, 0);
    }
}

void sproto_steps_done_drop(struct sproto_steps_done *s) {
    for (size_t i = 0; i < s->len; i++) {
        decl_drop(&sproto_step_done_decl, &s->items[i]);
    }
    if (s->items != nullptr) {
        ALLOC_DROP(s->a, s->items, s->cap);
    }
    *s = (struct sproto_steps_done){0};
}

// ---- a delivery

bool sproto_delivery_open(const struct sproto_delivery *d) {
    return !d->done;
}

// The step the delivery is named by: the first that is late, else the first waited for; nullptr
// when it waits for none. *w is the caller's to drop when a target is returned.
static const struct sproto_target *current(const struct sproto_delivery *d, struct sproto_waiting *w) {
    for (int pass = 0; pass < 2; pass++) {
        bool late = pass == 0;
        for (size_t i = 0; i < d->targets.len; i++) {
            const struct sproto_target *t = &d->targets.items[i];
            sproto_target_waiting(t, alloc_heap(), w);
            if (w->doing.len > 0 && (!late || t->late > 0)) {
                return t;
            }
            sproto_waiting_drop(w);
        }
    }
    return nullptr;
}

void sproto_delivery_doing(const struct sproto_delivery *d, struct sproto_usual usual, struct buf *out) {
    struct sproto_waiting w;
    const struct sproto_target *t = current(d, &w);
    if (t == nullptr) {
        buf_put(out, STR("delivering"));
        return;
    }
    buf_put(out, buf_str(&w.doing));
    int64_t took = sproto_usual_of(usual, buf_str(&t->repo), w.stage);
    if (took > 0) {
        buf_put(out, STR(" \xC2\xB7 usually "));
        sproto_took(took, out);
    }
    sproto_waiting_drop(&w);
}

str sproto_delivery_stage(const struct sproto_delivery *d) {
    struct sproto_waiting w;
    if (current(d, &w) == nullptr) {
        return STR("");
    }
    str stage = w.stage;
    sproto_waiting_drop(&w);
    return stage;
}

void sproto_delivery_now(const struct sproto_delivery *d, struct sproto_usual usual, struct allocator *a,
                         struct sproto_now *out) {
    *out = (struct sproto_now){.step = STR("")};
    buf_init(&out->subject, a);
    struct sproto_waiting w;
    const struct sproto_target *t = current(d, &w);
    if (t == nullptr) {
        return;
    }
    out->step = w.step;
    buf_put(&out->subject, buf_str(&w.subject));
    out->usual = sproto_usual_of(usual, buf_str(&t->repo), w.stage);
    out->late = t->late;
    sproto_waiting_drop(&w);
}

void sproto_delivery_now_key(const struct sproto_delivery *d, struct buf *out) {
    struct sproto_waiting w;
    const struct sproto_target *t = current(d, &w);
    if (t == nullptr) {
        return;
    }
    sproto_step_key(w.stage, buf_str(&t->repo), out);
    sproto_waiting_drop(&w);
}

// The post's row for a session that chose to go on after landing.
static str continues_row(bool ticket) {
    return ticket ? STR("session woken once its PRs land; ticket left open") : STR("session woken once its PRs land");
}

// When the delivery's last step finished, 0 when none is recorded.
static int64_t last_step(const struct sproto_delivery *d) {
    int64_t last = 0;
    for (size_t i = 0; i < d->targets.len; i++) {
        for (size_t k = 0; k < d->targets.items[i].steps.len; k++) {
            int64_t at = d->targets.items[i].steps.items[k].at;
            last = at > last ? at : last;
        }
    }
    return last;
}

void sproto_delivery_carried(const struct sproto_delivery *d, const struct sproto_note *n, struct allocator *a,
                             struct sproto_rows *out) {
    out->a = out->a != nullptr ? out->a : a;
    bool released = false;
    for (size_t i = 0; i < d->targets.len; i++) {
        released = released || d->targets.items[i].tag.len > 0;
    }
    struct buf v;
    buf_init(&v, alloc_heap());
    for (size_t i = 0; i < d->targets.len; i++) {
        const struct sproto_target *t = &d->targets.items[i];
        str name = sproto_path_base(buf_str(&t->repo));
        str key = STR("");
        buf_clear(&v);
        if (t->tag.len > 0 && t->release_url.len > 0) {
            key = STR("release");
            fill(&v, "{0} [{1}]({2})", (str[]){name, buf_str(&t->tag), buf_str(&t->release_url)});
        } else if (t->tag.len > 0) {
            key = STR("release");
            fill(&v, "{0} {1}", (str[]){name, buf_str(&t->tag)});
        } else if (t->unreleased.len > 0) {
            key = STR("release");
            fill(&v, "{0}: none ([run]({1}))", (str[]){name, buf_str(&t->unreleased)});
        } else if (t->applied_commit.len > 0) {
            // The applier and the commit it runs, linked, by what it did rather than its hash (SO-12).
            key = sproto_target_applier_name(t);
            if (n->host.len > 0) {
                fill(&v, "{0} [applied](https://{1}/{2}/commit/{3})",
                     (str[]){name, buf_str(&n->host), buf_str(&t->repo), buf_str(&t->applied_commit)});
            } else {
                fill(&v, "{0} applied", (str[]){name});
            }
        } else if (t->needs.len == 0 && n->release_run.len > 0 && t->held.len > 0) {
            // Which later run carried it, by its page and commit, is the Claude row's.
            key = STR("main CI");
            fill(&v, "{0} [failed]({1}), a later run carried the change", (str[]){name, buf_str(&n->release_run)});
        } else if (t->needs.len == 0 && sproto_is(buf_str(&t->delivered), "applied") && t->delivered_run.len > 0) {
            // A run that applied the change says so, linked to the run whose job applied it (SO-4).
            key = STR("main CI");
            fill(&v, "{0} [applied]({1})", (str[]){name, buf_str(&t->delivered_run)});
        } else if (t->needs.len == 0 && sproto_is(buf_str(&t->delivered), "none") && t->delivered_run.len > 0) {
            key = STR("main CI");
            fill(&v, "{0} [passed]({1}), nothing to deliver", (str[]){name, buf_str(&t->delivered_run)});
        } else if (t->needs.len == 0 && n->release_run.len > 0) {
            key = STR("main CI");
            fill(&v, "{0} [passed]({1})", (str[]){name, buf_str(&n->release_run)});
        } else if (!d->applied && !released) {
            key = STR("release");
            fill(&v, "{0}: none", (str[]){name});
        } else {
            continue;
        }
        sproto_rows_push(out, key, buf_str(&v));
    }
    if (d->applied) {
        sproto_rows_push(out, STR("apply"), STR("passed"));
    }
    for (size_t i = 0; i < d->targets.len; i++) {
        const struct sproto_target *t = &d->targets.items[i];
        for (size_t k = 0; k < t->pcs.len; k++) {
            buf_clear(&v);
            sproto_pc_result_text(&t->pcs.items[k], buf_str(&t->tool), &v);
            sproto_rows_push(out, buf_str(&t->pcs.items[k].name), buf_str(&v));
        }
    }
    buf_drop(&v);
}

// One row of the delivered post's steps.
struct post_row {
    struct buf step;
    int64_t at;
    int64_t took;
    int64_t usual;
};

struct post_rows {
    struct allocator *a;
    struct post_row *items;
    size_t len;
    size_t cap;
};

static struct post_row *post_row(struct post_rows *rows, str step, int64_t at, int64_t took, int64_t usual) {
    struct post_row *r = DECL_PUSH(*rows, alloc_heap());
    buf_init(&r->step, alloc_heap());
    buf_put(&r->step, step);
    r->at = at;
    r->took = took;
    r->usual = usual;
    return r;
}

// Sorts rows[from:] by at, keeping equal ones in their order (Rust's stable sort_by_key).
static void sort_rows_by_at(struct post_rows *rows, size_t from) {
    for (size_t i = from + 1; i < rows->len; i++) {
        struct post_row r = rows->items[i];
        size_t k = i;
        while (k > from && rows->items[k - 1].at > r.at) {
            rows->items[k] = rows->items[k - 1];
            k--;
        }
        rows->items[k] = r;
    }
}

void sproto_delivery_post(const struct sproto_delivery *d, const struct sproto_note *n, struct sproto_usual usual,
                          struct sproto_clock now, struct buf *out) {
    struct allocator *heap = alloc_heap();
    struct sproto_rows about = {.a = heap};
    sproto_delivery_carried(d, n, heap, &about);
    struct buf pr;
    buf_init(&pr, heap);
    if (n->title.len == 0) {
        buf_put(&pr, buf_str(&n->url));
    } else {
        struct buf cut;
        struct buf link;
        buf_init(&cut, heap);
        buf_init(&link, heap);
        sproto_cut_width(buf_str(&n->title), SPROTO_PR_TITLE_WIDTH, &cut);
        sproto_link_text(buf_str(&cut), &link);
        buf_put_byte(&pr, '[');
        sproto_table_cell(buf_str(&link), &pr);
        buf_put(&pr, STR("]("));
        buf_put(&pr, buf_str(&n->url));
        buf_put_byte(&pr, ')');
        buf_drop(&link);
        buf_drop(&cut);
    }
    sproto_rows_push(&about, sproto_note_commit(n) ? STR("commit") : STR("PR"), buf_str(&pr));
    if (d->ticket.len > 0) {
        buf_clear(&pr);
        str base = sproto_path_base(buf_str(&d->ticket));
        fill(&pr, "[{0}]({1})", (str[]){base, buf_str(&d->ticket)});
        sproto_rows_push(&about, STR("ticket"), buf_str(&pr));
    }
    if (d->continues) {
        // The session chose to go on after landing (ATC-295), which Nelson sees here.
        sproto_rows_push(&about, STR("continues"), continues_row(d->ticket.len > 0));
    }
    buf_drop(&pr);

    struct post_rows rows = {0};
    str repo = buf_str(&n->repo);
    if (n->opened > 0) {
        (void)post_row(&rows, STR("opened"), n->opened, 0, 0);
    }
    if (n->ci_started > 0 && n->ci_finished > n->ci_started) {
        (void)post_row(&rows, STR("CI"), n->ci_finished, n->ci_finished - n->ci_started,
                       sproto_usual_of(usual, repo, STR(SPROTO_STAGE_CI)));
    }
    if (n->merged > 0) {
        int64_t took = n->opened > 0 && n->merged > n->opened ? n->merged - n->opened : 0;
        if (sproto_note_commit(n)) {
            (void)post_row(&rows, STR("committed"), n->merged, 0, 0);
        } else {
            (void)post_row(&rows, STR("merged"), n->merged, took, sproto_usual_of(usual, repo, STR(SPROTO_WHOLE_PR)));
        }
    }
    size_t merged = rows.len;
    struct sproto_rows does = {.a = heap};
    struct buf name_buf;
    buf_init(&name_buf, heap);
    for (size_t i = 0; i < d->targets.len; i++) {
        const struct sproto_target *t = &d->targets.items[i];
        str name = sproto_path_base(buf_str(&t->repo));
        struct sproto_steps_done steps = {0};
        sproto_target_steps_done(t, heap, &steps);
        for (size_t k = 0; k < steps.len; k++) {
            const struct sproto_step_done *s = &steps.items[k];
            str stage = buf_str(&s->stage);
            buf_clear(&name_buf);
            int64_t at = s->at;
            int64_t took = s->took;
            int64_t us = sproto_usual_of(usual, buf_str(&t->repo), stage);
            if (sproto_is(stage, SPROTO_STAGE_RELEASE) || sproto_is(stage, SPROTO_STAGE_DOWNSTREAM)) {
                fill(&name_buf, "release {0}", (str[]){name});
                if (t->needs.len == 0 && t->tag.len == 0 && t->unreleased.len == 0) {
                    buf_clear(&name_buf);
                    fill(&name_buf, "main CI {0}", (str[]){name});
                }
                if (t->needs.len == 0 && n->release_started > 0 && n->released > n->release_started) {
                    at = n->released;
                    took = n->released - n->release_started;
                    us = sproto_usual_of(usual, buf_str(&t->repo), STR(SPROTO_STAGE_RELEASE));
                }
            } else if (sproto_is(stage, SPROTO_STAGE_CLUSTER)) {
                buf_put(&name_buf, STR("cluster "));
                sproto_target_apps_name(t, &name_buf);
            } else if (sproto_is(stage, SPROTO_STAGE_APPLY)) {
                fill(&name_buf, "{0} {1}", (str[]){sproto_target_applier_name(t), name});
            } else if (sproto_is(stage, SPROTO_STAGE_INSTALL)) {
                fill(&name_buf, "install {0}", (str[]){buf_str(&t->tool)});
            } else {
                continue;
            }
            struct buf did;
            buf_init(&did, heap);
            sproto_target_did(t, stage, &did);
            bool found = false;
            for (size_t j = 0; j < does.len; j++) {
                if (str_eq(buf_str(&does.items[j].key), buf_str(&name_buf))) {
                    buf_clear(&does.items[j].value);
                    buf_put(&does.items[j].value, buf_str(&did));
                    found = true;
                    break;
                }
            }
            if (!found) {
                sproto_rows_push(&does, buf_str(&name_buf), buf_str(&did));
            }
            buf_drop(&did);
            (void)post_row(&rows, buf_str(&name_buf), at, took, us);
        }
        sproto_steps_done_drop(&steps);
    }
    buf_drop(&name_buf);
    sort_rows_by_at(&rows, merged);
    int64_t last = last_step(d);
    if (last > n->merged && n->merged > 0) {
        (void)post_row(&rows, STR("complete"), last, last - n->merged, 0);
    }

    struct buf b;
    buf_init(&b, heap);
    buf_put(&b, STR("**Release complete**\n\n| | |\n|---|---|\n"));
    for (size_t i = 0; i < about.len; i++) {
        fill(&b, "| {0} | {1} |\n", (str[]){buf_str(&about.items[i].key), buf_str(&about.items[i].value)});
    }
    buf_put(&b, STR("\n<!-- side-by-side -->\n\n| step | at | took | usual |\n|---|---|---|---|\n"));
    struct buf at;
    struct buf tk;
    struct buf us;
    buf_init(&at, heap);
    buf_init(&tk, heap);
    buf_init(&us, heap);
    for (size_t i = 0; i < rows.len; i++) {
        const struct post_row *r = &rows.items[i];
        buf_clear(&at);
        buf_clear(&tk);
        buf_clear(&us);
        if (r->at > 0) {
            sproto_clock_at(r->at, now, &at);
        }
        if (r->took > 0) {
            sproto_took(r->took, &tk);
        }
        if (r->usual > 0 && r->took > 0) {
            sproto_took(r->usual, &us);
        }
        fill(&b, "| {0} | {1} | {2} | {3} |\n", (str[]){buf_str(&r->step), buf_str(&at), buf_str(&tk), buf_str(&us)});
    }
    buf_drop(&at);
    buf_drop(&tk);
    buf_drop(&us);
    struct sproto_rows facts = {.a = heap};
    struct buf p;
    buf_init(&p, heap);
    for (size_t i = 0; i < rows.len; i++) {
        str did = STR("");
        for (size_t j = 0; j < does.len; j++) {
            if (str_eq(buf_str(&does.items[j].key), buf_str(&rows.items[i].step))) {
                did = buf_str(&does.items[j].value);
                break;
            }
        }
        buf_clear(&p);
        sproto_plain(did, &p);
        sproto_rows_add(&facts, buf_str(&rows.items[i].step), buf_str(&p));
    }
    // Why a PC failed, as it said, which the post's row for it leaves out (SO-12).
    for (size_t i = 0; i < d->targets.len; i++) {
        const struct sproto_target *t = &d->targets.items[i];
        for (size_t k = 0; k < t->pcs.len; k++) {
            const struct sproto_pc_result *r = &t->pcs.items[k];
            if (r->failed.len == 0) {
                continue;
            }
            struct buf key;
            buf_init(&key, heap);
            fill(&key, "{0} failed", (str[]){buf_str(&r->name)});
            buf_clear(&p);
            sproto_plain(sproto_first_line(buf_str(&r->failed)), &p);
            sproto_rows_add(&facts, buf_str(&key), buf_str(&p));
            buf_drop(&key);
        }
    }
    buf_drop(&p);
    if (facts.len > 0) {
        buf_put(&b, STR("\n" SPROTO_FOR_CLAUDE "\n\n"));
        sproto_rows_table(&b, &facts);
    }
    str text = buf_str(&b);
    while (text.len > 0 && text.ptr[text.len - 1] == '\n') {
        text.len--;
    }
    buf_put(out, text);
    buf_drop(&b);
    sproto_rows_drop(&facts);
    sproto_rows_drop(&does);
    sproto_rows_drop(&about);
    for (size_t i = 0; i < rows.len; i++) {
        buf_drop(&rows.items[i].step);
    }
    if (rows.items != nullptr) {
        ALLOC_DROP(rows.a, rows.items, rows.cap);
    }
}
