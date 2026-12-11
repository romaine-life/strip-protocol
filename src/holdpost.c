// What claude-harness's held block shows while strip-owner holds a session (ATC-183): for one PR, a
// bold heading saying what is under way and the PR by its linked title, then its steps from opening
// on, and beside them its checks.
#include "internal.h"

// How many checks the post lists before folding the rest behind one row.
#define HOLD_CHECKS 10u

void sproto_since_mark(int64_t at, struct buf *out) {
    buf_format(out, "<!-- since %lld -->", (long long)at);
}

void sproto_hold_post(const struct sproto_note *n, const struct sproto_delivery *d, struct sproto_usual usual,
                      struct sproto_hide hide, struct sproto_clock now, struct buf *out) {
    struct buf head;
    buf_init(&head, alloc_heap());
    sproto_hold_heading(n, &head);
    sproto_headed_hold_post(buf_str(&head), n, d, nullptr, usual, hide, now, out);
    buf_drop(&head);
}

void sproto_remote_holding(const struct sproto_note *n, struct buf *out) {
    buf_put(out, STR("Remote wait \xC2\xB7 "));
    sproto_hold_heading(n, out);
}

void sproto_hold_heading(const struct sproto_note *n, struct buf *out) {
    str phase = sproto_note_phase(n);
    if (sproto_is(phase, SPROTO_PHASE_CI)) {
        buf_put(out, STR("Checks running"));
    } else if (sproto_is(phase, SPROTO_PHASE_MERGE)) {
        str place;
        str rest;
        (void)sproto_cut(buf_str(&n->queue), STR(","), &place, &rest);
        buf_put(out, STR("Waiting to merge"));
        if (place.len > 0) {
            buf_put(out, STR(", "));
            buf_put(out, place);
        }
    } else if (sproto_is(phase, SPROTO_PHASE_MAIN_CI)) {
        buf_put(out, sproto_note_commit(n) ? STR("Main CI running") : STR("Release running"));
    } else if (n->delivery_step.len > 0) {
        buf_put(out, STR("Delivering: "));
        buf_put(out, buf_str(&n->delivery_step));
        buf_put_byte(out, ' ');
        buf_put(out, buf_str(&n->delivery_subject));
    } else {
        buf_put(out, STR("Delivering"));
    }
}

void sproto_pr_link(const struct sproto_note *n, struct buf *out) {
    if (n->title.len == 0) {
        buf_put(out, buf_str(&n->url));
        return;
    }
    struct buf cut;
    struct buf link;
    buf_init(&cut, alloc_heap());
    buf_init(&link, alloc_heap());
    sproto_cut_width(buf_str(&n->title), SPROTO_PR_TITLE_WIDTH, &cut);
    sproto_link_text(buf_str(&cut), &link);
    buf_put_byte(out, '[');
    sproto_table_cell(buf_str(&link), out);
    buf_put(out, STR("]("));
    buf_put(out, buf_str(&n->url));
    buf_put_byte(out, ')');
    buf_drop(&link);
    buf_drop(&cut);
}

// One step of a PR's way while it is under way.
struct live_step {
    struct buf step;
    struct buf key;
    int64_t at;
    int64_t took;
    int64_t since;
    int64_t usual;
};

struct live_steps {
    struct allocator *a;
    struct live_step *items;
    size_t len;
    size_t cap;
};

#define OPENED_KEY "opened"
#define MERGE_KEY "merge"

static struct live_step *live(struct live_steps *rows, str step, str key) {
    struct live_step *r = DECL_PUSH(*rows, alloc_heap());
    buf_init(&r->step, alloc_heap());
    buf_init(&r->key, alloc_heap());
    buf_put(&r->step, step);
    buf_put(&r->key, key);
    return r;
}

static void live_steps_drop(struct live_steps *rows) {
    for (size_t i = 0; i < rows->len; i++) {
        buf_drop(&rows->items[i].step);
        buf_drop(&rows->items[i].key);
    }
    if (rows->items != nullptr) {
        ALLOC_DROP(rows->a, rows->items, rows->cap);
    }
    *rows = (struct live_steps){0};
}

// When the first of checks that runs began, 0 for none running.
static int64_t first_started(const struct sproto_check *checks, size_t count) {
    int64_t first = 0;
    for (size_t i = 0; i < count; i++) {
        const struct sproto_check *c = &checks[i];
        if (sproto_is(buf_str(&c->state), SPROTO_CHECK_RUNNING) && c->started > 0 &&
            (first == 0 || c->started < first)) {
            first = c->started;
        }
    }
    return first;
}

