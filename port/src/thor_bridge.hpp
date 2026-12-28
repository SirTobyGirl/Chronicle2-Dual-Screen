// The AYN Thor lower screen's view of the game. Reads (and, later, queued writes) of the live game state go through
// here, so the panel never touches the decompiled structures directly (CLAUDE.md, "Live Game-State Safety Rules").
#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "thor_mapbake.hpp"

namespace thor {

// What the lower screen's debug HUD shows. Read on the game thread, at the point the panel is drawn.
struct Snapshot {
    bool        valid = false; // false outside a dungeon, where there is no character state to show
    int         loop = 0;      // GetNowLoopNo()
    int         dungeon = -1;
    int         floor = -1;
    int         character = -1; // 0 Max, 1 Monica
    int         hp = 0;
    int         max_hp = 0;
    const char *loop_name = "";

    // The character's three active-item places (the ones retail's status bar shows) and the one retail has selected.
    struct ActiveSlot {
        bool        filled = false;
        int         item_no = 0;
        int         count = 0;
        std::string name;
        int         spectrum_of = 0; // a Spectrumized item (synthsphere): the item it was made from, drawn faded blue
    };

    ActiveSlot active[3];

    // The character's two weapons (Max: wrench and gun; Monica: sword and armlet) with the gauges retail's status bar shows.
    struct Weapon {
        bool        filled = false;
        int         item_no = 0;
        std::string name;
        int         whp = 0, whp_max = 0;
        int         abs = 0, abs_max = 0;
    };

    Weapon weapon[2];
    int    selected = 0;
    // The bag (retail's item board), one entry per place; unfilled places have filled == false.
    std::vector<ActiveSlot> bag;
};

// The little the stick lights need (platform/thor_lights.cpp).
struct Vitals {
    int  form = -1;        // who is being played: 0 Max, 1 Monica, 2 the ridepod, 3 a monster; -1 before a game is loaded
    bool fighting = false; // in a dungeon, where the rest is live
    int  hp = 0, max_hp = 0;
    int  whp[2] = {}, max_whp[2] = {}; // the right hand's weapon, then the left's
};

Vitals ReadVitals();

// The floor map the dungeon has revealed, read from the automap grid (the cells the game's own mini map draws).
struct MapSnapshot {
    enum Kind : uint8_t {
        Empty,
        Corridor,
        Room,
        Door,
        Healing,
        Way // a way in or out of the floor
    };

    struct Cell {
        Kind    kind = Empty;
        uint8_t walls = 0;      // bit 0 west, 1 north, 2 east, 3 south
        bool    seen = false;   // revealed on the mini map
        bool    hidden = false; // the mini map never draws it
    };

    // A symbol the game's mini map would draw: a monster, a treasure box, the geostone or a random circle.
    struct Symbol {
        enum Kind : uint8_t {
            Monster,
            MonsterBlink,
            Treasure,
            Circle,
            Geostone
        };

        Kind  kind = Monster;
        float x = 0, z = 0; // in cells, like the player
    };

    bool                valid = false; // a dungeon with a floor map the player can see
    std::vector<Symbol> symbols;       // only those the mini map would show now
    int                 width = 0;
    int                 height = 0;
    bool                dimmed_unseen = false;      // the floor's items show unexplored rooms (dimmed)
    float               player_x = 0, player_z = 0; // in cells, a cell's centre at its whole number
    float               cell_w = 1, cell_d = 1;     // a cell's size in the game's world units
    std::vector<Cell>   cells;
};

MapSnapshot ReadMap();

// The floor's medal challenges, live: the clear-in-time target, the floor's one condition (a time limit, items only, one
// weapon only, ridepod only, monster form only, or no healing) and how many enemies are left. Valid in a dungeon only.
struct MedalSnapshot {
    bool        valid = false;
    int         enemies = 0;
    bool        has_fast = false; // the floor has a clear-in-time target
    float       fast_target = 0;  // seconds
    float       fast_left = 0;    // seconds; below zero once missed
    bool        fast_have = false;
    bool        has_condition = false;
    std::string condition;      // what it asks, e.g. "NO HEALING"
    bool        broken = false; // the condition has been broken on this floor
    bool        timed = false;  // the condition is a time limit
    float       timed_left = 0; // seconds left, for a time limit
    bool        condition_have = false;
};

MedalSnapshot ReadMedals();

// Called by the mini map's symbol drawer in place of drawing, while ReadMap collects the symbols; true when it took
// the symbol (the drawer then draws nothing).
bool CaptureSymbol(const float *position, int symbol);

// The shape of the map the player is in outside a dungeon (a town), built once per map from the collision triangles the
// game walks on, with the doors and other event points and the player.
struct TownModel {
    struct Tri {
        float   v[9];           // three corners, x y z each (the game's world units; y is up)
        uint8_t shade;          // 0..255, from how much the surface faces up
        bool    wall;           // a steep surface
        bool    tinted = false; // uses rgb instead of the town colours
        bool    water = false;  // a built river's: at its own depth, not behind the pictures
        uint8_t rgb[3] = {};
        float   uv[6] = {};   // when the model is baked: the texture coordinates of each corner (past 1, the picture repeats)
        int     texture = -1; // and the picture, an index into baked->textures
    };

