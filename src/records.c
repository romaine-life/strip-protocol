// The records and their JSON (note.go, deliver.go, ciload.go, the requests), a note's names and
// states, the timings a read adds, where the state lives, and an approval's check.
#include "internal.h"

// Every record reads as Go's encoding/json reads one: a missing field stays empty, and a null
// leaves it empty.
#define SPROTO_GO .defaulted = true, .null_empty = true

DECL_DESCRIBE(sproto_check, SPROTO_CHECK, SPROTO_GO);
DECL_DESCRIBE(sproto_step_to_come, SPROTO_STEP_TO_COME, SPROTO_GO);
DECL_DESCRIBE(sproto_note, SPROTO_NOTE, SPROTO_GO);
DECL_DESCRIBE(sproto_conversation, SPROTO_CONVERSATION, SPROTO_GO);
DECL_DESCRIBE(sproto_timing, SPROTO_TIMING, SPROTO_GO);
DECL_DESCRIBE(sproto_run_event, SPROTO_RUN_EVENT, SPROTO_GO);
DECL_DESCRIBE(sproto_job_event, SPROTO_JOB_EVENT, SPROTO_GO);
DECL_DESCRIBE(sproto_request, SPROTO_REQUEST, .defaulted = true);
DECL_DESCRIBE(sproto_response, SPROTO_RESPONSE, .defaulted = true);
DECL_DESCRIBE(sproto_conversation_ref, SPROTO_CONVERSATION_REF, SPROTO_GO);
DECL_DESCRIBE(sproto_save_request, SPROTO_SAVE_REQUEST, SPROTO_GO);
DECL_DESCRIBE(sproto_wait_request, SPROTO_WAIT_REQUEST, SPROTO_GO);
DECL_DESCRIBE(sproto_mark, SPROTO_MARK, SPROTO_GO);
DECL_DESCRIBE(sproto_hold_request, SPROTO_HOLD_REQUEST, SPROTO_GO);
DECL_DESCRIBE(sproto_account_reading, SPROTO_ACCOUNT_READING, SPROTO_GO);
DECL_DESCRIBE(sproto_ask_request, SPROTO_ASK_REQUEST, SPROTO_GO);
DECL_DESCRIBE(sproto_rerun_request, SPROTO_RERUN_REQUEST, SPROTO_GO);
DECL_DESCRIBE(sproto_own_request, SPROTO_NOTE_SESSION, SPROTO_GO);
DECL_DESCRIBE(sproto_continue_request, SPROTO_NOTE_SESSION, SPROTO_GO);
DECL_DESCRIBE(sproto_remote_wait_request, SPROTO_NOTE_SESSION, SPROTO_GO);
DECL_DESCRIBE(sproto_give_request, SPROTO_GIVE_REQUEST, SPROTO_GO);
DECL_DESCRIBE(sproto_pc_result, SPROTO_PC_RESULT, SPROTO_GO);
DECL_DESCRIBE(sproto_step_done, SPROTO_STEP_DONE, SPROTO_GO);
DECL_DESCRIBE(sproto_refresh, SPROTO_REFRESH, SPROTO_GO);
DECL_DESCRIBE(sproto_target, SPROTO_TARGET, SPROTO_GO);
DECL_DESCRIBE(sproto_delivery, SPROTO_DELIVERY, SPROTO_GO);
DECL_DESCRIBE(sproto_ci_job, SPROTO_CI_JOB, SPROTO_GO);
DECL_DESCRIBE(sproto_queued_pr, SPROTO_QUEUED_PR, SPROTO_GO);
DECL_DESCRIBE(sproto_ci_runner, SPROTO_CI_RUNNER, SPROTO_GO);
DECL_DESCRIBE(sproto_ci_load, SPROTO_CI_LOAD, SPROTO_GO);
DECL_DESCRIBE(sproto_approval_request, SPROTO_APPROVAL_REQUEST, SPROTO_GO);

// ---- Go's []byte: standard base64 with padding

static const char base64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

