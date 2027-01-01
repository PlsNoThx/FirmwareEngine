// cc -std=c11 -Wall -Wextra -I.. ../sonos_plan.c test_sonos_plan.c -o /tmp/p && /tmp/p
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "sonos_plan.h"

static void member(sx_group_t *g, const char *uuid, const char *ip)
{
    sx_member_t *m = &g->members[g->member_count++];
    strcpy(m->uuid, uuid);
    strcpy(m->ip, ip);
}

static void is(const sp_plan_t *p, int i, sp_action_t a, const char *ip, const char *uri)
{
    assert(i < p->n);
    assert(p->step[i].action == a);
    assert(!strcmp(p->step[i].ip, ip));
    assert(!strcmp(p->step[i].uri, uri));
}

int main(void)
{
    // Kitchen (runs it) + Office, and the Bar on its own.
    sx_group_t g[2] = {0};
    member(&g[0], "KIT", "1");
    member(&g[0], "OFF", "2");
    strcpy(g[0].coordinator_uuid, "KIT");
    member(&g[1], "BAR", "3");
    strcpy(g[1].coordinator_uuid, "BAR");
    static sp_plan_t p;

    sp_plan_toggle(g, 2, 0, "KIT", "BAR", &p);  // add
    assert(p.n == 1 && !p.follow[0]);
    is(&p, 0, SP_JOIN, "3", "x-rincon:KIT");

    sp_plan_toggle(g, 2, 0, "KIT", "OFF", &p);  // remove a member
    assert(p.n == 1 && !p.follow[0]);
    is(&p, 0, SP_LEAVE, "2", "");

    sp_plan_toggle(g, 2, 0, "KIT", "KIT", &p);  // remove the one running it
    assert(p.n == 1 && !strcmp(p.follow, "OFF"));
    is(&p, 0, SP_DELEGATE, "1", "OFF");
    assert(!p.step[0].rejoin);

    sp_plan_toggle(g, 2, 1, "BAR", "BAR", &p);  // last speaker stays
    assert(p.n == 0);

    sp_plan_all(g, 2, 0, &p);
    assert(p.n == 1);
    is(&p, 0, SP_JOIN, "3", "x-rincon:KIT");

    sp_plan_only(g, 2, 0, "KIT", &p);
    assert(p.n == 1 && !strcmp(p.follow, "KIT"));
    is(&p, 0, SP_LEAVE, "2", "");

    sp_plan_only(g, 2, 0, "OFF", &p);  // the music goes with it
    assert(p.n == 2);
    is(&p, 0, SP_DELEGATE, "1", "OFF");
    assert(p.step[0].rejoin);
    is(&p, 1, SP_LEAVE, "1", "");

    sp_plan_only(g, 2, 0, "BAR", &p);  // from outside the group
    assert(p.n == 4 && !strcmp(p.follow, "BAR"));
    is(&p, 0, SP_JOIN, "3", "x-rincon:KIT");
    is(&p, 1, SP_DELEGATE, "1", "BAR");
    is(&p, 2, SP_LEAVE, "1", "");
    is(&p, 3, SP_LEAVE, "2", "");

    sp_plan_input(g, 2, 0, SP_IN_MUSIC, "", &p);
    is(&p, 0, SP_SOURCE, "1", "x-rincon-queue:KIT#0");

    sp_plan_input(g, 2, 0, SP_IN_LINE_IN, "BAR", &p);  // another room's socket
    assert(p.n == 1);
    is(&p, 0, SP_SOURCE, "1", "x-rincon-stream:BAR");

    sp_plan_input(g, 2, 1, SP_IN_TV, "BAR", &p);
    assert(p.n == 1);
    is(&p, 0, SP_SOURCE, "3", "x-sonos-htastream:BAR:spdif");

    sp_plan_input(g, 2, 0, SP_IN_TV, "BAR", &p);  // not in the group: nothing
    assert(p.n == 0);

    sp_plan_input(g, 2, 0, SP_IN_TV, "OFF", &p);  // soundbar that isn't running the group
    assert(p.n == 2);
    is(&p, 0, SP_DELEGATE, "1", "OFF");
    assert(p.step[0].rejoin);
    is(&p, 1, SP_SOURCE, "2", "x-sonos-htastream:OFF:spdif");

    printf("all sonos_plan tests passed\n");
    return 0;
}