    struct Mark {
        enum Kind : uint8_t {
            Door,
            Ladder,
            Event,
            Monster,
            Treasure,
            Circle,
            Geostone,
            Citizen,
            Ball, // Spheda: the ball
            Pin   // Spheda: the hole's pin
        };

        int         slot = -1; // scene character slot of a citizen
        Kind        kind = Event;
        float       x = 0, y = 0, z = 0;
        std::string target; // where a door leads, when the point names it
    };

    bool                              valid = false;
    std::string                       name;
    float                             min[3] = {}, max[3] = {};
    std::vector<Tri>                  tris;
    std::vector<Mark>                 marks;
    std::vector<std::array<float, 3>> path;     // a line to trace over the map (Spheda: the shot's arc), in the model's units
    std::vector<Mark>                 citizens; // the townspeople, where they are now (refreshed at every call)
    // Once the map's baked model is ready its textured triangles replace the collision ones, drawn from its pictures.
    std::shared_ptr<const mapbake::Baked> baked;
    size_t                                fixed_tris = 0; // the triangles that never move; the rest are the turning pieces'
    // A town the player builds: what stands in it now, and how many of the fixed triangles are the scenery round it.
    std::vector<mapbake::Placement> built;
    size_t                          scenery_tris = 0;
    bool                            building = false; // the player is placing things, not walking
    float                                 player[3] = {};
    float                                 heading = 0; // radians about y
    float                                 pole = 200;  // height of a marker's pole, and length of the player's arrow, in world units
    float                                 arrow = 100;
    float                                 unit = 1; // the model's unit in the game's world units (a dungeon model counts in cells)
};

// The same kind of model for a dungeon floor: its grid extruded into floors and walls (one world unit a cell, cell (i, j)
// covering i..i+1, j..j+1), with the symbols the map shows.
TownModel ModelFromMap(const MapSnapshot &map);

// The same, with the floor's textured model in place of the extruded grid once it is ready (and only where the floor has
// been explored); the grid until then.
TownModel ModelFromFloor(const MapSnapshot &map);

// A Spheda hole being played on the dungeon floor (read-only).
struct SphedaSnapshot {
    bool  active = false;
    float ball[3] = {};
    float pin[3] = {};
    int   par = 0;        // shots left for par
    int   club = 0;       // the club in hand
    bool  bonus = false;  // one of the bonus courses
    int   aim_points = 0; // the game's guide of the shot being aimed (what its own mini map marks): up to five points
    float aim[5][3] = {};
};

SphedaSnapshot ReadSpheda();

// Rebuilds when the map changes; the player is refreshed at every call. Draw-time only (not at ProcessTick).
const TownModel &ReadTown();

// The town's own name for where the player is, for the map page outside a dungeon; empty if there is none.
std::string AreaName();

// The area's name as the game's own menu shows it (for example "Palm Brinks"); empty when the game has none for the map.
std::string AreaTitle();

// The inventions page: the ideas ("netas") a photograph of something in this room can give, and whether the idea book
// already holds each. Empty outside a dungeon or town.
struct Idea {
    enum class State {
        Missing,
        Photo,
        Learned
    };
    int         id = 0;
    std::string name;
    State       state = State::Missing; // Photo: a carried photo shows it but the idea book does not hold it yet
    float       pos[3] = {};            // where the photo point sits in the map
};

struct IdeaList {
    std::vector<Idea> ideas;
    bool              have_player = false;
    float             player[3] = {};
};

IdeaList ReadIdeas();

// Whether an idea or scoop has been photographed: in the idea book, among the carried photos, or marked in the scoop memo.
bool HasPhoto(int photo_no);

// The hour (0 to 24) the current map is lit for, or -1 when there is none.
float MapHour();

// A place an item can sit: a bag cell or one of the active-item slots.
struct Place {
    bool active = false; // true: an active slot (0 to 2); false: a bag cell
    int  index = 0;
};

// The weapons page: the character's weapons (equipped and in the bag), the synthspheres in the bag and what the bag holds
// that Spectrumizing could turn into a synthsphere.
struct WeaponRef {
    bool equipped = false; // true: an equipped weapon (slot 0 right hand, 1 left hand); false: a bag place
    int  index = -1;
};

// One weapon the card's weapon can be built up into (retail's Build Up list). Stat k is attack (0) then the eight attribute
// values (1..8); need is 90% of what the new weapon starts with, as CGameDataUsed::IsBuildUp tests it.
struct BuildOption {
    int                      item_no = 0;
    std::string              name;
    float                    need[9] = {};
    bool                     stats_ok = false;    // every stat reaches its need
    bool                     monsters_ok = false; // the enemies it asks to have been defeated have been
    std::vector<std::string> leads;               // what it can be built up into in turn, one line per branch ("NAME > A, B")
};

struct WeaponCard {
    WeaponRef                ref;
    float                    have[9] = {}; // the weapon's own value for each stat in BuildOption::need
    std::vector<BuildOption> builds;
    int                      item_no = 0;
    std::string              name;
    int                      level = 0;
    int                      whp = 0, whp_max = 0;
    int                      abs = 0, abs_max = 0;
    int                      points_left = 0;  // synthesis points the weapon can still take
    int                      points_total = 0; // not used by retail's display, kept for the gauge: points_left plus those already spent is unknown
    int16_t                  param[10] = {};   // attack, durability, then the eight attribute values
};

struct SphereCard {
    int         bag = -1; // bag place
    int         item_no = 0;
    std::string name;
    int         cost = 0; // synthesis points it uses
    int         count = 1;
    int16_t     param[10] = {};
    bool        newest = false;  // the one Spectrumizing made last
    int         spectrum_of = 0; // the item it was Spectrumized from, when it was
};

struct SpectrumCard {
    int         bag = -1;
    int         item_no = 0;
    std::string name;
    int         count = 0;
    int         limit = 0;       // most that can be Spectrumized at once
    bool        allowed = false; // retail would offer Spectrumize for it, and there is room to do it
};

struct WeaponsSnapshot {
    bool                      valid = false; // in a dungeon with a character
    int                       character = 0;
    std::vector<WeaponCard>   weapons;
    std::vector<SphereCard>   spheres;
    std::vector<SpectrumCard> items;
};

WeaponsSnapshot ReadWeapons();

// What fusing a synthsphere into a weapon would add to its ten parameters (delta), and whether it can be done now:
// false with a reason (not enough synthesis points, not a weapon, ...).
bool PreviewFuse(WeaponRef weapon, int sphere_bag, int16_t delta[10], std::string &reason);

// Fuses one synthsphere into a weapon with retail's own rules (AfterSpectolFusion) and uses the sphere up. ProcessTick only.
bool FuseSphere(WeaponRef weapon, int sphere_bag);

// Builds the weapon up into its option-th Build Up weapon (retail's BuildUpWeaponTrans, without the animation). Checks the
// conditions again first. The weapon's model changes when it is next equipped. ProcessTick only.
bool BuildUpWeapon(WeaponRef weapon, int option);

// Spectrumizes `count` of the bag item into a synthsphere (retail's spectrumise step) in the bag. ProcessTick only.
bool Spectrumize(int bag, int count);

Snapshot ReadSnapshot();

// True when a lower-screen action may change the game now: on the free-roaming floor, with the player in control (not
// an event, menu, pause or fade). Every action below checks it.
bool CanAct();

// Uses the active item in a slot (0 to 2) on the character being played, through retail's own item code, which also
// consumes it. Throwing items need the character's action state and are refused for now. Call only at the game tick's
// hook (ProcessTick), never from drawing. False when refused.
bool UseActiveItem(int slot);

// What the long-press menu of an item offers: the commands retail's item menu would, as far as they can be done from here
// (use, set as the active item, Spectrumize, throw away). Weapon and armour equipping is not offered yet.
struct ItemCommand {
    enum Id : uint8_t {
        Use,
        SetActive,
        RemoveActive,
        Spectrumize,
        Discard
    };

