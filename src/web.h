#pragma once

// Between the game and the page around it (src/web/page.js), only in the browser build.

#include <glm/vec2.hpp>

struct World;

// The last thing that main() does. Compiles all shaders, then `frame` is called for each picture of the page, or scripts have control.
void web_begin(World& world, void (*frame)(World&));

// how many frames of sound SDL_HINT_AUDIO_DEVICE_SAMPLE_FRAMES has to ask for
int web_audio_frames();

// Settings::fullscreen is false again if the browser refuses it, or the user leaves it
void web_fullscreen(bool is_wanted);
bool web_has_fullscreen();

// what the user has chosen, `is_full` if nothing. Phones leave full screen whenever one leaves the page
bool web_wants_fullscreen(bool is_full);

// how big the page is if the first pointer of this device is a finger, otherwise 0
glm::ivec2 web_phone_pixels();
