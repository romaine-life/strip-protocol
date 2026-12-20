// What the component's files share.
#ifndef SPROTO_INTERNAL_H
#define SPROTO_INTERNAL_H

#include "../include/sproto.h"
#include <platform.h>
#include <retry.h>
#include <stdio.h>
#include <string.h>

// Whether s and the zero-terminated literal are the same.
bool sproto_is(str s, const char *literal);

#endif