void sproto_bytes_encode(str bytes, struct buf *out) {
    size_t i = 0;
    for (; i + 3 <= bytes.len; i += 3) {
        uint32_t v = ((uint32_t)(unsigned char)bytes.ptr[i] << 16) | ((uint32_t)(unsigned char)bytes.ptr[i + 1] << 8) |
                     (unsigned char)bytes.ptr[i + 2];
        buf_put_byte(out, base64[(v >> 18) & 63u]);
        buf_put_byte(out, base64[(v >> 12) & 63u]);
        buf_put_byte(out, base64[(v >> 6) & 63u]);
        buf_put_byte(out, base64[v & 63u]);
    }
    size_t left = bytes.len - i;
    if (left == 0) {
        return;
    }
    uint32_t v = (uint32_t)(unsigned char)bytes.ptr[i] << 16;
    if (left == 2) {
        v |= (uint32_t)(unsigned char)bytes.ptr[i + 1] << 8;
    }
    buf_put_byte(out, base64[(v >> 18) & 63u]);
    buf_put_byte(out, base64[(v >> 12) & 63u]);
    buf_put_byte(out, left == 2 ? base64[(v >> 6) & 63u] : '=');
    buf_put_byte(out, '=');
}

static int base64_value(char c) {
    for (int i = 0; i < 64; i++) {
        if (base64[i] == c) {
            return i;
        }
    }
    return -1;
}

STATUS enum status sproto_bytes_decode(str text, struct buf *out, struct error *err) {
    // Go's encoding/base64 skips line breaks; anything else outside the alphabet is illegal.
    uint32_t v = 0;
    int have = 0;
    size_t pad = 0;
    size_t at = 0;
    for (size_t i = 0; i < text.len; i++) {
        char c = text.ptr[i];
        if (c == '\r' || c == '\n') {
            continue;
        }
        if (c == '=') {
            if (have < 2) {
                error_set(err, "illegal base64 data at input byte %zu", at);
                return status_failed;
            }
            pad++;
            at++;
            continue;
        }
        int d = base64_value(c);
        if (d < 0 || pad > 0) {
            error_set(err, "illegal base64 data at input byte %zu", at);
            return status_failed;
        }
        v = (v << 6) | (uint32_t)d;
        have++;
        at++;
        if (have == 4) {
            buf_put_byte(out, (char)((v >> 16) & 0xFFu));
            buf_put_byte(out, (char)((v >> 8) & 0xFFu));
            buf_put_byte(out, (char)(v & 0xFFu));
            v = 0;
            have = 0;
        }
    }
    if (have == 1 || (have > 0 && (size_t)have + pad != 4) || (have == 0 && pad > 0)) {
        error_set(err, "illegal base64 data at input byte %zu", at);
        return status_failed;
    }
    if (have == 2) {
        buf_put_byte(out, (char)((v >> 4) & 0xFFu));
    } else if (have == 3) {
        buf_put_byte(out, (char)((v >> 10) & 0xFFu));
        buf_put_byte(out, (char)((v >> 2) & 0xFFu));
    }
    return status_ok;
}

// ---- a note's names and states

bool sproto_note_commit(const struct sproto_note *n) {
    return n->number == 0 && n->merge.len > 0;
}

void sproto_note_key(const struct sproto_note *n, struct buf *out) {
    if (sproto_note_commit(n)) {
        buf_format(out, "%.*s/%.*s@%.*s", (int)n->host.len, n->host.ptr, (int)n->repo.len, n->repo.ptr,
                   (int)n->merge.len, n->merge.ptr);
        return;
    }
    buf_format(out, "%.*s/%.*s#%lld", (int)n->host.len, n->host.ptr, (int)n->repo.len, n->repo.ptr,
               (long long)n->number);
}

void sproto_note_ref(const struct sproto_note *n, struct buf *out) {
    if (sproto_note_commit(n)) {
        sproto_short(buf_str(&n->merge), 7, out);
        return;
    }
    buf_format(out, "#%lld", (long long)n->number);
}

bool sproto_note_done(const struct sproto_note *n) {
    return sproto_is(buf_str(&n->state), "merged") || sproto_is(buf_str(&n->state), "closed");
}

bool sproto_note_releasing(const struct sproto_note *n) {
    return sproto_is(buf_str(&n->state), "merged") &&
           (sproto_is(buf_str(&n->release), SPROTO_CHECK_RUNNING) ||
            sproto_is(buf_str(&n->release), SPROTO_CHECK_WAITING));
}