// The PR's steps so far, the one under way last, appended to rows.
static void live_steps(const struct sproto_note *n, const struct sproto_delivery *d,
                       const struct sproto_queue_place *place, struct sproto_usual usual, struct live_steps *rows) {
    bool done = sproto_note_done(n);
    if (n->opened > 0) {
        live(rows, STR("opened"), STR(OPENED_KEY))->at = n->opened;
    }
    int64_t first = first_started(n->checks.items, n->checks.len);
    if (n->ci_started > 0 && n->ci_finished > n->ci_started) {
        struct live_step *r = live(rows, STR("CI"), STR(SPROTO_STAGE_CI));
        r->at = n->ci_started;
        r->took = n->ci_finished - n->ci_started;
        r->usual = n->usual_ci;
    } else if (n->ci_started > 0 && !done) {
        struct live_step *r = live(rows, STR("CI"), STR(SPROTO_STAGE_CI));
        r->at = n->ci_started;
        r->since = n->ci_started;
        r->usual = n->usual_ci;
    } else if (!done && first > 0) {
        struct live_step *r = live(rows, STR("CI"), STR(SPROTO_STAGE_CI));
        r->at = first;
        r->since = first;
        r->usual = n->usual_ci;
    } else if (!done && place != nullptr) {
        struct live_step *r = live(rows, STR("CI queued"), STR(SPROTO_STAGE_CI));
        r->at = place->since;
        r->since = place->since;
        r->usual = n->usual_ci;
    } else if (!done) {
        (void)live(rows, STR("CI"), STR(SPROTO_STAGE_CI));
    }
    if (n->merged > 0 && sproto_note_commit(n)) {
        live(rows, STR("committed"), STR(MERGE_KEY))->at = n->merged;
    } else if (n->merged > 0) {
        struct live_step *r = live(rows, STR("merged"), STR(MERGE_KEY));
        r->at = n->merged;
        r->usual = n->usual;
        if (n->opened > 0 && n->merged > n->opened) {
            r->took = n->merged - n->opened;
        }
    } else if (sproto_is(sproto_note_phase(n), SPROTO_PHASE_MERGE)) {
        struct live_step *r = live(rows, STR("merge"), STR(MERGE_KEY));
        r->usual = n->usual;
        if (n->opened > 0) {
            r->since = n->opened;
        }
    }
    if (n->release.len > 0) {
        struct buf key;
        buf_init(&key, alloc_heap());
        sproto_step_key(STR(SPROTO_STAGE_RELEASE), buf_str(&n->repo), &key);
        struct live_step *r =
            live(rows, sproto_note_commit(n) ? STR("main CI") : STR("release"), buf_str(&key));
        buf_drop(&key);
        r->at = n->release_started;
        r->usual = n->usual_release;
        if (n->release_started > 0 && n->released > n->release_started) {
            r->took = n->released - n->release_started;
        } else if (n->release_started > 0 && sproto_note_releasing(n)) {
            r->since = n->release_started;
        }
    }
    if (!done || n->merged == 0) {
        return;
    }
    size_t from = rows->len;
    int64_t last = n->released > n->merged ? n->released : n->merged;
    struct buf name_buf;
    struct buf key;
    buf_init(&name_buf, alloc_heap());
    buf_init(&key, alloc_heap());
    for (size_t i = 0; i < d->targets.len; i++) {
        const struct sproto_target *t = &d->targets.items[i];
        str name = sproto_path_base(buf_str(&t->repo));
        struct sproto_steps_done steps = {0};
        sproto_target_steps_done(t, alloc_heap(), &steps);
        for (size_t k = 0; k < steps.len; k++) {
            const struct sproto_step_done *s = &steps.items[k];
            str stage = buf_str(&s->stage);
            buf_clear(&name_buf);
            if (sproto_is(stage, SPROTO_STAGE_RELEASE)) {
                if (t->needs.len == 0 && n->release.len > 0) {
                    continue;
                }
                buf_format(&name_buf, "release %.*s", (int)name.len, name.ptr);
            } else if (sproto_is(stage, SPROTO_STAGE_DOWNSTREAM)) {
                buf_format(&name_buf, "release %.*s", (int)name.len, name.ptr);
            } else if (sproto_is(stage, SPROTO_STAGE_CLUSTER)) {
                buf_put(&name_buf, STR("cluster "));
                sproto_target_apps_name(t, &name_buf);
            } else if (sproto_is(stage, SPROTO_STAGE_APPLY)) {
                buf_put(&name_buf, sproto_target_applier_name(t));
                buf_put_byte(&name_buf, ' ');
                buf_put(&name_buf, name);
            } else if (sproto_is(stage, SPROTO_STAGE_INSTALL)) {
                buf_put(&name_buf, STR("install "));
                buf_put(&name_buf, buf_str(&t->tool));
            } else {
                continue;
            }
            buf_clear(&key);
            sproto_step_key(stage, buf_str(&t->repo), &key);
            struct live_step *r = live(rows, buf_str(&name_buf), buf_str(&key));
            r->at = s->at;
            r->took = s->took;
            r->usual = sproto_usual_of(usual, buf_str(&t->repo), stage);
            last = s->at > last ? s->at : last;
        }
        sproto_steps_done_drop(&steps);
    }
    buf_drop(&key);
    buf_drop(&name_buf);
    // The steps done by when they finished, equal ones kept in their order (a stable sort).
    for (size_t i = from + 1; i < rows->len; i++) {
        struct live_step r = rows->items[i];
        size_t k = i;
        while (k > from && rows->items[k - 1].at > r.at) {
            rows->items[k] = rows->items[k - 1];
            k--;
        }
        rows->items[k] = r;
    }
    if (n->delivery.len > 0 && n->delivery_step.len > 0) {
        struct buf step;
        struct buf now_key;
        buf_init(&step, alloc_heap());
        buf_init(&now_key, alloc_heap());
        buf_put(&step, buf_str(&n->delivery_step));
        buf_put_byte(&step, ' ');
        buf_put(&step, buf_str(&n->delivery_subject));
        sproto_delivery_now_key(d, &now_key);
        struct live_step *r = live(rows, buf_str(&step), buf_str(&now_key));
        r->since = last;
        r->usual = n->delivery_usual;
        buf_drop(&now_key);
        buf_drop(&step);
    }
}

