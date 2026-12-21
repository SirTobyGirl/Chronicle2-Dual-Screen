#include "common.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <deque>
#include <fstream>
#include <memory>
#include <numbers>
#include <optional>
#include <span>
#include <string>

#include "actionchara.hpp"
#include "character.hpp"
#include "charasetup.hpp"
#include "dataread.hpp"
#include "gamedata.hpp"
#include "log/log.hpp"
#include "map.hpp"
#include "mg_frame.hpp"
#include "mg_memory.hpp"
#include "mg_texture.hpp"
#include "mglib.hpp"
#include "online_ghost.hpp"
#include "outline.hpp"
#include "platform/arena.hpp"
#include "platform/paths.hpp"
#include "scene.hpp"
#include "scenesnd.hpp"
#include "userdata.hpp"

namespace online {
namespace {

constexpr int   kTicksPerSample = 3;                                                // the town runs 30 ticks a second, so ten samples a second
constexpr int   kDelayTicks = 90;                                                   // how late the ghost plays them: three seconds
constexpr int   kRetryTicks = 60;                                                   // between tries to make the ghost
constexpr float kJump = 200.0f;                                                     // two samples further apart than this are not walked between
constexpr int   kParts = 4;                                                         // the body and what hangs on it: weapons, hat
constexpr int   kArenaQuadwords = (32 << 20) / static_cast<int>(sizeof(u_long128)); // mapped, and only touched as used
const char      kArenaKey = 0;

// What one player has to tell another: small enough to send ten times a second.
struct Sample {
    std::int64_t tick = 0;
    int          map = -1;
    float        position[3] = {};
    float        turn = 0.0f; // rotation about the vertical
    int          set = -1;    // the motion: its set, and its place in the set's list
    int          key = -1;
    char         motion[sizeof(CHRINFO_KEY_SET::name)] = {}; // its name, which Max and Monica share where the numbers may differ
    int          flags = 0;
    float        step = 0.0f; // the motion's speed
};

// Who a visitor is and what they wear: item numbers by CHARA_EQUIP_SLOT.
struct Look {
    int chara = USER_CHARA_MAX;
    int item[5] = {};
};

struct Ghost {
    mgCMemory                                         memory;
    std::array<COutLineDraw, kParts>                  outline;
    std::array<std::unique_ptr<CActionChara>, kParts> part;
    bool                                              made = false;
    std::array<mgCMemory, CHARA_MEM_STACK_NUM>        stacks; // the loader's split of memory
    int                                               texture_block = 0;
    int                                               set = -1;
    int                                               key = -1;
    bool                                              shown = false;
};

std::unique_ptr<Ghost> g_ghost;
std::deque<Sample>     g_samples;
std::int64_t           g_tick = 0;
std::int64_t           g_retry_at = 0;

// The test, from the run directory's online-ghost-test: "copy" of the player, or "max" or "monica", and after those, if
// wanted, five item numbers to wear, by CHARA_EQUIP_SLOT (0: as the save has it). No file, no test.
struct TestOrder {
    std::string kind;
    int         item[5] = {};
};

const TestOrder &Test() {
    static const TestOrder order = [] {
        TestOrder     read;
        std::ifstream in(PathsSaveRoot() / ".." / "online-ghost-test");
        if (in && !(in >> read.kind)) {
            read.kind = "copy";
        }
        for (int &item : read.item) {
            if (!(in >> item)) {
                break;
            }
        }
        return read;
    }();
    return order;
}

bool Enabled() { return !Test().kind.empty(); }

CActionChara *Player(CScene *scene) { return static_cast<CActionChara *>(scene->GetCharacter(scene->player_chara)); }

// The ghost with nothing in it.
Ghost &Fresh() {
    if (!g_ghost) {
        g_ghost = std::make_unique<Ghost>();
        g_ghost->memory.stSetBuffer(reinterpret_cast<u_long128 *>(ArenaBlock(&kArenaKey, static_cast<std::size_t>(kArenaQuadwords) * sizeof(u_long128))),
                                    kArenaQuadwords);
    }
    g_ghost->made = false;
    g_ghost->shown = false;
    for (auto &part : g_ghost->part) {
        part.reset();
    }
    g_ghost->memory.stReset();
    g_ghost->set = g_ghost->key = -1;
    return *g_ghost;
}

// Copies the player's loaded character, with what hangs on it, into memory of the ghost's own. The copy still uses the
// player's motions and pictures, so it goes stale when those are reloaded (another costume, Max to Monica, a new map).
bool Make(CScene *scene) {
    CActionChara *player = Player(scene);
    if (player == nullptr || player->GetFrame() == nullptr || !dc2::character::CloneInputsLive(*player)) {
        return false;
    }
    const auto start = std::chrono::steady_clock::now();
    Ghost     &ghost = Fresh();

    int count = 0;
    for (CActionChara *source = player; source != nullptr && count < kParts; source = source->next) {
        if (source->GetFrame() == nullptr) {
            continue; // a town body leaves its weapons unloaded
        }
        auto copy = std::make_unique<CActionChara>();
        copy->Initialize(nullptr);
        // A part's own top frame can have the name of the frame it hangs from ("hat"), and the copier finds parents by name:
        // it would hang the copy from itself. So the part is let go for the copy.
        mgCFrame *link = count > 0 ? source->GetFrame()->parent : nullptr;
        if (count > 0) {
            source->GetFrame()->DeleteReference();
        }
        const bool copied = source->Copy(*copy, &ghost.memory);
        if (count > 0) {
            source->GetFrame()->SetReference(link);
        }
        if (!copied) {
            CT_LOG_WARN(Menu, "ghost: part {} was not copied", count);
            return false;
        }
        if (count > 0) {
            // Hang it from the frame of the same name on the ghost's own body.
            mgCFrame *own = link != nullptr && link->name != nullptr ? ghost.part[0]->GetFrame()->SearchFrame(link->name) : nullptr;
            if (own == nullptr) {
                CT_LOG_WARN(Menu, "ghost: part {} has no place on the body", count);
                continue;
            }
            copy->GetFrame()->DeleteReference();
            copy->GetFrame()->SetReference(own);
            // An outlined part is drawn through its outline. Copy clones the body's, but a hat's (no texture number of its own)
            // stays the player's object, so the two would fight over one hat.
            if (copy->outline != nullptr && copy->outline == source->outline) {
                COutLineDraw &line = ghost.outline[static_cast<std::size_t>(count)];
                line = *source->outline;
                line.next = nullptr;
                line.SetFrame(copy->GetFrame());
                copy->outline = &line;
            }
            copy->chara_kind = ACTION_KIND_PART;
            copy->parent = ghost.part[0].get();
            ghost.part[static_cast<std::size_t>(count) - 1]->next = copy.get();
        }
        ghost.part[static_cast<std::size_t>(count++)] = std::move(copy);
    }
    if (count == 0) {
        return false;
    }
    ghost.texture_block = scene->GetCharaTexb(scene->player_chara);
    ghost.made = true;
    CT_LOG_INFO(Menu, "ghost: made of {} parts, {} KiB, in {:.1f} ms", count, static_cast<long long>(ghost.memory.stack_used) * 16 / 1024,
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
    return true;
}

// The visitor's files, read apart from the game's own loading.
std::span<u8> ReadSpace() {
    static const char     key = 0;
    constexpr std::size_t kBytes = 16U << 20;
    return {ArenaBlock(&key, kBytes), kBytes};
}

// Loads Max or Monica by themselves, dressed as told, beside the player's character: as SetupMainUnit does for a town, but with
// memory, parts and a texture block of the visitor's own.
bool Load(const Look &look) {
    const auto start = std::chrono::steady_clock::now();
    Ghost     &ghost = Fresh();
    const auto space = ReadSpace();
    auto      *data = reinterpret_cast<u_int *>(space.data());
    char       info[] = "info";
    char       all[] = "";
    auto       Read = [&](std::optional<std::string> path) {
        return path && !path->empty() && LoadFile2(path->data(), space, nullptr, LOAD_FILE_READ) != 0;
    };
    auto Item = [&](int slot) { return look.item[slot] > 0 && Read(ItemFilePath(look.item[slot], 0)); };
    auto Fail = [&](const char *what) {
        CT_LOG_WARN(Menu, "ghost: {} of character {} did not load", what, look.chara);
        return false;
    };

    constexpr int block = kVisitorTextureBlock;
    mgTexManager.DeleteBlock(block);
    if (GetCharaMemAllocPtr(&ghost.memory, ghost.stacks.data(), look.chara, 1) == 0) {
        return Fail("memory");
    }
    ghost.part[0] = std::make_unique<CActionChara>();
    CActionChara &body = *ghost.part[0];
    body.Initialize(nullptr);
    const auto model = MainCharaModelName(look.chara, 1);
    if (!model || !Read(dc2::character::ModelAssetPath("chara", *model, false))) {
        return Fail("body");
    }
    body.LoadPack(data, info, &ghost.stacks[0], &ghost.stacks[0], &ghost.stacks[0], block, nullptr);
    body.texture_block = block;
    if (body.GetFrame() == nullptr) {
        return Fail("body");
    }
    if (Item(CHARA_EQUIP_CLOTHES)) {
        body.LoadSkin(data, info, all, &ghost.stacks[1], block);
    }
    if (Item(CHARA_EQUIP_FEET)) {
        body.LoadSkin(data, info, all, &ghost.stacks[5], block);
    }

    // What a town body wears: Max his hat; Monica her armband and what is in her hair.
    struct Worn {
        int  slot;
        int  stack;
        char place[4];
    };

    std::array<Worn, 2> worn = {
        {{CHARA_EQUIP_HEAD, 4, "hat"}, {-1, 0, ""}}
    };
    if (look.chara == USER_CHARA_MONICA) {
        worn = {
            {{CHARA_EQUIP_SUB, 3, "wr"}, {CHARA_EQUIP_HEAD, 4, "ac"}}
        };
    }
    std::size_t count = 1;
    for (Worn &wear : worn) {
        if (wear.slot < 0 || !Item(wear.slot)) {
            continue;
        }
        auto       part = std::make_unique<CActionChara>();
        mgCMemory *stack = &ghost.stacks[static_cast<std::size_t>(wear.stack)];
        part->Initialize(nullptr);
        part->LoadPack(data, info, stack, stack, stack, block, &body);
        if (body.SetRef(part.get(), wear.place) == 0) {
            CT_LOG_WARN(Menu, "ghost: nowhere to put item {}", look.item[wear.slot]);
            continue;
        }
        part->CopyOutLine(&body);
        ghost.part[count++] = std::move(part);
    }
    body.move_type = ACTION_MOVE_HUMAN;
    body.chara_type = look.chara == USER_CHARA_MONICA ? ACTION_CHARA_MONICA : ACTION_CHARA_MAX;
    ghost.texture_block = block;
    ghost.made = true;
    long long used = 0;
    for (const mgCMemory &stack : ghost.stacks) {
        used += stack.stack_used;
    }
    CT_LOG_INFO(Menu, "ghost: loaded character {} in {} parts, items {} {} {} {}, {} KiB, in {:.1f} ms", look.chara, count, look.item[CHARA_EQUIP_SUB],
                look.item[CHARA_EQUIP_HEAD], look.item[CHARA_EQUIP_FEET], look.item[CHARA_EQUIP_CLOTHES], used * 16 / 1024,
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
    return true;
}

// The visitor of the test: a copy of the player, or Max or Monica in what the save has them wearing.
bool Arrive(CScene *scene) {
    if (Test().kind == "copy") {
        return Make(scene);
    }
    CUserDataManager *user = GetUserDataMan();
    if (user == nullptr) {
        return false;
    }
    Look look;
    look.chara = Test().kind == "max" ? USER_CHARA_MAX : USER_CHARA_MONICA;
    int usual[6] = {};
    GetCharaDefaultWeapon(look.chara, usual);
    const CHARA_DATA *data = user->GetCharaDataPtr(look.chara);
    for (int i = 0; i < 5; i++) {
        if (Test().item[i] > 0) {
            look.item[i] = Test().item[i];
            continue;
        }
        look.item[i] = data != nullptr && data->equip[i].item_no > 0 ? data->equip[i].item_no : usual[i];
    }
    return Load(look);
}

bool Live() {
    if (!g_ghost || !g_ghost->made) {
        return false;
    }
    return std::ranges::all_of(g_ghost->part, [](const auto &part) { return !part || dc2::character::ResourcesLive(*part); });
}

void Record(CScene *scene) {
    CActionChara *player = Player(scene);
    if (player == nullptr) {
        return;
    }
    Sample sample;
    sample.tick = g_tick;
    sample.map = scene->GetMainMapNo();
    std::copy_n(player->position, 3, sample.position);
    sample.turn = player->rotation[1];
    if (player->now_key != nullptr && player->now_set >= 0 && player->now_set < CHARA_MOTION_SET_MAX && player->key_list[player->now_set] != nullptr) {
        const auto key = player->now_key - player->key_list[player->now_set];
        if (key >= 0 && key < player->key_num[player->now_set]) {
            sample.set = player->now_set;
            sample.key = static_cast<int>(key);
            std::copy_n(player->now_key->name, sizeof sample.motion, sample.motion);
            sample.flags = player->now_flags;
            sample.step = player->step;
        }
    }
    g_samples.push_back(sample);
}

void Play(CScene *scene) {
    Ghost             &ghost = *g_ghost;
    CActionChara      &body = *ghost.part[0];
    const std::int64_t now = g_tick - kDelayTicks;
    ghost.shown = false;
    while (g_samples.size() > 2 && g_samples[1].tick <= now) {
        g_samples.pop_front();
    }
    if (g_samples.size() < 2 || g_samples[0].tick > now) {
        return;
    }
    const Sample &from = g_samples[0];
    const Sample &to = g_samples[1];
    if (from.map != scene->GetMainMapNo()) {
        return;
    }
    float distance = 0.0f;
    for (int i = 0; i < 3; i++) {
        distance += (to.position[i] - from.position[i]) * (to.position[i] - from.position[i]);
    }
    const bool  walked = to.map == from.map && std::sqrt(distance) < kJump;
    const float t = walked ? std::clamp(static_cast<float>(now - from.tick) / static_cast<float>(to.tick - from.tick), 0.0f, 1.0f) : 0.0f;
    float       position[4] = {0.0f, 0.0f, 0.0f, 1.0f};
    for (int i = 0; i < 3; i++) {
        position[i] = from.position[i] + ((to.position[i] - from.position[i]) * t);
    }
    constexpr float kTurn = 2.0f * std::numbers::pi_v<float>;
    float           rotation[4] = {0.0f, from.turn + (std::remainder(to.turn - from.turn, kTurn) * t), 0.0f, 0.0f};
    body.SetPosition(position);
    body.SetRotation(rotation);
    if (from.set >= 0 && (from.set != ghost.set || from.key != ghost.key)) {
        std::array<char, sizeof(CHRINFO_KEY_SET::name)> name;
        std::ranges::copy(from.motion, name.begin());
        body.CCharacter2::SetMotion(name.data(), from.flags); // keeps the last motion when this character has none of the name
        ghost.set = from.set;
        ghost.key = from.key;
    }
    float feet[4];
    if (body.GetEntryObjectPos(1, feet) != 0) {
        body.SetFloor(feet[1]);
    }
    body.SetWind(scene->wind_power, scene->wind_dir);
    body.Step();
    ghost.shown = true;
}

bool Visible(CScene *scene) { return Enabled() && Live() && g_ghost->shown && scene->event_run == 0; }

} // namespace

void TownStarts() {
    if (g_ghost) {
        Fresh(); // the town's texture table is about to be made anew
    }
    g_samples.clear();
}

void GhostStep(CScene *scene) {
    if (!Enabled() || scene == nullptr) {
        return;
    }
    g_tick++;
    if (g_tick % kTicksPerSample == 0) {
        Record(scene);
    }
    if (!Live()) {
        if (g_ghost) {
            g_ghost->shown = false;
        }
        if (g_tick < g_retry_at || !Arrive(scene)) {
            g_retry_at = std::max(g_retry_at, g_tick >= g_retry_at ? g_tick + kRetryTicks : g_retry_at);
            return;
        }
    }
    Play(scene);
}

void GhostDrawShadow(CScene *scene) {
    if (!Visible(scene)) {
        return;
    }
    // As CScene::DrawCharaShadow.
    float light_dir[4][4];
    float light_color[4][4];
    mgGetLight(light_dir, light_color);
    float direction[4] = {light_dir[0][0], std::max(0.8f, std::fabs(light_dir[1][0])), light_dir[2][0], 0.0f};
    float position[4] = {0.0f, -10.0f, 0.0f, 0.0f};
    float color[4] = {0.0f, 1.0f, 0.0f, 0.0f};
    g_ghost->part[0]->GetEntryObjectPos(1, position);
    position[1] -= 20.0f;
    mgSetDropShadowMatrix(direction, position, color);
    g_ghost->part[0]->DrawShadowDirect();
}

void GhostDraw(CScene *scene) {
    if (!Visible(scene) || g_ghost->texture_block <= 0) {
        return;
    }
    // As CScene::DrawChara for a character the scene holds.
    CActionChara &body = *g_ghost->part[0];
    const int     lighting = mgActiveLighting(1, 1);
    float         light_dir[4][4];
    float         light_color[4][4];
    float         ambient[4];
    mgGetLight(light_dir, light_color);
    mgGetAmbient(ambient);
    scene->GetCharaLighting(light_color, ambient);
    mgSetLight(light_dir, light_color);
    mgSetAmbient(ambient);
    CMap      *maps[4];
    CFuncPoint points[2];
    int        lights = 0;
    const int  map_num = scene->GetActiveMap(maps, 4);
    for (int i = 0; i < map_num && lights < 2; i++) {
        lights += maps[i]->GetCharaLight(&body, &points[lights], 2 - lights, 0);
    }
    mgTexManager.ReloadTexture(g_ghost->texture_block, static_cast<sceVif1Packet *>(nullptr));
    body.DrawDirect();
    mgActiveLighting(lighting, 0);
}

} // namespace online