    Id          id = Use;
    std::string label;
    bool        enabled = true;
    int         arg = 0; // Spectrumize: the most that can be done at once
};

std::vector<ItemCommand> ItemCommands(Place place);

// Use the item in a place (a slot or a bag place) on the character; same rules and call point as UseActiveItem.
bool UseItemAt(Place place);

// Puts a bag item into a free (or same-item) active slot, or a slot's item back into the bag. ProcessTick only.
bool SetActiveItem(Place bag);
bool RemoveActiveItem(Place slot);

// Moves the item in one place to another: swaps them, or merges stacks of the same item, with retail's rules (only
// items marked as active items that the character can use go into a slot). Same gate and call point as UseActiveItem.
bool MoveItem(Place from, Place to);

// Whether retail's item menu would offer "throw away" for the item in a place (it can be thrown away, and a weapon is
// not the last of its kind), and the throwing away of the whole stack. Same gate and call point as UseActiveItem.
bool CanDiscard(Place place);

// Max and Monica as the Party tab shows them: health, the two weapons and whether retail would let the player switch to
// them now (it asks the same question as the stick-button quick change: unlocked, alive, not stopped or turned to stone,
// not sealed off on this floor).
struct PartyMember {
    struct Weapon {
        bool        filled = false;
        int         item_no = 0;
        std::string name;
        int         whp = 0, whp_max = 0;
        int         abs = 0, abs_max = 0;
    };

