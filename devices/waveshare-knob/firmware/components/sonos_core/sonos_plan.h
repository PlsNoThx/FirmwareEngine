// What to send to which speaker for grouping and input changes. Pure C, like
// sonos_xml, so it can be tested on a PC against a made-up household.
#pragma once
#include "sonos_xml.h"

typedef enum {
    SP_JOIN,      // SetAVTransportURI x-rincon:<uri>          (join a group)
    SP_LEAVE,     // BecomeCoordinatorOfStandaloneGroup        (leave a group)
    SP_DELEGATE,  // DelegateGroupCoordinationTo <uri>          (hand the group on)
    SP_SOURCE,    // SetAVTransportURI <uri>, then Play         (change input)
} sp_action_t;

typedef struct {
    sp_action_t action;
    char ip[16];      // player the command goes to
    char uri[80];     // SP_JOIN/SP_SOURCE: the URI; SP_DELEGATE: new coordinator UUID
    bool rejoin;      // SP_DELEGATE: whether the old coordinator stays in the group
} sp_step_t;

#define SP_MAX_STEPS 64

typedef struct {
    int n;
    sp_step_t step[SP_MAX_STEPS];
    // The room to follow afterwards, if the one followed now has left the
    // group being edited; "" to keep it.
    char follow[40];
} sp_plan_t;

typedef enum {
    SP_IN_MUSIC,    // back to the queue
    SP_IN_TV,       // uuid = the soundbar, which must be in the group
    SP_IN_LINE_IN,  // uuid = the speaker whose socket to play (any in the house)
} sp_input_t;

// In all of these, sel is the index of the group being controlled and room the
// UUID of the room the user picked.

// Add the speaker to the group, or take it out if it's already in.
void sp_plan_toggle(const sx_group_t *g, int n, int sel, const char *room, const char *uuid, sp_plan_t *out);
// Every speaker in the house joins the group.
void sp_plan_all(const sx_group_t *g, int n, int sel, sp_plan_t *out);
// The speaker on its own: the others leave, and the music stays with it.
void sp_plan_only(const sx_group_t *g, int n, int sel, const char *uuid, sp_plan_t *out);
void sp_plan_input(const sx_group_t *g, int n, int sel, sp_input_t input, const char *uuid, sp_plan_t *out);