// Puts what needs looking at first, as the panel lists checks.
static int check_rank(str state) {
    static const char *const order[] = {SPROTO_CHECK_FAILED,  SPROTO_CHECK_NEVER_RAN, SPROTO_CHECK_RUNNING,
                                        SPROTO_CHECK_WAITING, SPROTO_CHECK_WARNING,   SPROTO_CHECK_PASSED,
                                        SPROTO_CHECK_SKIPPED};
    for (int i = 0; i < (int)(sizeof order / sizeof order[0]); i++) {
        if (sproto_is(state, order[i])) {
            return i;
        }
    }
    return -1;
}

// The check's name without its workflow, when all of checks share one; else its whole name.
static str check_name(const struct sproto_check *const *checks, size_t count, size_t i) {
    str workflow;
    str rest;
    (void)sproto_cut(buf_str(&checks[0]->name), STR(" / "), &workflow, &rest);
    for (size_t k = 0; k < count; k++) {
        str w;
        str name;
        if (!sproto_cut(buf_str(&checks[k]->name), STR(" / "), &w, &name) || !str_eq(w, workflow)) {
            return buf_str(&checks[i]->name);
        }
    }
    str w;
    str name;
    (void)sproto_cut(buf_str(&checks[i]->name), STR(" / "), &w, &name);
    return name;
}

// How many of checks are in each state, in the order they are listed; appended to out.
static void state_counts(const struct sproto_check *const *checks, size_t count, struct buf *out) {
    bool first = true;
    for (size_t i = 0; i < count; i++) {
        str state = buf_str(&checks[i]->state);
        bool seen = false;
        for (size_t k = 0; k < i && !seen; k++) {
            seen = str_eq(buf_str(&checks[k]->state), state);
        }
        if (seen) {
            continue;
        }
        size_t n = 0;
        for (size_t k = i; k < count; k++) {
            n += str_eq(buf_str(&checks[k]->state), state) ? 1 : 0;
        }
        if (!first) {
            buf_put(out, STR(", "));
        }
        buf_format(out, "%zu %.*s", n, (int)state.len, state.ptr);
        first = false;
    }
}

static void put_cells(struct buf *b, str a, str bb, str c, str d) {
    buf_put(b, STR("| "));
    buf_put(b, a);
    buf_put(b, STR(" | "));
    buf_put(b, bb);
    buf_put(b, STR(" | "));
    buf_put(b, c);
    buf_put(b, STR(" | "));
    buf_put(b, d);
    buf_put(b, STR(" |\n"));
}

