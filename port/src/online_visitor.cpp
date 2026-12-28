#include "common.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <format>
#include <numbers>
#include <optional>
#include <span>
#include <utility>

#include "actionchara.hpp"
#include "character.hpp"
#include "dataread.hpp"
#include "gamedata.hpp"
#include "log/log.hpp"
#include "mainloop.hpp"
#include "map.hpp"
#include "menuchr.hpp"
#include "mg_camera.hpp"
#include "mg_frame.hpp"
#include "mg_texture.hpp"
#include "mglib.hpp"
#include "online_visitor.hpp"
#include "platform/arena.hpp"
#include "scene.hpp"
#include "scenesnd.hpp"
#include "snd_mngr.hpp"
#include "text/bounded.hpp"
#include "texture_color.hpp"
#include "userdata.hpp"

namespace online {
namespace {

constexpr double kDelay = 0.3;  // visitors are drawn this many seconds late, so that a late message is not seen
constexpr double kPeriod = 0.1; // between two moves of someone who is moving
constexpr float  kGhostAlpha = 0.6f;
constexpr float  kFadeTicks = 25.0f;                                           // someone comes and goes in this many
constexpr float  kJump = 200.0f;                                               // two places further apart than this are not walked between
constexpr int    kQuadwords = (4 << 20) / static_cast<int>(sizeof(u_long128)); // more than the loader's 2.4 MiB for a town body

// Files are read here, apart from the game's own loading, and used up before the next one.
std::span<u8> ReadSpace() {
    static const char     key = 0;
    constexpr std::size_t kBytes = 16U << 20;
    return {ArenaBlock(&key, kBytes), kBytes};
}

} // namespace

bool Look::Riding() const { return robo[ROBO_PART_LEG] > 0; }

Look Checked(Look look) {
    // Only what a badge can make of her: no boss comes out of somebody's message.
    if (look.monster > 0 && get_gajji_id_from_monster_progress_table(look.monster, nullptr) >= 0 && GetMonsterModelFile(look.monster, MONSTER_FILE_MODEL)) {
        look.chara = USER_CHARA_MONICA;
        std::ranges::fill(look.robo, 0);
    } else {
        look.monster = 0;
    }
    if (look.chara == kFlotsam && !look.Riding()) {
        return {.chara = kFlotsam};
    }
    if (look.Riding()) {
        look.chara = USER_CHARA_MAX; // only he has a seat in it
        constexpr std::array<std::pair<int, int>, 4> kKinds = {
            {{ROBO_PART_ARM, ITEM_DATA_ROBO_ARM}, {ROBO_PART_BODY, ITEM_DATA_ROBO_BODY}, {ROBO_PART_PACK, ITEM_DATA_ROBO_ENERGY_PACK}, {ROBO_PART_LEG, ITEM_DATA_ROBO_LEG}}
        };
        for (const auto &[slot, kind] : kKinds) {
            auto Fits = [&](int item) {
                const CDataCommon *common = item > 0 ? GetCommonItemData(item) : nullptr;
                return common != nullptr && common->type == kind && GetRoboPartInfoData(item) != nullptr;
            };
            for (int item = 1; !Fits(look.robo[slot]) && item < 600; item++) {
                if (Fits(item)) {
                    look.robo[slot] = item; // the first of its kind
                }
            }
        }
    } else {
        std::ranges::fill(look.robo, 0);
    }
    const bool monica = look.chara == USER_CHARA_MONICA;
    look.chara = monica ? USER_CHARA_MONICA : USER_CHARA_MAX;
    int usual[6] = {};
    GetCharaDefaultWeapon(look.chara, usual);
    auto Check = [&](int &item, int type, int slot) {
        const CDataCommon *common = item > 0 ? GetCommonItemData(item) : nullptr;
        if (common == nullptr || common->type != type) {
            item = usual[slot];
        }
    };
    if (monica) {
        Check(look.arm, ITEM_DATA_MONICA_MAGIC, CHARA_EQUIP_SUB);
    } else {
        look.arm = 0; // a town does not show Max's gun
    }
    Check(look.head, monica ? ITEM_DATA_MONICA_ACCESSORY : ITEM_DATA_MAX_HAT, CHARA_EQUIP_HEAD);
    Check(look.feet, monica ? ITEM_DATA_MONICA_BOOTS : ITEM_DATA_MAX_SHOES, CHARA_EQUIP_FEET);
    Check(look.clothes, monica ? ITEM_DATA_MONICA_CLOTHES : ITEM_DATA_MAX_CLOTHES, CHARA_EQUIP_CLOTHES);
    return look;
}

Visitor::Visitor(int slot, bool battle) : slot_(slot), battle_(battle) {
    static const std::array<char, kBodies> keys{};
    static const char                      battle_key = 0;
    if (battle) { // only one, with the room the game gives its own
        const int quadwords = GetCharaMemAllocSize() + CHARA_MEM_STACK_NUM * 4;
        memory_.stSetBuffer(nullptr, 0);
        memory_.stSetBuffer(reinterpret_cast<u_long128 *>(ArenaBlock(&battle_key, static_cast<std::size_t>(quadwords) * sizeof(u_long128))), quadwords);
        return;
    }
    memory_.stSetBuffer(nullptr, 0);
    memory_.stSetBuffer(reinterpret_cast<u_long128 *>(ArenaBlock(&keys[static_cast<std::size_t>(slot)], static_cast<std::size_t>(kQuadwords) * sizeof(u_long128))),
                        kQuadwords);
}

Visitor::~Visitor() { Unload(); }

void Visitor::SetLook(const Look &look, bool ghost) {
    const Look checked = Checked(look);
    if (checked != look_ || ghost != ghost_ || gave_up_) {
        Unload();
        look_ = checked;
        ghost_ = ghost;
        gave_up_ = false;
    }
}

void Visitor::Hear(const Move &move, double now) {
    map_ = District(move.map, move.position[0], move.position[2]);
    // Messages that arrive in a bunch are spread out again.
    const double at = heard_.empty() ? now : std::clamp(heard_.back().at + kPeriod, now - kPeriod, now + kPeriod);
    heard_.push_back({at, move});
    if (heard_.size() > 32) {
        heard_.pop_front();
    }
}

void Visitor::Unload() {
    fishing_ = 0;
    rod_ = dynamite_ = nullptr;
    thrown_ = false;
    DropSounds();
    loaded_ = false;
    shown_ = false;
    motion_ = -1;
    for (auto &part : part_) {
        part.reset();
    }
    memory_.stReset();
}

bool Visitor::Live() const {
    return loaded_ && std::ranges::all_of(part_, [](const auto &part) { return !part || dc2::character::ResourcesLive(*part); });
}

bool Visitor::Load() {
    const auto start = std::chrono::steady_clock::now();
    Unload();
    gave_up_ = true;
    mgTexManager.DeleteBlock(kVisitorTextureBlock + slot_);
    const bool riding = look_.Riding();
    // Textures are found by name wherever they are, and one Max's have the same names as another's: the names loaded here end
    // in this visitor's own, as a monster's or a menu character's do.
    const std::string suffix = std::format("_v{}", slot_);
    dc2::text::Copy(mgTexManager.name_suffix, dc2::text::View(suffix));
    const bool monster = look_.monster > 0;
    const int  room = monster ? USER_CHARA_MONSTER : riding ? USER_CHARA_ROBO
                                                 : look_.chara == kFlotsam ? USER_CHARA_MAX
                                                                           : look_.chara;
    const bool ok = GetCharaMemAllocPtr(&memory_, stacks_.data(), room, battle_ ? 0 : 1) != 0 &&
                    (monster ? LoadMonster() : riding ? LoadRidepod()
                                           : look_.chara == kFlotsam ? LoadFlotsam()
                                                                     : LoadPerson());
    mgTexManager.name_suffix[0] = 0;
    if (!ok) {
        CT_LOG_WARN(Menu, "hub: visitor {} did not load", slot_);
        Unload();
        return false;
    }
    for (auto &part : part_) {
        if (part) {
            part->sound_info.se_volume = 0.0f; // not heard: seven others' footsteps
        }
    }
    if (ghost_) {
        const mgCTextureBlock *block = mgTexManager.GetTextureBlock(kVisitorTextureBlock + slot_);
        for (mgCTexture *texture = block != nullptr ? block->texture : nullptr; texture != nullptr; texture = texture->next) {
            MgTextureMakeGrey(texture);
        }
    }
    loaded_ = true;
    gave_up_ = false;
    CT_LOG_INFO(Menu, "hub: visitor {} is character {} in {} {} {} {}, Ridepod {} {} {} {}, monster {}, loaded in {:.1f} ms", slot_, look_.chara, look_.arm,
                look_.head, look_.feet, look_.clothes, look_.robo[0], look_.robo[1], look_.robo[2], look_.robo[3], look_.monster,
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
    return true;
}

// As SetupMainUnit and SetupRobo: the legs are the character, and the arm, body, Max, energy pack and his hat hang on them.
bool Visitor::LoadRidepod() {
    const auto space = ReadSpace();
    auto      *data = reinterpret_cast<u_int *>(space.data());
    char       info[] = "info";
    const int  block = kVisitorTextureBlock + slot_;
    auto       Read = [&](std::string path) { return !path.empty() && LoadFile2(path.data(), space, nullptr, LOAD_FILE_READ) != 0; };
    auto       PartFile = [&](int slot) {
        const auto name = ItemFileName(look_.robo[slot], 0);
        return name ? dc2::character::ModelAssetPath("dungeon/robo", *name, true) : std::string();
    };
    const int arm_no = GetRoboPartInfoData(look_.robo[ROBO_PART_ARM])->GetOffsetNo();
    const int body_no = GetRoboPartInfoData(look_.robo[ROBO_PART_BODY])->GetOffsetNo();
    const int costume = std::clamp(look_.clothes - GetGameDataPt()->GetDataTypeStartListNo(ITEM_DATA_MAX_CLOTHES), 0, 4);

    if (!Read(PartFile(ROBO_PART_LEG))) {
        return false;
    }
    part_[0] = std::make_unique<CActionChara>();
    CActionChara &legs = *part_[0];
    legs.Initialize(nullptr);
    legs.LoadPackNoLine(data, info, &stacks_[0], &stacks_[0], &stacks_[0], block, nullptr);
    if (legs.GetFrame() == nullptr) {
        return false;
    }
    legs.texture_block = block;

    struct Hung {
        std::string file;
        std::string where;
        int         stack;
    };

    const std::array<Hung, 5> hung = {
        {{PartFile(ROBO_PART_ARM), std::format("body{}", arm_no), 1},
         {PartFile(ROBO_PART_BODY), "spine", 2},
         {dc2::character::ModelAssetPath("dungeon/robo", std::format("mints{:02}{}.gltf", body_no, static_cast<char>('a' + costume)), false), "joint2", 2},
         {PartFile(ROBO_PART_PACK), "joint1", 3},
         {ItemFilePath(look_.head, 0).value_or(""), "hat", 2}}
    };
    std::size_t count = 1;
    for (const Hung &thing : hung) {
        if (!Read(thing.file)) {
            CT_LOG_WARN(Menu, "hub: no Ridepod part {}", thing.file);
            continue;
        }
        std::string where = thing.where;
        auto        part = std::make_unique<CActionChara>();
        mgCMemory  *stack = &stacks_[static_cast<std::size_t>(thing.stack)];
        part->Initialize(nullptr);
        part->LoadPackNoLine(data, info, stack, stack, stack, block, &legs);
        if (legs.SetRef(part.get(), where.data()) == 0) {
            CT_LOG_WARN(Menu, "hub: nowhere to hang {}", thing.file);
            continue;
        }
        part_[count++] = std::move(part);
    }
    // The arm sits where this body holds it.
    std::string mount = std::format("arm{}", body_no);
    char        shoulder[] = "ude";
    mgCFrame   *arm = legs.SearchObject(shoulder);
    mgCFrame   *place = legs.SearchObject(mount.data());
    if (arm != nullptr && place != nullptr) {
        sceVu0FMATRIX matrix;
        sceVu0CopyMatrix(matrix, place->trans_matrix);
        arm->SetTransMatrix(matrix);
    }
    legs.chara_type = ACTION_CHARA_ROBO;
    return true;
}

// As SetupMainUnit does for the monster form, without what it fights with.
bool Visitor::LoadMonster() {
    const auto  space = ReadSpace();
    const int   block = kVisitorTextureBlock + slot_;
    const auto  model = GetMonsterModelFile(look_.monster, MONSTER_FILE_MODEL);
    const auto  config = GetMonsterModelFile(look_.monster, MONSTER_FILE_CONFIG);
    std::string path = "dungeon/monster/" + model.value_or("");
    if (!model || !config || LoadFile2(path.data(), space, nullptr, LOAD_FILE_READ) == 0) {
        return false;
    }
    part_[0] = std::make_unique<CActionChara>();
    CActionChara &body = *part_[0];
    body.Initialize(nullptr);
    body.LoadPack(reinterpret_cast<u_int *>(space.data()), config->c_str(), stacks_.data(), stacks_.data(), stacks_.data(), block, nullptr);
    if (body.GetFrame() == nullptr) {
        return false;
    }
    body.texture_block = block;
    body.move_type = ACTION_MOVE_MONSTER;
    body.chara_type = ACTION_CHARA_MONSTER;
    return true;
}

// As the fishing game does to the player: the motions from a file beside his own, and the rod in his gun hand.
bool Visitor::LoadFishing() {
    if (fishing_ != 0) {
        return fishing_ > 0;
    }
    fishing_ = -1;
    if (look_.chara != USER_CHARA_MAX || look_.Riding()) {
        return false;
    }
    constexpr int                          kFishingQuadwords = 0x20000; // 2 MiB
    static const std::array<char, kBodies> keys{};
    fishing_memory_.stSetBuffer(nullptr, 0);
    fishing_memory_.stSetBuffer(reinterpret_cast<u_long128 *>(ArenaBlock(&keys[static_cast<std::size_t>(slot_)], static_cast<std::size_t>(kFishingQuadwords) * sizeof(u_long128))),
                                kFishingQuadwords);
    const auto    space = ReadSpace();
    auto         *data = reinterpret_cast<u_int *>(space.data());
    char          info[] = "info";
    char          motions[] = "chara/c01_fishing.gltf";
    char          rod[] = "chara/f_rod.gltf";
    char          hand[] = "gun_hand";
    CActionChara &body = *part_[0];
    if (LoadFile2(motions, space, nullptr, LOAD_FILE_READ) == 0) {
        return false;
    }
    body.LoadPack(data, info, &fishing_memory_, &fishing_memory_, &fishing_memory_, 0, nullptr);
    if (body.GetKeyListPtr(std::string(kMotions[kFishing]).data(), nullptr) == nullptr) {
        CT_LOG_WARN(Menu, "hub: visitor {} got no fishing motions", slot_);
        return false;
    }
    const auto free = std::ranges::find_if(part_, [](const auto &part) { return !part; });
    if (free != part_.end() && LoadFile2(rod, space, nullptr, LOAD_FILE_READ) != 0) {
        auto part = std::make_unique<CActionChara>();
        part->Initialize(nullptr);
        dc2::text::Copy(mgTexManager.name_suffix, dc2::text::View(std::format("_v{}", slot_)));
        part->LoadPackNoLine(data, info, &fishing_memory_, &fishing_memory_, &fishing_memory_, kVisitorTextureBlock + slot_, &body);
        mgTexManager.name_suffix[0] = 0;
        if (body.SetRef(part.get(), hand) != 0) {
            rod_ = part.get();
            *free = std::move(part);
        }
    }
    CT_LOG_INFO(Menu, "hub: visitor {} fishes{}", slot_, rod_ != nullptr ? "" : ", without a rod");
    fishing_ = 1;
    return true;
}

// One model with all he does in it, from the story's scene.
bool Visitor::LoadFlotsam() {
    const auto space = ReadSpace();
    char       path[] = "event/e200/e206/e206_h_polcurse.gltf";
    char       info[] = "info";
    const int  block = kVisitorTextureBlock + slot_;
    if (LoadFile2(path, space, nullptr, LOAD_FILE_READ) == 0) {
        return false;
    }
    part_[0] = std::make_unique<CActionChara>();
    CActionChara &body = *part_[0];
    body.Initialize(nullptr);
    body.LoadPack(reinterpret_cast<u_int *>(space.data()), info, stacks_.data(), stacks_.data(), stacks_.data(), block, nullptr);
    if (body.GetFrame() == nullptr) {
        return false;
    }
    body.texture_block = block;
    body.move_type = ACTION_MOVE_HUMAN;
    body.chara_type = ACTION_CHARA_MAX;
    char stick[] = "item/dynamite.gltf";
    if (battle_ && LoadFile2(stick, space, nullptr, LOAD_FILE_READ) != 0) {
        part_[1] = std::make_unique<CActionChara>();
        part_[1]->Initialize(nullptr);
        part_[1]->LoadPackNoLine(reinterpret_cast<u_int *>(space.data()), info, stacks_.data(), stacks_.data(), stacks_.data(), block, nullptr);
        if (part_[1]->GetFrame() != nullptr) {
            dynamite_ = part_[1].get();
        } else {
            part_[1].reset();
        }
    }
    return true;
}

// As SetupMainUnit does for a town: the body, clothes and shoes as skins, and what is worn hung on it.
bool Visitor::LoadPerson() {
    const auto space = ReadSpace();
    auto      *data = reinterpret_cast<u_int *>(space.data());
    char       info[] = "info";
    char       all[] = "";
    const int  block = kVisitorTextureBlock + slot_;
    auto       Read = [&](std::optional<std::string> path) {
        return path && !path->empty() && LoadFile2(path->data(), space, nullptr, LOAD_FILE_READ) != 0;
    };
    auto Item = [&](int item) { return item > 0 && Read(ItemFilePath(item, 0)); };

    const bool monica = look_.chara == USER_CHARA_MONICA;
    int        usual[6] = {};
    GetCharaDefaultWeapon(look_.chara, usual);
    auto model = MainCharaModelName(look_.chara, 1);
    if (battle_) { // as MainCharaModelName, for the weapon this one holds
        const CDataWeapon *weapon = GetWeaponInfoData(usual[CHARA_EQUIP_MELEE]);
        const int          number = weapon != nullptr ? std::clamp<int>(static_cast<signed char>(weapon->model_no), 0, 3) : 0;
        model = std::format("{}{}.gltf", monica ? "c02_base" : "c01_base", number + (monica ? 0 : 2));
    }
    if (!model || !Read(dc2::character::ModelAssetPath(battle_ ? "mainchr" : "chara", *model, false))) {
        return false;
    }
    part_[0] = std::make_unique<CActionChara>();
    CActionChara &body = *part_[0];
    body.Initialize(nullptr);
    body.LoadPack(data, info, stacks_.data(), stacks_.data(), stacks_.data(), block, nullptr);
    if (body.GetFrame() == nullptr) {
        return false;
    }
    body.texture_block = block;
    if (Item(look_.clothes)) {
        body.LoadSkin(data, info, all, &stacks_[1], block);
    }
    if (Item(look_.feet)) {
        body.LoadSkin(data, info, all, &stacks_[5], block);
    }
    std::size_t count = 1;
    auto        Wear = [&](int item, mgCMemory &stack, const char *where) {
        if (!Item(item)) {
            return;
        }
        std::string place = where;
        auto        part = std::make_unique<CActionChara>();
        part->Initialize(nullptr);
        part->LoadPack(data, info, &stack, &stack, &stack, block, &body);
        if (body.SetRef(part.get(), place.data()) != 0) {
            part_[count++] = std::move(part);
        }
    };
    if (battle_) {
        Wear(usual[CHARA_EQUIP_MELEE], stacks_[2], monica ? "sword_hand" : "ef00");
    }
    if (monica) {
        Wear(look_.arm, stacks_[3], "wr");
    }
    Wear(look_.head, stacks_[4], monica ? "ac" : "hat");
    body.move_type = ACTION_MOVE_HUMAN;
    body.chara_type = monica ? ACTION_CHARA_MONICA : ACTION_CHARA_MAX;
    return true;
}

// Plays a motion of the town's on whatever this is. A Ridepod has its own names for three of them, by what it stands on.
void Visitor::Play(int motion, int flags) {
    if (motion == motion_ || motion < 0 || motion >= static_cast<int>(kMotions.size())) {
        return;
    }
    motion_ = motion;
    CActionChara &body = *part_[0];
    if (look_.chara == kFlotsam) {
        // He stands, walks with his bomb, talks and shouts; running is the walk, hurried. He fishes with dynamite.
        constexpr int kTalk = 14, kNo = 15;
        const bool    walk = motion == 1 || motion == 2 || motion == 5 || (motion >= kFishing && (motion - kFishing) % 3 != 0 && motion < kFishing + 6);
        const bool    run = motion == 2 || motion == 5 || motion == kFishing + 2 || motion == kFishing + 5;
        std::string   name = "\x89\xEF\x98\x62\x97\x70\x97\xA7\x82\xBF"; // standing
        if (walk || (motion > 5 && motion < kTalk)) {
            name = "\x94\x9A\x92\x65\x95\xE0\x82\xAB";
        } else if (motion == kTalk) {
            name = "\x89\xEF\x98\x62";
        } else if (motion == kNo) {
            name = "\x82\xB2\x82\xE7\x82\xA0";
        } else if (motion >= kFishing + 18) { // no catch
            name = "\x90\x55\x82\xE8\x82\xA9\x82\xA6\x82\xE8\x82\x6B";
        } else if (motion >= kFishing + 16) { // a catch
            name = "\x82\xB3\x82\xA0\x82\xB3\x82\xA0\x82\x6B";
        } else if (motion == kFishing + 6 || motion == kFishing + 15) { // casting and landing it: he lights one
            name = "\x89\xCE\x95\x74\x82\xAF";
        } else if (motion >= kFishing + 11) { // a bite
            name = "\x82\xB2\x82\xE7\x82\xA0\x82\x6B";
        } else if (motion >= kFishing) {
            name = "\x94\x9A\x92\x65\x8E\xE6\x82\xE8\x8F\x6F\x82\xB5\x82\x6B";
        }
        body.CCharacter2::SetMotion(name.data(), 0);
        if (run && body.next_key != nullptr) {
            body.SetStep(body.next_key->step * 1.6f);
        }
        return;
    }
    if (look_.monster > 0) {
        // Every badge monster stands, walks, runs and talks by the town's own names; the rest it does standing.
        const int   base = motion == 5 ? 2 : (motion == 1 || motion == 2 || motion == 14 ? motion : 0);
        std::string name = kMotions[static_cast<std::size_t>(base)];
        body.CCharacter2::SetMotion(name.data(), 0);
        return;
    }
    if (!look_.Riding()) {
        const bool fishing = motion >= kFishing;
        if (fishing && !LoadFishing()) {
            motion = 0;
        }
        if (rod_ != nullptr) {
            rod_->show = fishing ? 1 : 0;
        }
        std::string name = kMotions[static_cast<std::size_t>(motion)];
        body.CCharacter2::SetMotion(name.data(), flags);
        return;
    }
    const int   base = motion == 1 ? 1 : (motion == 2 || motion == 5 ? 2 : 0);
    std::string legs = std::string(kMotions[static_cast<std::size_t>(base)]) + "-\x91\xAB";                                   // on legs
    std::string tracks = std::string(kMotions[static_cast<std::size_t>(base)]) + "-\x83\x4C\x83\x83\x83\x5E\x83\x73\x83\x89"; // on tracks
    body.SetMotion(body.GetKeyListPtr(legs.data(), nullptr) != nullptr ? legs.data() : tracks.data(), 0, 1);
}

void Visitor::Step(CScene *scene, double now) {
    const bool before = std::exchange(shown_, false);
    if (!before) {
        seen_ = 0.0f; // through a door, or here for the first time
    }
    if (loaded_ && !Live()) {
        Unload(); // the game let go of something it uses: load it again
    }
    if (!loaded_ || heard_.empty()) {
        return;
    }
    const double then = now - kDelay;
    while (heard_.size() > 1 && heard_[1].at <= then) {
        heard_.pop_front();
    }
    const Heard &from = heard_.front();
    if (from.at > then || !SamePlace(from.move.map, scene->GetMainMapNo())) {
        return;
    }
    Move  move = from.move;
    float t = 0.0f;
    if (heard_.size() > 1 && SamePlace(heard_[1].move.map, from.move.map)) {
        const Heard &to = heard_[1];
        // After standing still there was a silence: the way to the next place starts one message before it.
        const double start = std::max(from.at, to.at - kPeriod);
        t = static_cast<float>(std::clamp((then - start) / std::max(to.at - start, 0.001), 0.0, 1.0));
        float distance = 0.0f;
        for (int i = 0; i < 3; i++) {
            distance += (to.move.position[i] - from.move.position[i]) * (to.move.position[i] - from.move.position[i]);
        }
        if (std::sqrt(distance) < kJump) {
            constexpr float kTurn = 2.0f * std::numbers::pi_v<float>;
            for (int i = 0; i < 3; i++) {
                move.position[i] += (to.move.position[i] - from.move.position[i]) * t;
            }
            move.turn += std::remainder(to.move.turn - from.move.turn, kTurn) * t;
        }
    }
    Place(scene, move);
}

void Visitor::Place(CScene *scene, const Move &move) {
    shown_ = false;
    if (!loaded_) {
        return;
    }
    if (!Live()) {
        Unload();
        return;
    }
    CActionChara &body = *part_[0];
    float         position[4] = {move.position[0], move.position[1], move.position[2], 1.0f};
    float         rotation[4] = {0.0f, move.turn, 0.0f, 0.0f};
    body.SetPosition(position);
    body.SetRotation(rotation);
    Play(move.motion, move.flags & (CHARA_MOTION_RESTART | CHARA_MOTION_HOLD));
    float feet[4];
    if (body.GetEntryObjectPos(1, feet) != 0) {
        body.SetFloor(feet[1]);
    }
    body.SetWind(scene->wind_power, scene->wind_dir);
    body.Step();
    shown_ = true;
    seen_ = std::clamp(seen_ + ((going_ ? -1.0f : 1.0f) / kFadeTicks), 0.0f, 1.0f);
}

bool Visitor::Animate(CScene *scene, const float position[4], float turn, const char *motion, int flags) {
    shown_ = false;
    if (!loaded_) {
        return false;
    }
    if (!Live()) {
        Unload();
        return false;
    }
    CActionChara &body = *part_[0];
    float         place[4] = {position[0], position[1], position[2], 1.0f};
    float         rotation[4] = {0.0f, turn, 0.0f, 0.0f};
    body.SetPosition(place);
    body.SetRotation(rotation);
    std::string name = motion;
    body.CCharacter2::SetMotion(name.data(), flags);
    float feet[4];
    if (body.GetEntryObjectPos(1, feet) != 0) {
        body.SetFloor(feet[1]);
    }
    body.SetWind(scene->wind_power, scene->wind_dir);
    body.Step();
    shown_ = true;
    seen_ = std::clamp(seen_ + ((going_ ? -1.0f : 1.0f) / kFadeTicks), 0.0f, 1.0f);
    return true;
}

void Visitor::Throw(const float *at, float spin) {
    thrown_ = at != nullptr && dynamite_ != nullptr && Live();
    if (thrown_) {
        float place[4] = {at[0], at[1], at[2], 1.0f};
        float rotation[4] = {spin, part_[0]->rotation[1], 0.0f, 0.0f};
        dynamite_->SetPosition(place);
        dynamite_->SetRotation(rotation);
        dynamite_->Step();
    }
}

float Visitor::Away(const float from[4]) const {
    float away = 0.0f;
    for (int i = 0; i < 3; i++) {
        away += (part_[0]->position[i] - from[i]) * (part_[0]->position[i] - from[i]);
    }
    return away;
}

void Visitor::Top(float out[4]) const {
    std::copy_n(part_[0]->position, 3, out);
    out[1] += HeadHeight(look_.Riding()) + (look_.chara == kFlotsam || look_.monster > 0 ? 9.0f : 0.0f); // his top hat; the taller monsters
    out[3] = 1.0f;
}

// As InitDungeon does for the character that plays.
void Visitor::LoadSounds() {
    if (heard_too_ || !loaded_) {
        return;
    }
    heard_too_ = true;
    std::string path = look_.monster > 0 ? GetMonsterModelFile(look_.monster, MONSTER_FILE_SOUND).value_or("")
                                         : dc2::character::SoundAssetPath(GetUserDataMan(), USER_CHARA_ROBO);
    const auto  space = ReadSpace();
    if (path.empty() || LoadFile2(path.data(), space, nullptr, LOAD_FILE_READ) == 0) {
        CT_LOG_WARN(Menu, "town: no sounds for the Ridepod or monster");
        return;
    }
    sndInitPort(SND_PORT_CHARA);
    CActionChara &body = *part_[0];
    body.sound_info.foot_sound_id = -1;
    body.sound_info.se_bank = sndLoadSound(SND_PORT_CHARA, reinterpret_cast<u32 *>(space.data()), &stacks_[1]);
    body.SetSoundInfoCopy();
    CT_LOG_INFO(Menu, "town: the sounds {} are bank {}", path, body.sound_info.se_bank);
}

void Visitor::DropSounds() {
    // Anywhere else the port is somebody else's by now.
    if (std::exchange(heard_too_, false) && GetNowLoopNo() == LOOP_EDIT) {
        sndInitPort(SND_PORT_CHARA);
    }
}

// As CScene::DrawCharaShadow.
void Visitor::DrawShadow() {
    if (!shown_ || ghost_ || seen_ < 1.0f) {
        return;
    }
    float light_dir[4][4];
    float light_color[4][4];
    mgGetLight(light_dir, light_color);
    float direction[4] = {light_dir[0][0], std::max(0.8f, std::fabs(light_dir[1][0])), light_dir[2][0], 0.0f};
    float position[4] = {0.0f, -10.0f, 0.0f, 0.0f};
    float color[4] = {0.0f, 1.0f, 0.0f, 0.0f};
    part_[0]->GetEntryObjectPos(1, position);
    position[1] -= 20.0f;
    mgSetDropShadowMatrix(direction, position, color);
    part_[0]->DrawShadowDirect();
}

// As CScene::DrawChara for a character the scene holds.
void Visitor::Draw(CScene *scene, bool lined) {
    if (!shown_) {
        return;
    }
    // A camera held in by a wall can end up inside a Ridepod or a monster: it fades out before that.
    float clear = 1.0f;
    if (mgCCamera *camera = look_.Riding() || look_.monster > 0 ? scene->GetCamera(scene->active_camera) : nullptr; camera != nullptr) {
        float eye[4];
        camera->GetPos(eye);
        eye[1] -= look_.Riding() ? 25.0f : 10.0f; // the middle of it
        const float near_by = look_.Riding() ? 38.0f : 26.0f;
        clear = std::clamp((std::sqrt(Away(eye)) - near_by) / (look_.Riding() ? 25.0f : 14.0f), 0.0f, 1.0f);
        if (clear <= 0.0f) {
            return;
        }
    }
    CActionChara &body = *part_[0];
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
    mgTexManager.ReloadTexture(kVisitorTextureBlock + slot_, static_cast<sceVif1Packet *>(nullptr));
    std::vector<std::pair<COutLineDraw *, float>> widths;
    for (const auto &part : part_) {
        for (COutLineDraw *line = part && !lined && !ghost_ && seen_ >= 1.0f ? part->outline : nullptr; line != nullptr; line = line->next) {
            widths.emplace_back(line, std::exchange(line->width, 0.0f)); // no width: the part goes straight to the screen
        }
    }
    // With less than full alpha the game draws an outlined character apart and lays it on whole: no arm shows through the body.
    for (const auto &part : part_) {
        if (part) {
            part->alpha = seen_ * clear * (ghost_ ? kGhostAlpha : 1.0f);
        }
    }
    body.DrawDirect();
    if (thrown_) {
        dynamite_->DrawDirect();
    }
    for (const auto &[line, width] : widths) {
        line->width = width;
    }
    mgActiveLighting(lighting, 0);
}

} // namespace online
