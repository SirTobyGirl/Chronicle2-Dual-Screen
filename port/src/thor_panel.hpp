// The AYN Thor lower screen: the panel the game draws for the second display (docs/ANDROID_THOR.md).
#pragma once

namespace thor {

// The second display came up or went away (any thread).
void SetPanelActive(bool active);

// Android MotionEvent from the lower screen (any thread): action 0 down, 1 up, 2 move, 3 cancel; x, y in the view's pixels.
void PanelTouch(int action, float x, float y, int view_width, int view_height);

// The panel's per-tick work: turns queued touches into game actions. At the game tick's one safe point, before the
// gameplay update and outside any draw pass (CLAUDE.md, "Live Game-State Safety Rules").
void ProcessTick();

// The Settings tab's changes (config, button art), once a frame from the host pump outside any recording: they must
// apply in towns and menus too, where ProcessTick does not run.
void ProcessSettings();

// Draws the lower-screen panel into its own render target and hands it to the second display. Inside a recording,
// each presented tick; a no-op when there is no second display.
void DrawPanel();

} // namespace thor
