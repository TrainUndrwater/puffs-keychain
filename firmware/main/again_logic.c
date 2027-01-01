#include "again_logic.h"
#include <stdio.h>
#include <string.h>

typedef struct { bool post; const char *path, *arg, *name; again_t k; } rule_t;
// arg: in the query, whole ("a=pause"), or "" for any. What does more than one thing, or sends or starts something, is named too: NO.
// Not here because it asks again by itself: what plays (/music), the alerts (/watch), /camera/pending, a clip's frames
static const rule_t RULES[] = {
    { true,  "/music/act", "a=next", "next", AGAIN_NO },
    { true,  "/music/act", "a=prev", "previous", AGAIN_NO },
    { true,  "/watch/act", "a=yes", "an alert's yes", AGAIN_NO },
    { true,  "/live/call", "", "a talk", AGAIN_NO },
    { true,  "/ask", "", "a question", AGAIN_NO },               // (talk.c sends one again itself, only if it never left)
    { true,  "/music/act", "a=play", "play", AGAIN_UNSENT },
    { true,  "/music/play", "", "a Recent", AGAIN_UNSENT },
    { true,  "/watch/act", "a=confirm", "Watch it", AGAIN_UNSENT },
    { true,  "/music/act", "a=pause", "pause", AGAIN_SAFE },
    { true,  "/music/act", "a=vol", "volume", AGAIN_SAFE },
    { true,  "/music/act", "a=svol", "a speaker's volume", AGAIN_SAFE },
    { true,  "/music/act", "a=shuffle", "shuffle", AGAIN_SAFE },
    { true,  "/music/act", "a=repeat", "repeat", AGAIN_SAFE },
    { true,  "/music/room", "join=1", "a room joining", AGAIN_SAFE },
    { true,  "/music/room", "leave=1", "a room leaving", AGAIN_SAFE },
    { true,  "/music/room", "toggle=1", "a room in or out", AGAIN_NO },
    { true,  "/music/room", "everywhere=1", "everywhere", AGAIN_NO },
    { true,  "/music/room", "", "a room chosen", AGAIN_SAFE },
    { true,  "/watch/act", "a=stop", "a watch's stop", AGAIN_SAFE },
    { true,  "/watch/act", "a=cancel", "a watch's cancel", AGAIN_SAFE },
    { true,  "/watch/act", "a=pause", "a watch's pause", AGAIN_SAFE },
    { true,  "/watch/act", "a=resume", "a watch's resume", AGAIN_SAFE },
    { true,  "/watch/settings", "", "alert settings", AGAIN_SAFE },
    { true,  "/camera/settings", "", "camera settings", AGAIN_SAFE },
    { false, "/music/recents", "", "Recents", AGAIN_SAFE },
    { false, "/music/rooms", "", "the rooms", AGAIN_SAFE },
    { false, "/music/limits", "", "the rooms' limits", AGAIN_SAFE },
    { false, "/music/art", "", "a cover", AGAIN_SAFE },
    { false, "/camera/app", "", "the cameras", AGAIN_SAFE },
    { false, "/camera/frame", "f=jpg", "a clip's frame", AGAIN_NO },   // (camplay.c asks for it again itself)
    { false, "/camera/frame", "", "a camera's picture", AGAIN_SAFE },
};

static bool has_arg(const char *q, const char *arg)   // whole, between & and &
{
    const size_t n = strlen(arg);
    if (!n) return true;
    for (const char *p = q; p; p = strchr(p, '&')) {
        if (*p == '&') p++;
        if (!strncmp(p, arg, n) && (!p[n] || p[n] == '&')) return true;
    }
    return false;
}

again_t again_kind(bool post, const char *path, const char **name)
{
    const char *q = strchr(path, '?');
    const size_t n = q ? (size_t)(q - path) : strlen(path);
    for (unsigned i = 0; i < sizeof(RULES) / sizeof(RULES[0]); i++) {
        const rule_t *r = &RULES[i];
        if (r->post != post || strlen(r->path) != n || strncmp(r->path, path, n) || !has_arg(q ? q + 1 : "", r->arg)) continue;
        if (name) *name = r->name;
        return r->k;
    }
    return AGAIN_NO;
}

bool again_may(again_t k, bool left, int status, bool lost)
{
    if (!lost || (status && status != 200)) return false;   // (200: its answer was cut short)
    return k == AGAIN_SAFE || (k == AGAIN_UNSENT && !left);
}

bool mark_is(const char *a) { return !strcmp(a, "done") || !strcmp(a, "no"); }

static mark_t *find(marks_t *q, const char *id)
{
    for (int i = 0; i < MARKS; i++) if (q->m[i].id[0] && !strcmp(q->m[i].id, id)) return &q->m[i];
    return NULL;
}

void marks_add(marks_t *q, const char *id, const char *a, int64_t now)
{
    if (!*id) return;
    mark_t *m = find(q, id);
    for (int i = 0; i < MARKS && !m; i++) if (!q->m[i].id[0]) m = &q->m[i];
    if (!m) {
        m = &q->m[0];
        for (int i = 1; i < MARKS; i++) if (q->m[i].since < m->since) m = &q->m[i];
    }
    *m = (mark_t){ .since = now, .at = now };
    snprintf(m->id, sizeof(m->id), "%s", id);
    snprintf(m->a, sizeof(m->a), "%s", a);
}

const mark_t *marks_due(const marks_t *q, int64_t now)
{
    const mark_t *d = NULL;
    for (int i = 0; i < MARKS; i++) {
        const mark_t *m = &q->m[i];
        if (m->id[0] && m->at <= now && (!d || m->at < d->at)) d = m;
    }
    return d;
}

mark_end_t marks_answer(marks_t *q, const char *id, int status, int64_t now)
{
    mark_t *m = find(q, id);
    if (!m) return MARK_HAS_IT;
    m->tries++;
    if (status && status != 200) m->refused++;
    if (status != 200 && m->refused < MARK_REFUSED && now - m->since < MARK_KEEP_MS) {
        m->at = now + (m->tries == 1 ? MARK_SOON_MS : MARK_RETRY_MS);
        return MARK_KEPT;
    }
    m->id[0] = 0;
    return status == 200 ? MARK_HAS_IT : MARK_GIVEN_UP;
}

bool marks_has(const marks_t *q, const char *id) { return find((marks_t *)q, id) != NULL; }
