// The CI load as strip-owner keeps it: Forgejo's jobs waiting or running, anvil's line, and the
// runners (ciload.go and ciline.go).
#include "internal.h"

// Appends a copy of each of src's strings to the list dst, from a.
#define COPY_BUFS(dst, src_items, src_len, alloc)                                                                  \
    do {                                                                                                           \
        for (size_t i_ = 0; i_ < (src_len); i_++) {                                                                \
            struct buf *b_ = DECL_PUSH(dst, alloc);                                                                \
            buf_init(b_, (dst).a);                                                                                 \
            buf_put(b_, buf_str(&(src_items)[i_]));                                                                \
        }                                                                                                          \
    } while (0)

static void copy_text(struct buf *dst, struct allocator *a, const struct buf *src) {
    buf_init(dst, a);
    buf_put(dst, buf_str(src));
}

static struct sproto_ci_job *push_job(struct sproto_ci_load *l, struct allocator *a, const struct sproto_ci_job *j) {
    struct sproto_ci_job *c = DECL_PUSH(l->jobs, a);
    c->id = j->id;
    copy_text(&c->repo, l->jobs.a, &j->repo);
    copy_text(&c->name, l->jobs.a, &j->name);
    copy_text(&c->status, l->jobs.a, &j->status);
    COPY_BUFS(c->runs_on, j->runs_on.items, j->runs_on.len, l->jobs.a);
    copy_text(&c->url, l->jobs.a, &j->url);
    c->seen = j->seen;
    return c;
}

static struct sproto_queued_pr *push_queued(struct sproto_ci_load *l, struct allocator *a,
                                            const struct sproto_queued_pr *q) {
    struct sproto_queued_pr *c = DECL_PUSH(l->queue, a);
    copy_text(&c->repo, l->queue.a, &q->repo);
    c->number = q->number;
    copy_text(&c->title, l->queue.a, &q->title);
    copy_text(&c->url, l->queue.a, &q->url);
    c->since = q->since;
    return c;
}

static struct sproto_ci_runner *push_runner(struct sproto_ci_load *l, struct allocator *a,
                                            const struct sproto_ci_runner *r) {
    struct sproto_ci_runner *c = DECL_PUSH(l->runners, a);
    copy_text(&c->name, l->runners.a, &r->name);
    copy_text(&c->status, l->runners.a, &r->status);
    COPY_BUFS(c->labels, r->labels.items, r->labels.len, l->runners.a);
    c->offline_since = r->offline_since;
    return c;
}

// *out as l, but for the lists named false.
static void copy_load(struct sproto_ci_load *out, const struct sproto_ci_load *l, struct allocator *a, bool jobs,
                      bool queue, bool runners) {
    *out = (struct sproto_ci_load){.observed = l->observed, .failed = l->failed, .runners_read = l->runners_read};
    copy_text(&out->error, a, &l->error);
    for (size_t i = 0; jobs && i < l->jobs.len; i++) {
        (void)push_job(out, a, &l->jobs.items[i]);
    }
    for (size_t i = 0; queue && i < l->queue.len; i++) {
        (void)push_queued(out, a, &l->queue.items[i]);
    }
    for (size_t i = 0; runners && i < l->runners.len; i++) {
        (void)push_runner(out, a, &l->runners.items[i]);
    }
}

bool sproto_takes(const struct buf *labels, size_t label_count, const struct buf *runs_on, size_t runs_on_count) {
    if (runs_on_count == 0 || label_count == 0) {
        return false;
    }
    for (size_t i = 0; i < runs_on_count; i++) {
        bool has = false;
        for (size_t k = 0; k < label_count && !has; k++) {
            has = str_eq(buf_str(&labels[k]), buf_str(&runs_on[i]));
        }
        if (!has) {
            return false;
        }
    }
    return true;
}

// Whether s, lowered (ASCII: no other character lowers to these words' letters), starts with or
// is word.
static bool lower_starts(str s, const char *word, bool whole) {
    str w = str_from(word);
    if (s.len < w.len || (whole && s.len != w.len)) {
        return false;
    }
    for (size_t i = 0; i < w.len; i++) {
        char c = s.ptr[i];
        if ((c >= 'A' && c <= 'Z' ? (char)(c - 'A' + 'a') : c) != w.ptr[i]) {
            return false;
        }
    }
    return true;
}

