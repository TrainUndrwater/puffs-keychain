"""31 Dec: a reminder put away on Now, by voice or by Clear all kept its Snooze / Done in Messages. Runs nav.c's own
nav_chat_reminders_gone over small stand-in rows, and checks that every way to put one away leads to it."""
import pathlib
import re
import subprocess
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
MAIN = ROOT / "firmware/main"
NAV = (MAIN / "nav.c").read_text()
WATCH = (MAIN / "watch.c").read_text()


def body(src, start):
    i = src.index(start)
    return src[i:src.index("\n}\n", i) + 2]


STUB = r'''
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
enum { KIND_PAL = 4, KIND_ACT = 6 };
#define LV_OBJ_FLAG_CLICKABLE 1
typedef struct ev { void (*cb)(void *); void *ud; } lv_event_dsc_t;
typedef struct o { int kind, flags, nev; lv_event_dsc_t ev[3]; struct o *kid; struct o *rows[8]; int n; } lv_obj_t;
typedef struct { char id[24], word[24]; lv_obj_t *row; } chat_pill_t;
static lv_obj_t LIST, *s_chat_list = &LIST;
static int regroups;
static void chat_pill_cb(void *e) { (void)e; }
static void other_cb(void *e) { (void)e; }
static int kind_of(lv_obj_t *r) { return r->kind; }
static void regroup(void) { regroups++; }
static uint32_t lv_obj_get_child_count(lv_obj_t *o) { return o->n; }
static lv_obj_t *lv_obj_get_child(lv_obj_t *o, int i) { return o == &LIST ? o->rows[i] : o->kid; }
static uint32_t lv_obj_get_event_count(lv_obj_t *o) { return o->nev; }
static lv_event_dsc_t *lv_obj_get_event_dsc(lv_obj_t *o, uint32_t i) { return &o->ev[i]; }
#define lv_event_dsc_get_cb(d) ((d)->cb)
#define lv_event_dsc_get_user_data(d) ((d)->ud)
static bool lv_obj_has_flag(lv_obj_t *o, int f) { return o->flags & f; }
static void lv_obj_delete(lv_obj_t *r)
{
    int k = 0;
    while (LIST.rows[k] != r) k++;
    for (LIST.n--; k < LIST.n; k++) LIST.rows[k] = LIST.rows[k + 1];
}
static bool remind_id(const char *id) { return id && !strncmp(id, "rem-", 4); }
static bool up(const char *id) { return !strcmp(id, "rem-up"); }
'''
RUN = r'''
static lv_obj_t R[6], B[6];
static chat_pill_t P[6];
static void row(int i, int kind, const char *id, bool tapped)
{
    strcpy(P[i].id, id);
    B[i] = (lv_obj_t){ .flags = tapped ? 0 : 1, .nev = 3, .ev = { { other_cb, "junk" }, { chat_pill_cb, &P[i] }, { other_cb, "junk" } } };
    R[i] = (lv_obj_t){ .kind = kind, .kid = &B[i] };
    LIST.rows[LIST.n++] = &R[i];
}
int main(void)
{
    row(0, KIND_ACT, "rem-gone", false);
    row(1, KIND_ACT, "rem-up", false);
    row(2, KIND_ACT, "w12", false);          /* a watch's: not ours */
    row(3, KIND_ACT, "rem-gone", true);      /* answered here: stays grey */
    row(4, KIND_PAL, "rem-gone", false);     /* its bubble */
    row(5, KIND_ACT, "rem-gone", false);     /* opened twice */
    nav_chat_reminders_gone(up);
    for (int i = 0; i < LIST.n; i++) printf("%d ", (int)(LIST.rows[i] - R));
    nav_chat_reminders_gone(up);
    printf("| %d\n", regroups);
    return 0;
}
'''


class AnswersGone(unittest.TestCase):
    def test_only_the_put_away_ones_lose_them(self):
        with tempfile.TemporaryDirectory() as d:
            c = pathlib.Path(d, "t.c")
            c.write_text(STUB + body(NAV, "void nav_chat_reminders_gone(") + RUN)
            exe = pathlib.Path(d, "t")
            subprocess.run(["cc", "-Wall", "-Wno-int-to-pointer-cast", "-o", exe, c], check=True)
            self.assertEqual(subprocess.check_output([exe], text=True).strip(), "1 2 3 4 | 1")

    def test_every_way_leads_there(self):
        tick = body(WATCH, "void watch_tick(void)")
        self.assertIn("if (fresh) nav_chat_reminders_gone(watch_reminder_up);", tick)
        drop = body(WATCH, "static void local_drop(")   # Now, a swipe, Snooze / Done, by voice: fresh also when no list shows it
        self.assertRegex(drop, r"if \(k >= 0\) \{[^}]*s_d\.fresh = true; \}")
        self.assertIn("s_d.fresh = true;", body(WATCH, "static void ac_end("))   # Clear all, once its Undo is over
        up = body(WATCH, "bool watch_reminder_up(")
        self.assertIn("s_ac_keep", up)                                           # while the Undo is up it isn't gone


if __name__ == "__main__":
    unittest.main()
