// The AYN Thor lower screen: the panel the game draws for the second display (docs/ANDROID_THOR.md).
#pragma once

#include "gfx/gfx.hpp"

namespace thor {

// The second display came up or went away (any thread).
void SetPanelActive(bool active);

// The lower screen's size in pixels, and how much of the top screen's width it spans, 0 to 1, measured by eye (0: not
// known). Before SetPanelActive; any thread.
void SetPanelShape(int width, int height, float share);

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

// For the PC's preview (second_screen_preview.cpp), which puts the lower screen together as the renderer does on Android:
// the panel, how much of its height covers the picture from the foot up, and the picture's share of the top's width.
gfx::TextureHandle PanelTexture();
float              PanelShare();
float              PanelViewWidth();
float              PanelViewHidden(); // the share of the rows below the top picture that lies behind the hinge

} // namespace thor
