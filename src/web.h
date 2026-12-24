#pragma once

// Between the game and the page around it (src/web/page.js), only in the browser build.

struct World;

// The game is ready, the page may call it from now on. It doesn't end when main() returns.
void web_begin(World& world);
