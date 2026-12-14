// status_text.c: the words of the problem capsule on home (iOS redesign 18). No LVGL, so the
// host tests compile it (tests/host/test_status_capsule.py).
#include <stdio.h>
#include <string.h>
#include <stddef.h>

// One message, two lines in the capsule: the title up to the first ". ", ": " or line
// break, the rest in grey under it (sentence case, no closing full stops). "Not on Wi-Fi. Try
// again in a moment." -> "Not on Wi-Fi" / "Try again in a moment"
void avatar_status_split(const char *text, char *title, size_t tn, char *sub, size_t sn)
{
    size_t n = strlen(text), cut = n, skip = 0;
    for (size_t i = 0; i < n; i++) {
        if (text[i] == '\n') { cut = i; skip = 1; break; }
        if ((text[i] == '.' || text[i] == ':') && text[i + 1] == ' ') { cut = i; skip = 2; break; }
    }
    snprintf(title, tn, "%.*s", (int)cut, text);
    snprintf(sub, sn, "%s", cut < n ? text + cut + skip : "");
    for (char *p = title; p; p = p == title ? sub : NULL) {
        size_t k = strlen(p);
        while (k && (p[k - 1] == '.' || p[k - 1] == ' ')) p[--k] = 0;   // no closing full stop
        if (p[0] >= 'a' && p[0] <= 'z' && strncmp(p, "microSD", 7)) p[0] -= 32;   // sentence case
    }
}

