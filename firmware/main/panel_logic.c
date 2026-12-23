// panel_logic.c: see panel_logic.h.
#include "panel_logic.h"
#include <stddef.h>

void *pl_go(pl_t *s, void *t)
{
    if (!t || s->open == t) return NULL;
    void *drop = s->under && s->under != t && s->under != s->open ? s->under : NULL;
    s->under = s->open;
    s->open = t;
    return drop;
}

void *pl_leave(pl_t *s)
{
    void *drop = s->under && s->under != s->open ? s->under : NULL;
    s->open = NULL;
    s->under = NULL;
    return drop;
}

void *pl_landed(pl_t *s)
{
    void *drop = s->under && s->under != s->open ? s->under : NULL;
    s->under = NULL;
    return drop;
}

void pl_take(pl_t *s, void *t, void **a, void **b)
{
    *a = s->open && s->open != t ? s->open : NULL;
    *b = s->under && s->under != t && s->under != s->open ? s->under : NULL;
    s->open = t;
    s->under = NULL;
}

void pl_swap(pl_t *s, void *t)
{
    s->under = s->open;
    s->open = t;
}

bool pl_may_show(const pl_t *s, const void *p, bool open_moving, bool p_moving)
{
    if (!p) return false;
    if (p == s->open) return true;
    if (p == s->under && s->open && open_moving) return true;
    return p_moving && p != s->under;   // leaving on its own spring (an app pulled home)
}

bool pl_home_settled(const pl_t *s, bool any_showing, bool sheet_open, bool sheet_moving, bool home_active, bool covered)
{
    return !s->open && !s->under && !any_showing && !sheet_open && !sheet_moving && home_active && !covered;
}
