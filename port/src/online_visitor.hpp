#pragma once

#include <array>
#include <cstdint>
#include <deque>
#include <memory>
#include <string>

#include "charasetup.hpp"
#include "mg_memory.hpp"

class CActionChara;
class COutLineDraw;
class CScene;

namespace online {

inline constexpr int kVisitors = 7;           // everyone else in a plaza of eight
inline constexpr int kBodies = kVisitors + 1; // and the player's own Ridepod

// Each visitor's pictures have a texture block of their own, beyond the 221 blocks and 350 textures of retail's town table.
inline constexpr int kVisitorTextureBlock = 221;
inline constexpr int kVisitorTextures = 24 * kBodies;

// Who someone is and what a town shows them wearing.
inline constexpr int kFlotsam = 2; // a look's third character: Flotsam as he runs from Rainbow Falls, sooty and in his shorts

struct Look {
    int  chara = 0;                                // USER_CHARA_MAX, USER_CHARA_MONICA or kFlotsam, who wears no items
    int  arm = 0, head = 0, feet = 0, clothes = 0; // item numbers
    int  robo[4] = {};                             // the Ridepod they are in, by ROBO_PART_SLOT; no legs, no Ridepod
    int  flair = 0;                                // Flair; no part of what is loaded
    int  monster = 0;                              // the badge monster Monica is, over what she wears
    bool Riding() const;
    bool operator==(const Look &) const = default;
};

// The look with every item that this character cannot wear in that place changed for the usual one. What another player
// sends goes through here before any file is opened.
Look Checked(Look look);

// The towns people meet in, as the hub numbers them (server/hub/PROTOCOL.md), by the game's map numbers (map/map.cfg), a
// town's houses with it. 0 anywhere else: the other towns the player builds, the other stations, dungeons, the story's own copies of a town.
inline constexpr int kSindain = 7;
inline constexpr int kChannel = 8; // the way into the first dungeon
inline constexpr int kCircus = 9;  // Palm Brinks on the night the story begins

constexpr int TownOf(int map) {
    switch (map) {
        case 0: // Sindain, its station and the Dwarves' House; 6 is the waiting room
        case 16:
        case 71:
            return kSindain;
        case 22:
            return kChannel;
        case 17:
            return kCircus;
        case 25: // Jurak Mall
            return 2;
        case 26: // Starlight Temple, Lao Chao's Bistro, Star Items, Starlight Weapon Shop
        case 101:
        case 112:
        case 140:
            return 3;
        case 82: // Luna Lab, the Central Lab, Labs 1 to 4
        case 110:
        case 113:
        case 114:
        case 141:
        case 142:
            return 4;
        case 102: // Gundorada Workshop, G-WEAPONS, G-PARTS, G-TOOLS
        case 143:
        case 144:
        case 156:
            return 5;
        default:
            return (map >= 10 && map <= 14) || (map >= 27 && map <= 52) || map == 89 ? 1 : 0; // Palm Brinks
    }
}

// The opening's places are for walking only: no Ridepod there, nor Monica's monster.
constexpr bool RidesIn(int town) { return town != 0 && town != kChannel && town != kCircus; }

// The rooms of the houses the player builds: the same ones in every such town, so they are of the town they were entered from.
constexpr bool BuiltHouse(int map) { return (map >= 67 && map <= 70) || (map >= 116 && map <= 119) || (map >= 132 && map <= 139); }

// Whether a map of those towns is out of doors.
constexpr bool OutOfDoors(int map) { return map == 0 || map == 16 || (map >= 10 && map <= 14) || map == 25 || map == 26 || map == 82 || map == 102; }

// Palm Brinks out of doors is five maps joined in one space, 10 to 14.
constexpr bool SamePlace(int a, int b) { return a == b || (a >= 10 && a <= 14 && b >= 10 && b <= 14); }

// Outdoors there everyone says map 10, whichever part they are in: which one it is, from where its buildings stand.
constexpr int District(int map, float x, float z) {
    if (map != 10) {
        return map;
    }
    if (x > 1000.0f) {
        return z < -1000.0f ? 11 : z > 1900.0f ? 12
                                               : 10; // the station, the square
    }
    if (x < -2800.0f && z > 2000.0f) {
        return 14; // the park
    }
    return x < -2200.0f && z < 50.0f ? 13 : 10; // the residence
}

static_assert(District(10, 0.0f, 0.0f) == 10 && District(10, 1700.0f, -1500.0f) == 11 && District(10, 2100.0f, 2800.0f) == 12);
static_assert(District(10, -3500.0f, -1200.0f) == 13 && District(10, -5500.0f, 3000.0f) == 14 && District(28, 2100.0f, 2800.0f) == 28);

// Where someone is and what they are doing.
struct Move {
    int     map = -1;
    float   position[3] = {};
    float   turn = 0.0f;
    int     motion = 0; // kMotions
    uint8_t flags = 0;
};

// The motions a town uses, by the number they are sent as (server/hub/PROTOCOL.md). Max and Monica share the names.
inline constexpr std::array<const char *, 37> kMotions = {
    "\x97\xA7\x82\xBF",                         // standing
    "\x95\xE0\x82\xAB",                         // walking
    "\x91\x96\x82\xE8",                         // running
    "\x97\x8E\x89\xBA\x92\x86",                 // falling
    "\x92\x85\x92\x6E",                         // landing
    "\x90\x85\x92\x86\x91\x96\x82\xE8",         // running in water
    "\x82\xCC\x82\xDA\x82\xE9",                 // onto a ladder from below
    "\x8D\x7E\x82\xE8\x82\xE9",                 // and from above
    "\x82\xCC\x82\xDA\x82\xE8\x92\xE2\x8E\x7E", // still, going up
    "\x8D\x7E\x82\xE8\x92\xE2\x8E\x7E",         // still, going down
    "\x82\xCC\x82\xDA\x82\xE8L",                // a step up
    "\x8D\x7E\x82\xE8L",                        // a step down
    "\x82\xCC\x82\xDA\x82\xE8\x8A\xAE\x97\xB9", // off at the top
    "\x8D\x7E\x82\xE8\x8A\xAE\x97\xB9",         // off at the bottom
    "\x89\xEF\x98\x62",                         // talking
    "\x82\xBE\x82\xDF\x82\xBE\x82\xDF",         // shaking the head
    // Fishing, which Max has from a file of its own (kFishing and on).
    "\x82\xC2\x82\xE8\x8A\xC6\x8E\x9D\x82\xBF\x97\xA7\x82\xBF",         // with the rod: standing
    "\x82\xC2\x82\xE8\x8A\xC6\x8E\x9D\x82\xBF\x95\xE0\x82\xAB",         // walking
    "\x82\xC2\x82\xE8\x8A\xC6\x8E\x9D\x82\xBF\x91\x96\x82\xE8",         // running
    "\x65\x78\x82\xC2\x82\xE8\x8A\xC6\x8E\x9D\x82\xBF\x97\xA7\x82\xBF", // the same three, after a cast
    "\x65\x78\x82\xC2\x82\xE8\x8A\xC6\x8E\x9D\x82\xBF\x95\xE0\x82\xAB",
    "\x65\x78\x82\xC2\x82\xE8\x8A\xC6\x8E\x9D\x82\xBF\x91\x96\x82\xE8",
    "\x8A\xC6\x93\x8A\x82\xB0",                                             // casting
    "\x8A\xC6\x82\xBD\x82\xE7\x82\xB5\x97\xA7\x82\xBF",                     // waiting for a bite
    "\x82\xB5\x82\xE1\x82\xAD\x82\xE8\x8F\xE3",                             // a tug at the line: up
    "\x82\xB5\x82\xE1\x82\xAD\x82\xE8\x8D\xB6",                             // left
    "\x82\xB5\x82\xE1\x82\xAD\x82\xE8\x89\x45",                             // right
    "\x83\x71\x83\x62\x83\x67\x8E\x9E\x97\xA7\x82\xBF",                     // a bite: standing
    "\x83\x71\x83\x62\x83\x67\x8E\x9E\x8A\xC6\x8F\xE3",                     // the rod up
    "\x83\x71\x83\x62\x83\x67\x8E\x9E\x8A\xC6\x8D\xB6",                     // left
    "\x83\x71\x83\x62\x83\x67\x8E\x9E\x8A\xC6\x89\x45",                     // right
    "\x92\xDE\x82\xE8\x8F\xE3\x82\xB0",                                     // landing it
    "\x92\xDE\x82\xE8\x8F\xE3\x82\xB0\x8A\xEC\x82\xD1",                     // a catch
    "\x92\xDE\x82\xE8\x8F\xE3\x82\xB0\x8A\xEC\x82\xD1\x4C",                 // and on
    "\x92\xDE\x82\xEA\x82\xC8\x82\xA2",                                     // no catch
    "\x92\xDE\x82\xEA\x82\xC8\x82\xA2\x82\xAA\x82\xC1\x82\xA9\x82\xE8",     // how sad
    "\x92\xDE\x82\xEA\x82\xC8\x82\xA2\x82\xAA\x82\xC1\x82\xA9\x82\xE8\x4C", // and on
};

inline constexpr int kFishing = 16;

// Another player's character in a town. It is not in the scene's slots, which feed photos, talking and events.
// How far over the feet a name stands: just clear of the hat.
constexpr float HeadHeight(bool riding) { return riding ? 60.0f : 31.0f; }

class Visitor {
public:
    // battle: with a weapon and the motions of a dungeon, moved by Animate instead of what is heard (partner.cpp).
    explicit Visitor(int slot, bool battle = false);
    ~Visitor();
    Visitor(const Visitor &) = delete;
    Visitor &operator=(const Visitor &) = delete;