    bool        joined = false;   // has joined the story's party (Monica: from the point she joins; hidden before)
    bool        unlocked = false; // may be changed to now (the game's chara_change flag; floor seals clear it)
    bool        active = false;   // the one being played
    int         hp = 0, max_hp = 0;
    Weapon      weapon[2];
    bool        can_switch = false;
    std::string why_not; // when not: a short reason
    // The second form: Max's ridepod, Monica's monster. in_form: being played as it now.
    bool        in_form = false;
    bool        can_form = false; // the stick button would enter it (or leave it, when in it)
    std::string why_form;
};

struct PartySnapshot {
    bool        valid = false; // in a dungeon
    PartyMember member[2];     // Max, Monica
};

PartySnapshot ReadParty();

// Switches to the other of Max and Monica the way the left stick button does (retail's own ChangeSetUnit check, then the same
// hand-over to the character-change menu the dungeon loop runs). Needs CanAct(); ProcessTick only. False when refused.
bool SwitchCharacter();

// Enters or leaves the ridepod (Max) or the monster form (Monica) the way the right stick button does: the same
// ChangeSetUnit check and hand-over, with DNG_CHANGE_UNIT_RIDE. Same gate and call point as SwitchCharacter.
bool ChangeForm();

// Whether the dungeon is in play (the lower screen shows the panel): a free-roaming floor, no eye view, no pause. Unlike
// CanAct() this stays true while the character is mid-action (attacking, being hit), so the panel does not flicker.
bool InPlay();

// Whether the game is in its dungeon loop at all (the panel's home); elsewhere the lower screen extends the picture.
bool InDungeon();

// The item's help text (what retail's help window shows), as plain text with line breaks; empty when there is none.
std::string ItemHelp(int item_no);
bool        DiscardItem(Place place);

} // namespace thor
