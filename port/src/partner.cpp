#include "common.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <memory>
#include <numbers>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "actionchara.hpp"
#include "colprim.hpp"
#include "dng_main.hpp"
#include "gamedata.hpp"
#include "gameutil.hpp"
#include "log/log.hpp"
#include "maintex.hpp"
#include "map.hpp"
#include "mg_texture.hpp"
#include "mglib.hpp"
#include "monster.hpp"
#include "online_visitor.hpp"
#include "partner.hpp"
#include "platform/paths.hpp"
#include "scene.hpp"
#include "userdata.hpp"

namespace partner {
namespace {

// Lengths are the game's units, speeds units a step of the dungeon (30 a second); a character runs 6 and is about 18 tall.
constexpr float kRun = 6.0f, kWalk = 2.6f;
constexpr float kNear = 34.0f;   // this close to the player they stand
constexpr float kFar = 60.0f;    // and from here they run
constexpr float kLost = 320.0f;  // further off they come out beside the player again: there is no path round walls
constexpr float kSight = 150.0f; // what they go for by themselves
constexpr float kLeash = 260.0f; // never this far from the player for a fight
constexpr float kReach = 15.0f;  // from their skin to the monster's, to strike
constexpr float kShare = 0.35f;  // of what the player's own blow would do
constexpr float kRadius = 13.0f; // of a blow
constexpr int   kStuck = 45;     // steps without getting on
// Being there costs a little and every blow more: a hundred is about forty seconds of fighting, or a minute and a half of walking along.
constexpr float kStay = 1.1f / 30.0f, kBlowCost = 3.0f;

constexpr const char *kStand = "\x97\xA7\x82\xBF";
constexpr const char *kReady = "\x83o\x83g\x83\x8B\x97\xA7\x82\xBF";
constexpr const char *kWalking = "\x95\xE0\x82\xAB";
constexpr const char *kRunning = "\x91\x96\x82\xE8";

struct Blow {
    const char *motion;
    float       from, to, next; // when it strikes, and when the next may follow, as parts of the motion
    float       power;
};

// The five of each: names and times from the game's own scripts (dungeon/act_script/monica_early.luau and max_early.luau).
constexpr std::array<Blow, 5> kMonica = {
    {{"5\x8C\x95"
      "1",
      0.36f, 0.478f, 0.56f, 1.0f},
     {"5\x8C\x95"
      "2",
      0.265f, 0.371f, 0.53f, 1.1f},
     {"5\x8C\x95"
      "3",
      0.27f, 0.45f, 0.57f, 1.1f},
     {"5\x8C\x95"
      "4",
      0.397f, 0.503f, 0.61f, 1.15f},
     {"5\x8C\x95"
      "5",
      0.337f, 0.544f, 0.95f, 1.2f}}
};
constexpr std::array<Blow, 5> kMax = {
    {{"5\x98\x41\x91\xB1\x8D\x55\x8C\x82"
      "1",
      0.37f, 0.48f, 0.6f, 1.0f},
     {"5\x98\x41\x91\xB1\x8D\x55\x8C\x82"
      "2",
      0.40f, 0.50f, 0.6f, 1.1f},
     {"5\x98\x41\x91\xB1\x8D\x55\x8C\x82"
      "3",
      0.375f, 0.47f, 0.6f, 1.1f},
     {"5\x98\x41\x91\xB1\x8D\x55\x8C\x82"
      "4",
      0.33f, 0.443f, 0.6f, 1.15f},
     {"5\x98\x41\x91\xB1\x8D\x55\x8C\x82"
      "5",
      0.30f, 0.40f, 0.95f, 1.2f}}
};

struct Partner {
    std::unique_ptr<online::Visitor> body;
    float                            position[4] = {};
    float                            fall = 0.0f;
    float                            turn = 0.0f;
    bool                             placed = false;
    int                              target = -1; // of the active monsters
    int                              blow = -1;   // of the combo, while striking
    bool                             struck = false;
    int                              rest = 0; // steps before the next combo
    int                              stuck = 0;
    MoveCheckInfo                    check{};
};

Partner          &g_partner = *new Partner; // never destroyed: as the app exits, the memory it draws from may already be gone
std::vector<Card> g_cards;
bool              g_read = false;  // the file has been
int               g_called = -1;   // whose card is here, or to come
int               g_floor = -1;    // the stage and floor they are on
bool              g_asked = false; // the test file was looked for on this floor

std::filesystem::path File() { return PathsSaveRoot() / ".." / "partners.txt"; }

// A line each: character, armband, head, feet, clothes, whether the name is their own, and the name.
void Read() {
    if (std::exchange(g_read, true)) {
        return;
    }
    std::ifstream in(File());
    for (std::string line; g_cards.size() < kKept && std::getline(in, line);) {
        std::istringstream words(line);
        online::Person     who;
        if (words >> who.chara >> who.arm >> who.head >> who.feet >> who.clothes >> who.known && std::getline(words >> std::ws, who.name) && who.name.size() <= 32) {
            g_cards.push_back({who, kFull});
        }
    }
}

void Write() {
    std::ofstream out(File(), std::ios::trunc);
    for (const Card &card : g_cards) {
        const online::Person &who = card.who;
        out << who.chara << ' ' << who.arm << ' ' << who.head << ' ' << who.feet << ' ' << who.clothes << ' ' << who.known << ' ' << who.name << '\n';
    }
}

float Flat(const float a[4], const float b[4]) { return std::hypot(a[0] - b[0], a[2] - b[2]); }

float Turned(float from, float to, float most) {
    const float by = std::remainder(to - from, 2.0f * std::numbers::pi_v<float>);
    return from + std::clamp(by, -most, most);
}

CActiveMonster *Alive(int index) {
    CActiveMonster *monster = index >= 0 && index < MONSTER_ACTIVE_MAX && ActiveMonster != nullptr ? ActiveMonster->GetActiveMonster(index) : nullptr;
    if (monster == nullptr || monster->state != ACTIVE_MONSTER_LIVE || monster->life <= 0 || (monster->attrib & (MONSTER_ATTRIB_NO_DAMAGE | MONSTER_ATTRIB_NO_LOCK_ON)) != 0) {
        return nullptr;
    }
    return monster;
}

// What the player has locked on to; without that the nearest that is near enough, and awake enough to be seen.
int Choose(const CActionChara &player, const float beside[4]) {
    if (player.lock_on != 0 && Alive(player.target_no - DNG_CHARA_SLOT_MONSTER) != nullptr) {
        return player.target_no - DNG_CHARA_SLOT_MONSTER;
    }
    int   found = -1;
    float least = kSight;
    for (int i = 0; i < MONSTER_ACTIVE_MAX; i++) {
        CActiveMonster *monster = Alive(i);
        if (monster == nullptr || monster->target_dist > monster->clip_dist) {
            continue;
        }
        const float away = Flat(monster->position, g_partner.position);
        if (away < least && Flat(monster->position, beside) < kLeash) {
            least = away;
            found = i;
        }
    }
    return found;
}

// A move against the floor and the walls, as CActionChara::RunScript makes the player's. Returns how far it got.
float Go(CScene *scene, float x, float z) {
    CMap *map = scene->GetMap(scene->active_map);
    if (map == nullptr) {
        return 0.0f;
    }
    float(&at)[4] = g_partner.position;
    mgVu0FBOX box{};
    for (int i = 0; i < 3; i++) {
        box.max[i] = at[i] + 40.0f;
        box.min[i] = at[i] - 40.0f;
    }
    box.max[3] = box.min[3] = 1.0f;
    static CCPoly polys[128];
    const int     count = map->GetColPoly(polys, box, 128);
    float         velocity[4] = {x, g_partner.fall, z, 0.0f};
    float         reached[4] = {at[0], at[1], at[2], 1.0f};
    g_partner.check.radius = 7.0f;
    MoveCheck(at, velocity, reached, &g_partner.check, polys, count, 1);
    g_partner.fall = g_partner.check.landed != 0 ? 0.0f : std::max(g_partner.fall - 0.5f, -3.5f);
    const float gone = Flat(at, reached);
    std::copy_n(reached, 3, at);
    return gone;
}

void Beside(const CActionChara &player) {
    const float turn = player.rotation[1] + 2.4f; // behind the right shoulder
    g_partner.position[0] = player.position[0] + (20.0f * std::sin(turn));
    g_partner.position[1] = player.position[1] + 4.0f;
    g_partner.position[2] = player.position[2] + (20.0f * std::cos(turn));
    g_partner.position[3] = 1.0f;
    g_partner.turn = player.rotation[1];
    g_partner.fall = 0.0f;
    g_partner.stuck = 0;
    g_partner.blow = -1;
    g_partner.target = -1;
    g_partner.placed = true;
}

// Their blow is no row of the game's table: it hurts monsters only, wears nobody's weapon, and what it fells gives its experience to
// the player's own first weapon, as if they had done it.
DAMAGE_PARAM &Row() {
    static DAMAGE_PARAM row = [] {
        DAMAGE_PARAM made{};
        made.shape = DAMAGE_SHAPE_POINT;
        made.target = DAMAGE_TARGET_MONSTER;
        made.kind = DAMAGE_KIND_MONSTER;
        made.stagger = 1;
        made.critical_rate = 50;
        made.source_type = DAMAGE_SOURCE_MAIN_WEAPON;
        made.stun_time = 10;
        made.hit_count = 1;
        return made;
    }();
    return row;
}

void Strike(float power) {
    CBattleCharaInfo *player = GetBattleCharaInfo();
    CColPrim         *prim = player != nullptr ? ColPrimMan.GetPrim() : nullptr;
    if (prim == nullptr) {
        return;
    }
    char any[] = "\x83\x82\x83\x93\x83X\x83^\x81[\x8C\x95"; // a monster's sword, only to start from
    if (!prim->SetDamage(any, 0)) {
        return;
    }
    prim->param = &Row();
    prim->target = DAMAGE_TARGET_MONSTER;
    prim->damage = std::max(1, static_cast<int>(static_cast<float>(player->weapon_param[0].status[WEAPON_STAT_ATTACK]) * kShare * power));
    std::ranges::fill(prim->element, static_cast<short>(0));
    prim->status = 0;
    prim->attacker = player->chr_no;
    prim->life = 3;
    float at[4] = {g_partner.position[0] + (kReach * std::sin(g_partner.turn)), g_partner.position[1] + 10.0f, g_partner.position[2] + (kReach * std::cos(g_partner.turn)), 1.0f};
    prim->SetCoord(at, kRadius);
}

// Test aid: a file partner-test in the run directory, max or monica, has one come along who was never met.
void Ask() {
    if (std::exchange(g_asked, true)) {
        return;
    }
    std::ifstream in(PathsSaveRoot() / ".." / "partner-test");
    std::string   who;
    if (in >> who) {
        Read();
        g_cards.assign(1, {
                              {.name = "TESTER", .chara = who == "max" ? USER_CHARA_MAX : USER_CHARA_MONICA},
                              kFull
        });
        Call(0);
    }
}

// Whoever is called comes, and whoever is not goes, fading. Whether somebody is there to be moved.
bool Attend() {
    if (g_called < 0) {
        if (g_partner.body) {
            g_partner.body->Go();
            if (g_partner.body->Gone()) {
                g_partner = {};
            }
        }
        return g_partner.body != nullptr;
    }
    if (g_partner.body && g_partner.body->Going()) {
        g_partner = {}; // the one before
    }
    if (!g_partner.body) {
        const online::Person &who = g_cards[static_cast<std::size_t>(g_called)].who;
        online::Look          look{.chara = who.chara, .arm = who.arm, .head = who.head, .feet = who.feet, .clothes = who.clothes};
        if (look.chara == online::kFlotsam) {
            look = {.chara = USER_CHARA_MAX}; // until he has his dynamite here
        }
        g_partner.body = std::make_unique<online::Visitor>(0, true);
        g_partner.body->SetLook(look);
    }
    if (g_partner.body->WantsLoad() && !g_partner.body->Load()) {
        g_partner = {};
        g_called = -1;
        return false;
    }
    return g_partner.body->Loaded();
}

// Rested on every new floor.
void Floor() {
    CSaveDataDungeon *dungeon = DngSaveDataDungeon;
    const int         floor = dungeon != nullptr ? (dungeon->stage_id * 1000) + dungeon->floor_id[dungeon->stage_id] : -1;
    if (std::exchange(g_floor, floor) != floor) {
        for (Card &card : g_cards) {
            card.energy = kFull;
        }
        g_partner.placed = false;
    }
}

} // namespace

const std::vector<Card> &Cards() {
    Read();
    return g_cards;
}

bool Keep(const online::Person &who) {
    Read();
    if (g_cards.size() >= kKept || std::ranges::any_of(g_cards, [&](const Card &card) { return card.who.name == who.name; })) {
        return false;
    }
    g_cards.push_back({who, kFull});
    Write();
    return true;
}

void Drop(std::size_t card) {
    if (card < g_cards.size()) {
        g_called = g_called == static_cast<int>(card) ? -1 : g_called > static_cast<int>(card) ? g_called - 1
                                                                                               : g_called;
        g_cards.erase(g_cards.begin() + static_cast<std::ptrdiff_t>(card));
        Write();
    }
}

void Call(std::size_t card) {
    if (card < g_cards.size() && g_cards[card].energy > 0.0f && g_called != static_cast<int>(card)) {
        if (g_partner.body) {
            g_partner.body->Go(); // another one: this one's place is taken at the next step
        }
        g_called = static_cast<int>(card);
    }
}

void SendBack() { g_called = -1; }

int Called() { return g_called; }

void DungeonStarts() {
    g_partner = {};
    g_called = -1;
    g_floor = -1;
    g_asked = false;
}

void Rest() {
    if (g_partner.body) {
        g_partner.body->Hide();
    }
    g_partner.placed = false; // beside the player again, wherever that is then
}

bool Hit(const CColPrim *prim) { return prim != nullptr && prim->param == &Row(); }

void Step(CScene *scene) {
    Ask();
    Floor();
    auto *player = static_cast<CActionChara *>(scene->GetCharacter(0));
    if (player == nullptr || !Attend()) {
        return;
    }
    if (g_called >= 0) {
        float &energy = g_cards[static_cast<std::size_t>(g_called)].energy;
        energy -= kStay;
        if (energy <= 0.0f) {
            energy = 0.0f;
            g_called = -1;
        }
    }
    if (!g_partner.placed || Flat(g_partner.position, player->position) > kLost || std::fabs(g_partner.position[1] - player->position[1]) > 120.0f) {
        Beside(*player);
    }
    CActionChara &body = *g_partner.body->Body();
    const auto   &blows = body.chara_type == ACTION_CHARA_MONICA ? kMonica : kMax;
    const char   *motion = kStand;
    float         ahead = 0.0f, toward = g_partner.turn;
    int           flags = 0;

    if (g_partner.blow < 0) {
        g_partner.target = Choose(*player, player->position);
    }
    CActiveMonster *monster = Alive(g_partner.target);
    g_partner.rest = std::max(0, g_partner.rest - 1);

    if (g_partner.blow >= 0) {
        const Blow &blow = blows[static_cast<std::size_t>(g_partner.blow)];
        const float part = body.CCharacter2::GetNowFrameWait();
        motion = blow.motion;
        if (monster != nullptr) {
            toward = std::atan2(monster->position[0] - g_partner.position[0], monster->position[2] - g_partner.position[2]);
        }
        if (part >= blow.from && !g_partner.struck) {
            g_partner.struck = true;
            Strike(blow.power);
            if (g_called >= 0) {
                g_cards[static_cast<std::size_t>(g_called)].energy -= kBlowCost;
            }
            ahead = 3.0f;
        }
        if (part >= blow.next || (g_partner.struck && body.CCharacter2::CheckMotionEnd() != 0)) {
            const bool on = monster != nullptr && g_partner.blow + 1 < static_cast<int>(blows.size()) &&
                            Flat(monster->position, g_partner.position) < kReach + monster->GetBodyWidth() + 14.0f;
            g_partner.struck = false;
            if (on) {
                g_partner.blow++;
                motion = blows[static_cast<std::size_t>(g_partner.blow)].motion;
                flags = CHARA_MOTION_RESTART;
            } else {
                g_partner.blow = -1;
                g_partner.rest = 14;
            }
        }
    } else if (monster != nullptr) {
        toward = std::atan2(monster->position[0] - g_partner.position[0], monster->position[2] - g_partner.position[2]);
        if (Flat(monster->position, g_partner.position) > kReach + monster->GetBodyWidth()) {
            ahead = kRun;
            motion = kRunning;
        } else {
            motion = kReady;
            if (g_partner.rest == 0) {
                g_partner.blow = 0;
                g_partner.struck = false;
                motion = blows[0].motion;
                flags = CHARA_MOTION_RESTART;
            }
        }
    } else {
        const float away = Flat(g_partner.position, player->position);
        if (away > kNear) {
            toward = std::atan2(player->position[0] - g_partner.position[0], player->position[2] - g_partner.position[2]);
            ahead = away > kFar ? kRun : kWalk;
            motion = away > kFar ? kRunning : kWalking;
        }
    }
    g_partner.turn = Turned(g_partner.turn, toward, 0.28f);
    const float gone = Go(scene, ahead * std::sin(g_partner.turn), ahead * std::cos(g_partner.turn));
    // Round a corner they cannot find: soon beside the player again.
    g_partner.stuck = ahead >= kWalk && gone < ahead * 0.3f ? g_partner.stuck + 1 : 0;
    if (g_partner.stuck > kStuck) {
        Beside(*player);
    }
    g_partner.body->Animate(scene, g_partner.position, g_partner.turn, motion, flags);
}

void DrawShadow() {
    if (g_partner.body) {
        g_partner.body->DrawShadow();
    }
}

void Draw(CScene *scene) {
    if (g_partner.body) {
        g_partner.body->Draw(scene, true);
    }
}

} // namespace partner
