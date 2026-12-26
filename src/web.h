#pragma once

// Between the game and the page around it (src/web/page.js), only in the browser build.

#include <glm/vec2.hpp>
#include <mu/utils.h>

struct World;

// The last thing that main() does. Compiles all shaders, then `frame` is called for each picture of the page, or scripts have control.
void web_begin(World& world, void (*frame)(World&));

// Settings::fullscreen is false again if the browser refuses it, or the user leaves it
void web_fullscreen(bool is_wanted);
bool web_has_fullscreen();

// the browser asks where to, or which one. Then it's in that directory, and shell_file_arrived() hears of it
void web_file_download(mu::StrView path);
void web_file_upload(mu::StrView dir);

// the phone, for a moment. strength: 0..1
void web_vibrate(float strength);

// what the user has chosen, `is_full` if nothing. Phones leave full screen whenever one leaves the page
bool web_wants_fullscreen(bool is_full);

// how big the page is if the first pointer of this device is a finger, otherwise 0
glm::ivec2 web_phone_pixels();
