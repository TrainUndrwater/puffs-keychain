// A talk through a Wi-Fi drop (talk_hold_logic.h): watches the link several times a second while a talk is up, holds the talk
// when it goes, has sync.c look for a better access point, and logs each hold.
#pragma once
#include <stdbool.h>
#include "talk_hold_logic.h"

void talk_link_begin(bool practice);   // the live task (practice: callsim, no sound to wait for: Wi-Fi back is back)
void talk_link_end(void);              // hung up or over
bool talk_link_holding(void);          // in a hold: nothing ends the talk but the person, or its time
bool talk_link_over(void);             // the hold ran out and nothing has come back
bool talk_link_fresh(void);            // a hold ended moments ago: words kept are still on their way
void talk_link_practice_dead(void);     // callsim: from here nothing comes in, Wi-Fi or not, till a new link is "up"
relink_t talk_link_again(bool down);   // is a new link due inside this talk? down: the old one said it is gone
void talk_link_again_begin(void);      // the live task closes the old one now: once a talk, and the hold lasts its whole 10 s
void talk_link_again_up(void);         // the new one is up: its sound ends the hold
bool talk_link_keep(void);             // what you say is kept, not sent (live_rtc.c, every packet)
