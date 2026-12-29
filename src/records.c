// The records and their JSON, a note's names and states, and where the state lives.
#include "internal.h"
#include "platform/file.h"
#include "platform/system.h"
#include <base/codec.h>

// Every record reads as Go's encoding/json reads one: a missing field stays empty, and a null
// leaves it empty.
#define SPROTO_GO .defaulted = true, .null_empty = true

DECL_DESCRIBE(sproto_check, SPROTO_CHECK, SPROTO_GO);
DECL_DESCRIBE(sproto_note, SPROTO_NOTE, SPROTO_GO);
DECL_DESCRIBE(sproto_conversation, SPROTO_CONVERSATION, SPROTO_GO);
DECL_DESCRIBE(sproto_conversation_ref, SPROTO_CONVERSATION_REF, SPROTO_GO);
DECL_DESCRIBE(sproto_save_request, SPROTO_SAVE_REQUEST, SPROTO_GO);
DECL_DESCRIBE(sproto_account_reading, SPROTO_ACCOUNT_READING, SPROTO_GO);
DECL_DESCRIBE(sproto_ask_request, SPROTO_ASK_REQUEST, SPROTO_GO);

// ---- Go's []byte: standard base64 with padding (ix/base's)

void sproto_bytes_encode(str bytes, struct buf *out) {
    base64_encode(out, base64_standard, bytes);
}

STATUS enum status sproto_bytes_decode(str text, struct buf *out, struct error *err) {
    // Line breaks are passed over, as Go's encoding/base64 does.
    if (base64_decode_lines(out, base64_standard, text)) {
        return status_ok;
    }
    // Go's words: the first byte (line breaks not counted) that is no base64, else the end.
    size_t at = 0;
    for (size_t i = 0; i < text.len; i++) {
        char c = text.ptr[i];
        if (c == '\r' || c == '\n') {
            continue;
        }
        bool digit = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '+' ||
                     c == '/' || c == '=';
        if (!digit) {
            break;
        }
        at++;
    }
    error_set(err, "illegal base64 data at input byte %zu", at);
    return status_failed;
}

// ---- a note's names and states

void sproto_note_key(const struct sproto_note *n, struct buf *out) {
    buf_format(out, "%.*s/%.*s#%lld", (int)n->host.len, n->host.ptr, (int)n->repo.len, n->repo.ptr,
               (long long)n->number);
}

void sproto_note_ref(const struct sproto_note *n, struct buf *out) {
    buf_format(out, "#%lld", (long long)n->number);
}

bool sproto_note_done(const struct sproto_note *n) {
    static const char *const done[] = {"merged", "closed", "live", "failed", "withdrawn"};
    for (size_t i = 0; i < sizeof done / sizeof done[0]; i++) {
        if (sproto_is(buf_str(&n->state), done[i])) return true;
    }
    return false;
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
