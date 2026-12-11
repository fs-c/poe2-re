#pragma once

// One look at the game as docs/game/ describes it: the chains from the
// globals to the world, the local player, its components, the entities, the
// camera, the terrain, the UI and the inventories, each written as a
// "capture" event with what it read and whether that matched the docs. For
// confirming the docs live (their "to confirm live" lists); it reads only.

namespace poe2::game {

// Writes the events; the number of checks that failed. -1 when the game is
// not the build the offsets are of (nothing is read then).
int capture();

}  // namespace poe2::game
