#pragma once

// What the Thor has on its lower screen, for a computer with one: a small menu over the game for the hub's phrases, its groups
// and the partners. T on the keyboard, or L3 and R3 together, opens and closes it; the game goes on behind it, without the pad.
namespace online_menu {

// Once for every poll of the input, after it: takes the pad from the game while the menu is open.
void Poll();

// Where the town and the dungeon draw their names, last of all.
void Draw();

} // namespace online_menu
