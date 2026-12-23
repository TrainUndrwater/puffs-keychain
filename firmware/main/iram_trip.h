#pragma once
// Internal RAM's low point, explained in the use log (iram_trip.c)
void iram_trip_poll(void);     // any task: under IRAM_TRIP_KB, once a boot, what was running and every task's stack left
void iram_stacks_poll(void);   // main loop: once an hour, the internal stacks' least left (first after 10 minutes)