// The post's checks table, those hide keeps, what needs looking at first.
static void checks_table(const struct sproto_note *n, struct sproto_hide hide, struct buf *b) {
    struct allocator *heap = alloc_heap();
    size_t count = 0;
    const struct sproto_check **checks =
        n->checks.len > 0 ? ALLOC(heap, const struct sproto_check *, n->checks.len) : nullptr;
    for (size_t i = 0; i < n->checks.len; i++) {
        const struct sproto_check *c = &n->checks.items[i];
        if (hide.check == nullptr || !hide.check(hide.context, c)) {
            checks[count++] = c;
        }
    }
    if (count > 0) {
        buf_put(b, STR("\n<!-- side-by-side -->\n\n| check | | took | usual |\n|---|---|---|---|\n"));
        for (size_t i = 1; i < count; i++) {
            const struct sproto_check *c = checks[i];
            int rank = check_rank(buf_str(&c->state));
            size_t k = i;
            while (k > 0 && check_rank(buf_str(&checks[k - 1]->state)) > rank) {
                checks[k] = checks[k - 1];
                k--;
            }
            checks[k] = c;
        }
        struct buf tk;
        struct buf us;
        struct buf name;
        struct buf cell;
        buf_init(&tk, heap);
        buf_init(&us, heap);
        buf_init(&name, heap);
        buf_init(&cell, heap);
        for (size_t i = 0; i < count; i++) {
            const struct sproto_check *c = checks[i];
            if (i == HOLD_CHECKS && count > HOLD_CHECKS + 1) {
                buf_format(b, "| +%zu more " SPROTO_FOLD_MARK " | ", count - i);
                state_counts(&checks[i], count - i, b);
                buf_put(b, STR(" | | |\n"));
            }
            str state = buf_str(&c->state);
            buf_clear(&tk);
            buf_clear(&us);
            buf_clear(&name);
            buf_clear(&cell);
            if (sproto_is(state, SPROTO_CHECK_RUNNING) && c->started > 0) {
                sproto_since_mark(c->started, &tk);
            } else if (c->took > 0) {
                sproto_took(c->took, &tk);
            }
            if (c->usual > 0 && !sproto_is(state, SPROTO_CHECK_SKIPPED) && !sproto_is(state, SPROTO_CHECK_NEVER_RAN)) {
                sproto_took(c->usual, &us);
            }
            sproto_table_cell(check_name(checks, count, i), &cell);
            if (c->url.len > 0) {
                buf_put_byte(&name, '[');
                sproto_link_text(buf_str(&cell), &name);
                buf_put(&name, STR("]("));
                buf_put(&name, buf_str(&c->url));
                buf_put_byte(&name, ')');
            } else {
                buf_put(&name, buf_str(&cell));
            }
            put_cells(b, buf_str(&name), state, buf_str(&tk), buf_str(&us));
        }
        buf_drop(&cell);
        buf_drop(&name);
        buf_drop(&us);
        buf_drop(&tk);
    }
    if (checks != nullptr) {
        ALLOC_DROP(heap, checks, n->checks.len);
    }
}

void sproto_headed_hold_post(str head, const struct sproto_note *n, const struct sproto_delivery *d,
                             const struct sproto_ci_load *ci, struct sproto_usual usual, struct sproto_hide hide,
                             struct sproto_clock now, struct buf *out) {
    struct allocator *heap = alloc_heap();
    struct buf b;
    buf_init(&b, heap);
    buf_put(&b, STR("**"));
    buf_put(&b, head);
    buf_put(&b, STR("** \xC2\xB7 "));
    sproto_pr_link(n, &b);
    buf_put(&b, STR("\n\n"));
    struct sproto_queue_place place = {0};
    bool placed = false;
    if (ci != nullptr && !sproto_note_done(n) &&
        sproto_ci_load_place(ci, n->checks.items, n->checks.len, heap, &place)) {
        sproto_place_line(&place, now, &b);
        buf_put(&b, STR("\n\n"));
        placed = true;
    }
    buf_put(&b, STR("| step | at | took | usual |\n|---|---|---|---|\n"));
    struct live_steps rows = {0};
    live_steps(n, d, placed ? &place : nullptr, usual, &rows);
    for (size_t i = 0; i < n->to_come.len; i++) {
        live(&rows, buf_str(&n->to_come.items[i].step), STR(""))->usual = n->to_come.items[i].usual;
    }
    struct buf at;
    struct buf tk;
    struct buf us;
    buf_init(&at, heap);
    buf_init(&tk, heap);
    buf_init(&us, heap);
    for (size_t i = 0; i < rows.len; i++) {
        const struct live_step *r = &rows.items[i];
        buf_clear(&at);
        buf_clear(&tk);
        buf_clear(&us);
        if (r->at > 0) {
            sproto_clock_at(r->at, now, &at);
        }
        if (r->since > 0) {
            sproto_since_mark(r->since, &tk);
        } else if (r->took > 0) {
            sproto_took(r->took, &tk);
        }
        if (r->usual > 0) {
            sproto_took(r->usual, &us);
        }
        put_cells(&b, buf_str(&r->step), buf_str(&at), buf_str(&tk), buf_str(&us));
    }
    buf_drop(&us);
    buf_drop(&tk);
    buf_drop(&at);
    live_steps_drop(&rows);
    checks_table(n, hide, &b);
    str text = buf_str(&b);
    while (text.len > 0 && text.ptr[text.len - 1] == '\n') {
        text.len--;
    }
    buf_put(out, text);
    buf_drop(&b);
    if (placed) {
        sproto_queue_place_drop(&place);
    }
}