    void SetLook(const Look &look, bool ghost = false);
    void Hear(const Move &move, double now);
    void Unload();

    bool WantsLoad() const { return !loaded_ && !gave_up_; }

    bool Load();

    bool Loaded() const { return loaded_; }

    // Someone who was here before: grey and see-through.
    bool Ghost() const { return ghost_; }

    void Step(CScene *scene, double now);
    // Puts the character straight where someone is: the player's own Ridepod, which nothing delays.
    void Place(CScene *scene, const Move &move);

    // For someone who is moved here: a motion by its own name, and one step of it. False when the body has gone.
    bool Animate(CScene *scene, const float position[4], float turn, const char *motion, int flags = 0);

    // For the same: Flotsam's stick of dynamite in the air, drawn with him; nullptr when there is none.
    void Throw(const float *at, float spin);

    CActionChara *Body() const { return part_[0].get(); }

    const Look &Wears() const { return look_; }

    void Hide() { shown_ = false; }

    bool Shown() const { return shown_; }

    // Squared, from a point in the world; only while shown.
    float Away(const float from[4]) const;

    // The map or part of the town they were last heard in, shown or not; -1 before that.
    int Map() const { return map_; }

    // Just over the head, in the world.
    void Top(float out[4]) const;

    std::string name;
    bool        known = false; // a name of their own, which the server gives only for its key
    int         flair = 0;
    int         emote = -1; // kEmotes, until emote_until
    double      emote_until = 0.0;