void sproto_platform_of(const struct buf *runs_on, size_t count, struct buf *out) {
    for (size_t i = 0; i < count; i++) {
        if (lower_starts(buf_str(&runs_on[i]), "windows", false)) {
            buf_put(out, STR("Windows"));
            return;
        }
    }
    for (size_t i = 0; i < count; i++) {
        str l = buf_str(&runs_on[i]);
        if (lower_starts(l, "ubuntu", false) || lower_starts(l, "linux", true) || lower_starts(l, "nas", true)) {
            buf_put(out, STR("Linux"));
            return;
        }
    }
    if (count == 0) {
        buf_put(out, STR("Any runner"));
        return;
    }
    for (size_t i = 0; i < count; i++) {
        if (i > 0) {
            buf_put(out, STR(", "));
        }
        buf_put(out, buf_str(&runs_on[i]));
    }
}

// Whether two jobs run on the same platform, as sproto_platform_of names it.
static bool same_platform(const struct sproto_ci_job *j, str platform) {
    struct buf p;
    buf_init(&p, alloc_heap());
    sproto_platform_of(j->runs_on.items, j->runs_on.len, &p);
    bool same = str_eq(buf_str(&p), platform);
    buf_drop(&p);
    return same;
}

// Rust's i64 parse: an optional sign and digits, 0 for anything else or a number past i64.
static int64_t parse_i64(str s) {
    size_t i = 0;
    bool negative = false;
    if (s.len > 0 && (s.ptr[0] == '+' || s.ptr[0] == '-')) {
        negative = s.ptr[0] == '-';
        i = 1;
    }
    if (i == s.len) {
        return 0;
    }
    uint64_t v = 0;
    uint64_t limit = negative ? UINT64_C(9223372036854775808) : UINT64_C(9223372036854775807);
    for (; i < s.len; i++) {
        if (s.ptr[i] < '0' || s.ptr[i] > '9') {
            return 0;
        }
        uint64_t d = (uint64_t)(s.ptr[i] - '0');
        if (v > (limit - d) / 10) {
            return 0;
        }
        v = v * 10 + d;
    }
    return negative ? (int64_t)(0 - v) : (int64_t)v;
}

int64_t sproto_ci_job_run(const struct sproto_ci_job *j) {
    str before;
    str rest;
    if (!sproto_cut(buf_str(&j->url), STR("/actions/runs/"), &before, &rest)) {
        return 0;
    }
    str number;
    str after;
    (void)sproto_cut(rest, STR("/"), &number, &after);
    return parse_i64(number);
}

// Whether Forgejo hands out waiting job a before b.
static bool before(const struct sproto_ci_job *a, const struct sproto_ci_job *b) {
    if (a->seen != b->seen) {
        return a->seen < b->seen;
    }
    return a->id < b->id;
}

// a's place against b's in a line: by repo, then by when the label was last added, ties to the
// lower number.
static int queue_order(const struct sproto_queued_pr *a, const struct sproto_queued_pr *b) {
    int c = str_compare(buf_str(&a->repo), buf_str(&b->repo));
    if (c != 0) {
        return c;
    }
    if (a->since != b->since) {
        return a->since < b->since ? -1 : 1;
    }
    int64_t d = (int64_t)((uint64_t)a->number - (uint64_t)b->number);
    return d < 0 ? -1 : d > 0 ? 1 : 0;
}

// Puts a line in order, keeping equal ones as they were.
static void sort_queue(struct sproto_ci_load *l) {
    for (size_t i = 1; i < l->queue.len; i++) {
        struct sproto_queued_pr q = l->queue.items[i];
        size_t k = i;
        while (k > 0 && queue_order(&l->queue.items[k - 1], &q) > 0) {
            l->queue.items[k] = l->queue.items[k - 1];
            k--;
        }
        l->queue.items[k] = q;
    }
}