static bool has_key(const struct live_steps *have, str key) {
    for (size_t i = 0; i < have->len; i++) {
        if (str_eq(buf_str(&have->items[i].key), key)) {
            return true;
        }
    }
    return false;
}

void sproto_steps_to_come(const struct sproto_note *n, const struct sproto_delivery *d, const struct sproto_note *last,
                          const struct sproto_delivery *last_d, struct sproto_usual usual, struct allocator *a,
                          struct sproto_steps_to_come *out) {
    struct live_steps have = {0};
    (void)live(&have, STR(""), STR(OPENED_KEY));
    live_steps(n, d, nullptr, usual, &have);
    struct live_steps steps = {0};
    live_steps(last, last_d, nullptr, usual, &steps);
    size_t from = 0;
    for (size_t i = 0; i < steps.len; i++) {
        if (has_key(&have, buf_str(&steps.items[i].key))) {
            from = i + 1;
        }
    }
    for (size_t i = from; i < steps.len; i++) {
        const struct live_step *p = &steps.items[i];
        str key = buf_str(&p->key);
        if (key.len == 0 || has_key(&have, key)) {
            continue;
        }
        (void)live(&have, STR(""), key);
        struct sproto_step_to_come *c = DECL_PUSH(*out, a);
        buf_init(&c->step, out->a);
        buf_put(&c->step, buf_str(&p->step));
        c->usual = p->usual;
    }
    live_steps_drop(&steps);
    live_steps_drop(&have);
}

void sproto_place_line(const struct sproto_queue_place *p, struct sproto_clock now, struct buf *out) {
    struct allocator *heap = alloc_heap();
    struct buf ahead;
    struct buf runner;
    buf_init(&ahead, heap);
    buf_init(&runner, heap);
    if (p->ahead == 1) {
        buf_put(&ahead, STR("1 job ahead"));
    } else if (p->ahead > 1) {
        buf_format(&ahead, "%lld jobs ahead", (long long)p->ahead);
    } else {
        buf_put(&ahead, STR("next in line"));
    }
    if (sproto_is(buf_str(&p->platform), "Any runner")) {
        buf_put(&runner, STR("a runner"));
    } else {
        buf_put(&runner, STR("the "));
        buf_put(&runner, buf_str(&p->platform));
        buf_put(&runner, STR(" runner"));
    }
    str r = buf_str(&runner);
    str a = buf_str(&ahead);
    if (p->no_runner) {
        buf_put(out, STR("No runner can take these checks: none has every label they run on."));
    } else if (p->offline > 0) {
        char first = r.ptr[0];
        buf_put_byte(out, first >= 'a' && first <= 'z' ? (char)(first - 'a' + 'A') : first);
        buf_put(out, str_slice(r, 1, r.len - 1));
        buf_put(out, STR(" has been offline since "));
        sproto_clock_at(p->offline, now, out);
        buf_put(out, STR(": "));
        buf_put(out, a);
        buf_put_byte(out, '.');
    } else if (p->running > 0) {
        buf_format(out, "Waiting for %.*s: %.*s, %lld running.", (int)r.len, r.ptr, (int)a.len, a.ptr,
                   (long long)p->running);
    } else {
        buf_format(out, "Waiting for %.*s: %.*s.", (int)r.len, r.ptr, (int)a.len, a.ptr);
    }
    buf_drop(&runner);
    buf_drop(&ahead);
}
