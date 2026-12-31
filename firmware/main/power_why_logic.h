// power_why_logic.h: the power chip's own record of why it last switched on and off, in words (29 Dec: Puffs started again
// at 7:26:57 AM in a talk, "poweron", no crash, and nothing said whether the button, the voltage or a contact did it).
// Pure, host-tested (tests/host/test_power_why.py). on, off: AXP2101 registers 0x20 and 0x21 as read, -1: not read.
// Read only by the data sheet (V1.4, 6.13.2: "RO"). The off record is cleared when the chip itself loses power, so
// "off by 0x00" after a power-on means the battery's own connection went, not a button or a low voltage
#pragma once
#include <stdio.h>
#include <stddef.h>

static inline void power_why_list(char *out, size_t n, int v, const char *const names[8])
{
    size_t k = 0;
    int unknown = 0;
    out[0] = 0;
    if (v < 0) { snprintf(out, n, "not read"); return; }
    for (int b = 0; b < 8; b++) {
        if (!(v & (1 << b))) continue;
        if (!names[b]) { unknown = 1; continue; }
        int w = snprintf(out + k, n - k, "%s%s", k ? " + " : "", names[b]);
        if (w < 0 || (size_t)w >= n - k) return;
        k += (size_t)w;
    }
    if (!k || unknown) snprintf(out + k, n - k, "%s0x%02x", k ? " + " : "", v & 0xff);   // none, or one the chip's list doesn't have
}
static inline void power_why_words(char *out, size_t n, int on, int off, int mv)
{
    static const char *const ON[8] = { "button", "IRQ pin", "USB in", "battery charged up", "battery in", "always-on pin" };
    static const char *const OFF[8] = { "button held", "software", "power pin low", "system voltage low", "USB voltage high",
                                        "supply rail low", "supply rail high", "too hot" };
    char a[100], b[160];
    power_why_list(a, sizeof(a), on, ON);
    power_why_list(b, sizeof(b), off, OFF);
    snprintf(out, n, "power chip: on by %s, off by %s, battery %d mV", a, b, mv);
}