void sproto_ci_load_count(const struct sproto_ci_load *l, int64_t *running, int64_t *waiting) {
    *running = 0;
    *waiting = 0;
    for (size_t i = 0; i < l->jobs.len; i++) {
        str status = buf_str(&l->jobs.items[i].status);
        if (sproto_is(status, "running")) {
            *running += 1;
        } else if (sproto_is(status, "waiting")) {
            *waiting += 1;
        }
    }
}

int64_t sproto_ci_load_oldest_wait(const struct sproto_ci_load *l) {
    int64_t oldest = 0;
    for (size_t i = 0; i < l->jobs.len; i++) {
        const struct sproto_ci_job *j = &l->jobs.items[i];
        if (sproto_is(buf_str(&j->status), "waiting") && j->seen > 0 && (oldest == 0 || j->seen < oldest)) {
            oldest = j->seen;
        }
    }
    return oldest;
}

bool sproto_ci_load_busy(const struct sproto_ci_load *l) {
    return l->jobs.len > 0;
}

void sproto_ci_load_next(const struct sproto_ci_load *l, int64_t now, const struct sproto_ci_job *jobs, size_t job_count,
                         const struct sproto_queued_pr *queue, size_t queue_count, struct allocator *a,
                         struct sproto_ci_load *out) {
    *out = (struct sproto_ci_load){.observed = now, .runners_read = l->runners_read};
    buf_init(&out->error, a);
    for (size_t i = 0; i < l->runners.len; i++) {
        (void)push_runner(out, a, &l->runners.items[i]);
    }
    for (size_t i = 0; i < job_count; i++) {
        struct sproto_ci_job *j = push_job(out, a, &jobs[i]);
        j->seen = 0;
        if (sproto_is(buf_str(&j->status), "waiting")) {
            j->seen = now;
            // The last of the held jobs with this id that was seen waiting, as a map built from
            // them keeps it.
            for (size_t k = 0; k < l->jobs.len; k++) {
                if (l->jobs.items[k].seen > 0 && l->jobs.items[k].id == j->id) {
                    j->seen = l->jobs.items[k].seen;
                }
            }
        }
    }
    for (size_t i = 0; i < queue_count; i++) {
        struct sproto_queued_pr *q = push_queued(out, a, &queue[i]);
        if (q->since == 0) {
            for (size_t k = 0; k < l->queue.len; k++) {
                if (str_eq(buf_str(&l->queue.items[k].url), buf_str(&q->url))) {
                    q->since = l->queue.items[k].since;
                }
            }
        }
    }
    sort_queue(out);
}

void sproto_ci_load_known(const struct sproto_ci_load *l, struct allocator *a, struct sproto_known *out) {
    for (size_t i = 0; i < l->queue.len; i++) {
        const struct sproto_queued_pr *q = &l->queue.items[i];
        if (q->since <= 0) {
            continue;
        }
        bool found = false;
        for (size_t k = 0; k < out->len && !found; k++) {
            if (str_eq(buf_str(&out->items[k].url), buf_str(&q->url))) {
                out->items[k].since = q->since;
                found = true;
            }
        }
        if (!found) {
            struct sproto_known_pr *p = DECL_PUSH(*out, a);
            copy_text(&p->url, out->a, &q->url);
            p->since = q->since;
        }
    }
}

void sproto_known_drop(struct sproto_known *k) {
    for (size_t i = 0; i < k->len; i++) {
        buf_drop(&k->items[i].url);
    }
    if (k->items != nullptr) {
        ALLOC_DROP(k->a, k->items, k->cap);
    }
    *k = (struct sproto_known){0};
}