    // The player's own Ridepod or monster is heard: its sounds go to the port a dungeon has them on, which a town leaves empty.
    void LoadSounds();
    void DropSounds();

    void DrawShadow();

    // They have left: they fade where they stand. Gone once that is done.
    void Go() { going_ = true; }

    // Loading stops the game for a moment, so whoever comes takes over the body of someone gone who looked the same.
    bool Fits(const Look &look, bool ghost) const { return loaded_ && ghost_ == ghost && look_ == Checked(look); }

    void Come() {
        going_ = shown_ = false;
        heard_.clear();
        map_ = -1;
        emote = -1;
    }

    bool Going() const { return going_; }

    bool Gone() const { return going_ && (!shown_ || seen_ <= 0.0f); }

    // lined: with the game's dark line round them.
    void Draw(CScene *scene, bool lined);

private:
    struct Heard {
        double at;
        Move   move;
    };

    int                                          slot_;
    Look                                         look_;
    bool                                         battle_ = false;
    bool                                         ghost_ = false;
    bool                                         heard_too_ = false; // LoadSounds was done
    bool                                         loaded_ = false;
    bool                                         gave_up_ = false; // this look does not load
    bool                                         shown_ = false;
    bool                                         going_ = false;
    float                                        seen_ = 0.0f; // how far they have faded in, to 1
    int                                          motion_ = -1;
    int                                          map_ = -1;
    std::deque<Heard>                            heard_;
    mgCMemory                                    memory_;
    std::array<mgCMemory, CHARA_MEM_STACK_NUM>   stacks_;
    mgCMemory                                    fishing_memory_;
    int                                          fishing_ = 0;        // 1 loaded, -1 does not load
    CActionChara                                *rod_ = nullptr;      // one of part_
    CActionChara                                *dynamite_ = nullptr; // another, on nobody
    bool                                         thrown_ = false;
    std::array<std::unique_ptr<CActionChara>, 7> part_; // the body and what it wears; or the Ridepod's legs and all on them

    bool Live() const;
    bool LoadPerson();
    bool LoadFlotsam();
    bool LoadMonster();
    bool LoadFishing();
    bool LoadRidepod();
    void Play(int motion, int flags);
};

} // namespace online
