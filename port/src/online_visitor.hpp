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

inline constexpr int kVisitors = 7; // everyone else in a plaza of eight

// Each visitor's pictures have a texture block of their own, beyond the 221 blocks and 350 textures of retail's town table.
inline constexpr int kVisitorTextureBlock = 221;
inline constexpr int kVisitorTextures = 24 * kVisitors;

// Who someone is and what a town shows them wearing.
struct Look {
    int  chara = 0;                                // USER_CHARA_MAX or USER_CHARA_MONICA
    int  arm = 0, head = 0, feet = 0, clothes = 0; // item numbers
    bool operator==(const Look &) const = default;
};

// The look with every item that this character cannot wear in that place changed for the usual one. What another player
// sends goes through here before any file is opened.
Look Checked(Look look);

// Where someone is and what they are doing.
struct Move {
    int     map = -1;
    float   position[3] = {};
    float   turn = 0.0f;
    int     motion = 0; // kMotions
    uint8_t flags = 0;
};

// The motions a town uses, by the number they are sent as (server/hub/PROTOCOL.md). Max and Monica share the names.
inline constexpr std::array<const char *, 14> kMotions = {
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
};

// Another player's character in a town. It is not in the scene's slots, which feed photos, talking and events.
class Visitor {
public:
    explicit Visitor(int slot);
    ~Visitor();
    Visitor(const Visitor &) = delete;
    Visitor &operator=(const Visitor &) = delete;

    void SetLook(const Look &look);
    void Hear(const Move &move, double now);
    void Unload();

    bool WantsLoad() const { return !loaded_ && !gave_up_; }

    bool Load();
    void Step(CScene *scene, double now);
    void DrawShadow();
    void Draw(CScene *scene);

private:
    struct Heard {
        double at;
        Move   move;
    };

    int                                          slot_;
    Look                                         look_;
    bool                                         loaded_ = false;
    bool                                         gave_up_ = false; // this look does not load
    bool                                         shown_ = false;
    int                                          motion_ = -1;
    std::deque<Heard>                            heard_;
    mgCMemory                                    memory_;
    std::array<mgCMemory, CHARA_MEM_STACK_NUM>   stacks_;
    std::array<std::unique_ptr<CActionChara>, 3> part_; // the body and what it wears

    bool Live() const;
};

} // namespace online