void sproto_ci_load_with_job(const struct sproto_ci_load *l, str repo, const struct sproto_job_event *j, int64_t at,
                             struct allocator *a, struct sproto_ci_load *out) {
    copy_load(out, l, a, false, true, true);
    const struct sproto_ci_job *held = nullptr;
    for (size_t i = 0; i < l->jobs.len; i++) {
        const struct sproto_ci_job *c = &l->jobs.items[i];
        if (c->id == j->id) {
            held = c;
            continue;
        }
        (void)push_job(out, a, c);
    }
    str status = buf_str(&j->status);
    if (held != nullptr && sproto_is(buf_str(&held->status), "running") && sproto_is(status, "waiting") &&
        j->url.len > 0 && str_eq(buf_str(&j->url), buf_str(&held->url))) {
        (void)push_job(out, a, held);
        return;
    }
    if (sproto_is(status, "waiting") || sproto_is(status, "running")) {
        struct sproto_ci_job *c = DECL_PUSH(out->jobs, a);
        c->id = j->id;
        buf_init(&c->repo, out->jobs.a);
        buf_put(&c->repo, repo);
        copy_text(&c->name, out->jobs.a, &j->name);
        copy_text(&c->status, out->jobs.a, &j->status);
        if (j->labels.some) {
            COPY_BUFS(c->runs_on, j->labels.value.items, j->labels.value.len, out->jobs.a);
        }
        copy_text(&c->url, out->jobs.a, &j->url);
        if (sproto_is(status, "waiting")) {
            c->seen = at;
            if (held != nullptr && sproto_is(buf_str(&held->status), "waiting") && held->seen > 0) {
                c->seen = held->seen;
            }
        }
    }
}

void sproto_ci_load_without_run(const struct sproto_ci_load *l, str repo, int64_t number, struct allocator *a,
                                struct sproto_ci_load *out) {
    copy_load(out, l, a, false, true, true);
    for (size_t i = 0; i < l->jobs.len; i++) {
        const struct sproto_ci_job *c = &l->jobs.items[i];
        if (!(str_eq(buf_str(&c->repo), repo) && sproto_ci_job_run(c) == number)) {
            (void)push_job(out, a, c);
        }
    }
}

void sproto_ci_load_without_queued(const struct sproto_ci_load *l, str url, struct allocator *a,
                                   struct sproto_ci_load *out) {
    copy_load(out, l, a, true, false, true);
    for (size_t i = 0; i < l->queue.len; i++) {
        if (!str_eq(buf_str(&l->queue.items[i].url), url)) {
            (void)push_queued(out, a, &l->queue.items[i]);
        }
    }
}

void sproto_ci_load_with_queued(const struct sproto_ci_load *l, const struct sproto_queued_pr *q, struct allocator *a,
                                struct sproto_ci_load *out) {
    sproto_ci_load_without_queued(l, buf_str(&q->url), a, out);
    (void)push_queued(out, a, q);
    sort_queue(out);
}

void sproto_ci_load_with_runners(const struct sproto_ci_load *l, int64_t now, const struct sproto_ci_runner *runners,
                                 size_t count, struct allocator *a, struct sproto_ci_load *out) {
    copy_load(out, l, a, true, true, false);
    for (size_t i = 0; i < count; i++) {
        struct sproto_ci_runner *r = push_runner(out, a, &runners[i]);
        r->offline_since = 0;
        if (sproto_is(buf_str(&r->status), "offline")) {
            r->offline_since = now;
            for (size_t k = 0; k < l->runners.len; k++) {
                const struct sproto_ci_runner *was = &l->runners.items[k];
                if (was->offline_since > 0 && str_eq(buf_str(&was->name), buf_str(&r->name))) {
                    r->offline_since = was->offline_since;
                }
            }
        }
    }
    out->runners_read = now;
}

int64_t sproto_ci_load_stalled(const struct sproto_ci_load *l) {
    int64_t stalled = 0;
    struct buf p;
    buf_init(&p, alloc_heap());
    for (size_t i = 0; i < l->jobs.len; i++) {
        const struct sproto_ci_job *j = &l->jobs.items[i];
        if (!sproto_is(buf_str(&j->status), "waiting") || j->seen <= 0 || (stalled != 0 && j->seen >= stalled)) {
            continue;
        }
        buf_clear(&p);
        sproto_platform_of(j->runs_on.items, j->runs_on.len, &p);
        bool running = false;
        for (size_t k = 0; k < l->jobs.len && !running; k++) {
            running = sproto_is(buf_str(&l->jobs.items[k].status), "running") &&
                      same_platform(&l->jobs.items[k], buf_str(&p));
        }
        if (!running) {
            stalled = j->seen;
        }
    }
    buf_drop(&p);
    return stalled;
}

