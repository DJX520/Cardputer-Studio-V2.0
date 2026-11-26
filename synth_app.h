// synth_app.h — performance synth app (note mapping, chords, arp, looper, tilt,
// slots, UI). Drives Synth (the audio engine) from the keyboard + IMU.
#pragma once

void synthAppBegin(int page=0);   // enter synth mode (configure Synth from settings)
void synthAppLoop();    // one frame; called from the main loop
void synthAppStop();    // leave synth mode (release all notes)

bool synthAppBack(); // true if a subpage consumed Back
