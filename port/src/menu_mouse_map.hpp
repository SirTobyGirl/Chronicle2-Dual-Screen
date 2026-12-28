#pragma once

#include <span>
#include <vector>

#include "menu_mouse.hpp"

struct WMAP_AREA_DATA;

// Where the world map's picture lies: it fills the top screen, and the marks, names and cursor follow it.
struct WorldMapPlace {
    float left = 0.0f, top = 0.0f, scale_x = 1.0f, scale_y = 1.0f;

    float X(float x) const { return left + x * scale_x; }
    float Y(float y) const { return top + y * scale_y; }
};

WorldMapPlace WorldMapPlacement();

// One mark per area-table index (area 0 and locked areas stay empty), then the drawn name frame.
std::vector<MenuMouseRect> MenuMouseWorldMapRows(std::span<const WMAP_AREA_DATA> areas, const MenuMouseRect &name,
                                                 const WorldMapPlace &place = {});

bool MenuMouseWorldMap();