// Whether the job at url is one of the PR's own: its page names the same job as one of own's.
struct own {
    struct buf *paths;
    size_t count;
};

static bool is_own(const struct own *own, str url) {
    struct buf p;
    buf_init(&p, alloc_heap());
    sproto_job_path(url, &p);
    bool found = false;
    for (size_t i = 0; i < own->count && !found; i++) {
        found = str_eq(buf_str(&own->paths[i]), buf_str(&p));
    }
    buf_drop(&p);
    return found;
}

bool sproto_ci_load_place(const struct sproto_ci_load *l, const struct sproto_check *checks, size_t count,
                          struct allocator *a, struct sproto_queue_place *out) {
    struct allocator *heap = alloc_heap();
    struct own own = {.paths = count > 0 ? ALLOC_ZEROED(heap, struct buf, count) : nullptr};
    for (size_t i = 0; i < count; i++) {
        struct buf p;
        buf_init(&p, heap);
        sproto_job_path(buf_str(&checks[i].url), &p);
        if (p.len > 0) {
            own.paths[own.count++] = p;
        } else {
            buf_drop(&p);
        }
    }
    const struct sproto_ci_job *first = nullptr;
    for (size_t i = 0; i < l->jobs.len; i++) {
        const struct sproto_ci_job *j = &l->jobs.items[i];
        if (!sproto_is(buf_str(&j->status), "waiting") || j->seen == 0 || !is_own(&own, buf_str(&j->url))) {
            continue;
        }
        if (first == nullptr || before(j, first)) {
            first = j;
        }
    }
    bool placed = first != nullptr;
    if (placed) {
        *out = (struct sproto_queue_place){.since = first->seen};
        buf_init(&out->platform, a);
        sproto_platform_of(first->runs_on.items, first->runs_on.len, &out->platform);
        bool read = l->runners_read >= first->seen && l->runners.len > 0;
        size_t able = 0;
        for (size_t i = 0; read && i < l->runners.len; i++) {
            const struct sproto_ci_runner *r = &l->runners.items[i];
            able += sproto_takes(r->labels.items, r->labels.len, first->runs_on.items, first->runs_on.len) ? 1 : 0;
        }
        out->no_runner = read && able == 0;
        for (size_t i = 0; i < l->jobs.len; i++) {
            const struct sproto_ci_job *j = &l->jobs.items[i];
            bool same = false;
            if (!read) {
                same = same_platform(j, buf_str(&out->platform));
            }
            for (size_t k = 0; read && k < l->runners.len && !same; k++) {
                const struct sproto_ci_runner *r = &l->runners.items[k];
                same = sproto_takes(r->labels.items, r->labels.len, first->runs_on.items, first->runs_on.len) &&
                       sproto_takes(r->labels.items, r->labels.len, j->runs_on.items, j->runs_on.len);
            }
            str status = buf_str(&j->status);
            if (!same) {
            } else if (sproto_is(status, "running")) {
                out->running++;
            } else if (sproto_is(status, "waiting") && !is_own(&own, buf_str(&j->url)) && j->seen > 0 &&
                       before(j, first)) {
                out->ahead++;
            }
        }
        if (read && !out->no_runner && out->running == 0) {
            int64_t offline = 0;
            bool up = false;
            for (size_t i = 0; i < l->runners.len && !up; i++) {
                const struct sproto_ci_runner *r = &l->runners.items[i];
                if (!sproto_takes(r->labels.items, r->labels.len, first->runs_on.items, first->runs_on.len)) {
                    continue;
                }
                up = r->offline_since == 0;
                offline = r->offline_since > offline ? r->offline_since : offline;
            }
            out->offline = up ? 0 : offline;
        }
    }
    for (size_t i = 0; i < own.count; i++) {
        buf_drop(&own.paths[i]);
    }
    if (own.paths != nullptr) {
        ALLOC_DROP(heap, own.paths, count);
    }
    return placed;
}

void sproto_queue_place_drop(struct sproto_queue_place *p) {
    buf_drop(&p->platform);
}
