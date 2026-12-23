// Lists in Puffs' bubbles (owner, 22 Dec 12:23 PM: a recipe "should be formatted. It's like here are the ingredients
// and here are the steps"). A small subset only, line by line: "- " / "* " / "• " a bullet, "1. " a numbered step,
// "## Heading", "**Heading**" or a short "Ingredients:" line a heading. Inline ** and stray # or ` go; no tables,
// links or italics. Plain back-and-forth has none of these and shows as it always did.
// No LVGL here (tests/host/test_chat_fmt.py compiles it); nav.c lays the lines out.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum { CF_PLAIN, CF_HEAD, CF_BULLET, CF_NUM } cf_kind_t;

typedef struct {
    uint8_t kind;        // cf_kind_t
    char mark[5];        // the bullet "\xE2\x80\xA2" or the step's number "12."; "" otherwise
    uint16_t at, len;    // the line's words, cleaned, in the caller's buffer (NUL after each)
} cf_line_t;

#define CF_HEAD_MAX 32   // a heading line is at most this long ("Ingredients", "Steps", "What you need")

// in, split into lines (empty ones dropped), each line's words cleaned into buf. Returns the number of lines, at most
// maxl; past that, the rest goes on in the last line as plain words. buf: at least strlen(in) + maxl + 1.
size_t cf_parse(const char *in, char *buf, size_t bufn, cf_line_t *lines, size_t maxl);
// any heading, bullet or numbered line: false for plain words, which keep the single label they always had
bool cf_structured(const cf_line_t *lines, size_t n);
// plain words with ** and stray # / ` taken out, in place (a bubble with no list shows these)
void cf_strip(char *s);
