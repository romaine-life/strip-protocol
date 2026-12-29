// The few words the records rest on: a literal compared, and a moment said as the strip says it.
#include "internal.h"
#include "platform/system.h"
#include <base/dates.h>

bool sproto_is(str s, const char *literal) {
    return str_eq(s, str_from(literal));
}

void sproto_clock_at(int64_t at, struct sproto_clock now, struct buf *out) {
    int32_t (*offset)(int64_t) = now.offset != nullptr ? now.offset : platform_utc_offset;
    struct date_moment when = {.unix = at, .offset = offset(at)};
    struct date_wall day = date_wall_of(when);
    struct date_wall today = date_wall_of((struct date_moment){.unix = now.now, .offset = offset(now.now)});
    bool same_day = day.year == today.year && day.year_day == today.year_day;
    date_format(out, when, same_day ? "3:04 PM" : "Jan 2 3:04 PM");
}
THIS DOES NOT COMPILE (a trial: it is to come back)