bool sproto_note_running(const struct sproto_note *n) {
    if ((n->ci_started > 0 && n->ci_finished == 0 && !sproto_note_done(n)) ||
        (sproto_note_releasing(n) && n->release_started > 0)) {
        return true;
    }
    if (sproto_note_done(n)) {
        return false;
    }
    for (size_t i = 0; i < n->checks.len; i++) {
        if (sproto_is(buf_str(&n->checks.items[i].state), SPROTO_CHECK_RUNNING) && n->checks.items[i].started > 0) {
            return true;
        }
    }
    return false;
}

str sproto_note_phase(const struct sproto_note *n) {
    if (sproto_note_done(n) && sproto_note_releasing(n)) {
        return STR(SPROTO_PHASE_MAIN_CI);
    }
    if (sproto_note_done(n)) {
        return STR(SPROTO_PHASE_DELIVERY);
    }
    if (sproto_is(buf_str(&n->state), "CI running")) {
        return STR(SPROTO_PHASE_CI);
    }
    for (size_t i = 0; i < n->checks.len; i++) {
        str s = buf_str(&n->checks.items[i].state);
        if (sproto_is(s, SPROTO_CHECK_RUNNING) || sproto_is(s, SPROTO_CHECK_WAITING)) {
            return STR(SPROTO_PHASE_CI);
        }
    }
    return STR(SPROTO_PHASE_MERGE);
}

void sproto_note_cell(const struct sproto_note *n, struct buf *out) {
    if (n->title.len == 0) {
        buf_put(out, buf_str(&n->url));
        return;
    }
    struct buf cut;
    buf_init(&cut, alloc_heap());
    sproto_cut_width(buf_str(&n->title), SPROTO_PR_TITLE_WIDTH, &cut);
    buf_put_byte(out, '[');
    sproto_link_text(buf_str(&cut), out);
    buf_put(out, STR("]("));
    buf_put(out, buf_str(&n->url));
    buf_put_byte(out, ')');
    buf_drop(&cut);
}

void sproto_head_title(const struct sproto_note *n, struct buf *out) {
    struct buf t;
    buf_init(&t, alloc_heap());
    if (n->title.len == 0) {
        str base = sproto_path_base(buf_str(&n->repo));
        buf_format(&t, "%.*s #%lld", (int)base.len, base.ptr, (long long)n->number);
    } else {
        sproto_cut_width(buf_str(&n->title), SPROTO_PR_TITLE_WIDTH, &t);
    }
    sproto_plain(buf_str(&t), out);
    buf_drop(&t);
}

// ---- timings

static void add_timing(struct sproto_timings *out, struct allocator *a, const struct sproto_note *n, str name,
                       str source, int64_t seconds, int64_t at) {
    struct sproto_timing *t = DECL_PUSH(*out, a);
    buf_init(&t->repo, a);
    buf_init(&t->name, a);
    buf_init(&t->source, a);
    buf_put(&t->repo, buf_str(&n->repo));
    buf_put(&t->name, name);
    buf_put(&t->source, source);
    t->seconds = seconds;
    t->at = at;
}

void sproto_finished(const struct sproto_note *n, struct allocator *a, struct sproto_timings *out) {
    bool through = n->checks.len > 0;
    for (size_t i = 0; i < n->checks.len; i++) {
        const struct sproto_check *c = &n->checks.items[i];
        str state = buf_str(&c->state);
        if (sproto_is(state, SPROTO_CHECK_PASSED) || sproto_is(state, SPROTO_CHECK_WARNING)) {
            if (c->took > 0) {
                add_timing(out, a, n, buf_str(&c->name), buf_str(&n->head), c->took,
                           n->merged > n->updated ? n->merged : n->updated);
            }
        } else if (!sproto_is(state, SPROTO_CHECK_SKIPPED)) {
            through = false;
        }
    }
    struct buf ref;
    buf_init(&ref, alloc_heap());
    sproto_note_ref(n, &ref);
    if (sproto_is(buf_str(&n->state), "merged") && through && n->opened > 0 && n->merged > n->opened) {
        add_timing(out, a, n, STR(SPROTO_WHOLE_PR), buf_str(&ref), n->merged - n->opened, n->merged);
    }
    if (through && n->ci_started > 0 && n->ci_finished > n->ci_started) {
        add_timing(out, a, n, STR(SPROTO_STAGE_CI), buf_str(&n->head), n->ci_finished - n->ci_started,
                   n->ci_finished);
    }
    if (sproto_is(buf_str(&n->release), SPROTO_CHECK_PASSED) && n->release_started > 0 &&
        n->released > n->release_started) {
        add_timing(out, a, n, STR(SPROTO_STAGE_RELEASE), buf_str(&ref), n->released - n->release_started,
                   n->released);
        if (through && n->ci_started > 0 && n->released > n->ci_started) {
            add_timing(out, a, n, STR(SPROTO_STAGE_TOTAL), buf_str(&ref), n->released - n->ci_started, n->released);
        }
    }
    buf_drop(&ref);
}

