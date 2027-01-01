#include "sonos_plan.h"

#include <stdio.h>
#include <string.h>

static const sx_member_t *member_of(const sx_group_t *g, const char *uuid)
{
    for (int i = 0; i < g->member_count; i++)
        if (!strcmp(g->members[i].uuid, uuid)) return &g->members[i];
    return NULL;
}

static const sx_member_t *find(const sx_group_t *g, int n, const char *uuid)
{
    for (int i = 0; i < n; i++) {
        const sx_member_t *m = member_of(&g[i], uuid);
        if (m) return m;
    }
    return NULL;
}

static void add(sp_plan_t *p, sp_action_t a, const char *ip, const char *uri, bool rejoin)
{
    if (p->n >= SP_MAX_STEPS) return;
    sp_step_t *s = &p->step[p->n++];
    s->action = a;
    s->rejoin = rejoin;
    snprintf(s->ip, sizeof(s->ip), "%s", ip);
    snprintf(s->uri, sizeof(s->uri), "%s", uri);
}

static void join(sp_plan_t *p, const sx_member_t *m, const char *coordinator)
{
    char uri[80];
    snprintf(uri, sizeof(uri), "x-rincon:%s", coordinator);
    add(p, SP_JOIN, m->ip, uri, false);
}

static bool start(const sx_group_t *g, int n, int sel, sp_plan_t *out)
{
    out->n = 0;
    out->follow[0] = '\0';
    return sel >= 0 && sel < n && g[sel].member_count > 0;
}

void sp_plan_toggle(const sx_group_t *g, int n, int sel, const char *room, const char *uuid, sp_plan_t *out)
{
    if (!start(g, n, sel, out)) return;
    const sx_group_t *cur = &g[sel];
    const sx_member_t *coord = &cur->members[cur->coordinator_index];
    const sx_member_t *m = member_of(cur, uuid);

    if (!m) {
        m = find(g, n, uuid);
        if (m) join(out, m, cur->coordinator_uuid);
        return;
    }
    if (cur->member_count < 2) return;  // the last speaker can't leave itself

    // Another member to carry the group on if this one was running it.
    const sx_member_t *other = m == coord ? &cur->members[cur->coordinator_index ? 0 : 1] : coord;
    if (m == coord) add(out, SP_DELEGATE, m->ip, other->uuid, false);
    else add(out, SP_LEAVE, m->ip, "", false);
    if (!strcmp(room, uuid)) snprintf(out->follow, sizeof(out->follow), "%s", other->uuid);
}

void sp_plan_all(const sx_group_t *g, int n, int sel, sp_plan_t *out)
{
    if (!start(g, n, sel, out)) return;
    for (int i = 0; i < n; i++) {
        if (i == sel) continue;
        for (int m = 0; m < g[i].member_count; m++) join(out, &g[i].members[m], g[sel].coordinator_uuid);
    }
}

void sp_plan_only(const sx_group_t *g, int n, int sel, const char *uuid, sp_plan_t *out)
{
    if (!start(g, n, sel, out)) return;
    const sx_group_t *cur = &g[sel];
    const sx_member_t *coord = &cur->members[cur->coordinator_index];
    const sx_member_t *keep = find(g, n, uuid);
    if (!keep) return;
    snprintf(out->follow, sizeof(out->follow), "%s", uuid);

    if (!member_of(cur, uuid)) {
        // From another group: bring it over first so the music comes with it.
        join(out, keep, cur->coordinator_uuid);
    }
    if (keep != coord) add(out, SP_DELEGATE, coord->ip, uuid, true);
    for (int i = 0; i < cur->member_count; i++)
        if (strcmp(cur->members[i].uuid, uuid)) add(out, SP_LEAVE, cur->members[i].ip, "", false);
}

void sp_plan_input(const sx_group_t *g, int n, int sel, sp_input_t input, const char *uuid, sp_plan_t *out)
{
    if (!start(g, n, sel, out)) return;
    const sx_group_t *cur = &g[sel];
    const sx_member_t *coord = &cur->members[cur->coordinator_index];
    char uri[80];
    switch (input) {
    case SP_IN_MUSIC:
        snprintf(uri, sizeof(uri), "x-rincon-queue:%s#0", coord->uuid);
        break;
    case SP_IN_LINE_IN:
        if (!find(g, n, uuid)) return;
        snprintf(uri, sizeof(uri), "x-rincon-stream:%s", uuid);
        break;
    case SP_IN_TV: {
        // A soundbar only plays its TV when it runs the group itself.
        const sx_member_t *bar = member_of(cur, uuid);
        if (!bar) return;
        if (bar != coord) add(out, SP_DELEGATE, coord->ip, bar->uuid, true);
        coord = bar;
        snprintf(uri, sizeof(uri), "x-sonos-htastream:%s:spdif", bar->uuid);
        break;
    }
    default:
        return;
    }
    add(out, SP_SOURCE, coord->ip, uri, false);
}
