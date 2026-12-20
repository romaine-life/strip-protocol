// The CI load's records as ix/pr reads Forgejo's into them (ciload.go): its jobs waiting or running, anvil's line
// and the runners. Nothing in the strip keeps or shows them now; they go with ix/pr's read (SES-1020).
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