void sproto_timings_drop(struct sproto_timings *t) {
    for (size_t i = 0; i < t->len; i++) {
        decl_drop(&sproto_timing_decl, &t->items[i]);
    }
    if (t->items != nullptr) {
        ALLOC_DROP(t->a, t->items, t->cap);
    }
    *t = (struct sproto_timings){0};
}

// ---- where the state lives

void sproto_base(struct buf *out) {
    struct buf base;
    buf_init(&base, alloc_heap());
    if (platform_env(platform_env_xdg_state, &base) && base.len > 0) {
        buf_put(out, buf_str(&base));
        buf_drop(&base);
        return;
    }
    buf_clear(&base);
    (void)platform_home(&base);
    struct buf local;
    buf_init(&local, alloc_heap());
    platform_path_join(&local, buf_str(&base), STR(".local"));
    platform_path_join(out, buf_str(&local), STR("state"));
    buf_drop(&local);
    buf_drop(&base);
}

void sproto_dir(struct buf *out) {
    struct buf base;
    buf_init(&base, alloc_heap());
    sproto_base(&base);
    platform_path_join(out, buf_str(&base), STR("strip-owner"));
    buf_drop(&base);
}

void sproto_socket_path(struct buf *out) {
    struct buf dir;
    buf_init(&dir, alloc_heap());
    sproto_dir(&dir);
    platform_path_join(out, buf_str(&dir), STR("owner.sock"));
    buf_drop(&dir);
}

// ---- approvals

// The longest reason a session may give, which the approver reads.
#define APPROVAL_REASON_MOST 500u

STATUS enum status sproto_approval_check(const struct sproto_approval_request *r, struct error *err) {
    str kind = buf_str(&r->kind);
    if (r->session.len == 0) {
        error_set(err, "an approval is a session's: run it in a Claude or Codex conversation");
        return status_failed;
    }
    if (sproto_is(kind, SPROTO_APPROVAL_BREAK_GLASS)) {
        error_set(err, "%s", SPROTO_BREAK_GLASS_REFUSED);
        return status_failed;
    }
    bool scoped = sproto_is(kind, SPROTO_APPROVAL_SCOPED);
    if (!scoped && !sproto_is(kind, SPROTO_APPROVAL_AZURE)) {
        struct buf q;
        buf_init(&q, alloc_heap());
        sproto_go_quote(kind, &q);
        error_set(err, "--kind is %s, %s, not %.*s", SPROTO_APPROVAL_SCOPED, SPROTO_APPROVAL_AZURE, (int)q.len, q.ptr);
        buf_drop(&q);
        return status_failed;
    }
    if (scoped && sproto_trim(buf_str(&r->scope)).len == 0) {
        error_set(err, "--kind scoped takes --scope, the scope owner-guard's refusal names (\"ssh upstairspc\")");
        return status_failed;
    }
    if (!scoped && r->scope.len > 0) {
        error_set(err, "--scope goes with --kind scoped alone");
        return status_failed;
    }
    if (sproto_trim(buf_str(&r->reason)).len == 0) {
        error_set(err, "--reason says what the grant is for, shown to Nelson");
        return status_failed;
    }
    if (r->reason.len > APPROVAL_REASON_MOST) {
        error_set(err, "--reason is %zu bytes; keep it under %u", r->reason.len, APPROVAL_REASON_MOST);
        return status_failed;
    }
    if (r->minutes < 0 || r->minutes > 480) {
        error_set(err, "--minutes is 15 to 480, not %lld", (long long)r->minutes);
        return status_failed;
    }
    return status_ok;
}
