#ifndef COMMON_H
#define COMMON_H
#include "ocgapi_constants.h"

#define OLD_REPLAY_MODE          231
// Team play: sent to a duelist whose open prompt was already answered by their teammate
#define MSG_TEAM_PROMPT_TAKEN    232
// Team play: tells a duelist their index (0/1) within their team, which decides whose hand cards are theirs
#define MSG_TEAM_INFO            233
#define MSG_TEAM_ACTOR           234 // team play: { MSG_TEAM_ACTOR, core team, duelist } whose answer was accepted
#define MSG_TEAM_PROMPT_WAIT     235 // team play: { msg, duelist } a prompt went to that teammate only; wait for them
#define MSG_TEAM_TAKEOVER        236 // team play: { msg } the teammate did not answer in time; this prompt is now yours too
#define MSG_TEAM_UNDO            237 // team play: { msg, kind, core team, duelist } undo request flow, see TEAM_UNDO_*
#define TEAM_UNDO_ASK      0 // to the opposing team: accept or reject the undo
#define TEAM_UNDO_WAITING  1 // to the requesting team: waiting for the opponents
#define TEAM_UNDO_REJECTED 2 // to everyone
#define TEAM_UNDO_ACCEPTED 3 // to everyone, before the duel is rewound
#define TEAM_UNDO_RESET    4 // to everyone: clear the field; the rewound duel follows as a catch-up
#define TEAM_UNDO_NOTHING  5 // to the requester: nothing to undo this turn
#define TEAM_UNDO_DONE     6 // to everyone, after the rewind: who took back an action

#endif //COMMON_H
