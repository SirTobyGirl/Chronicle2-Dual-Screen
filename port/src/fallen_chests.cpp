#include "common.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstring>
#include <fstream>
#include <numbers>
#include <optional>
#include <random>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "actionchara.hpp"
#include "automap.hpp"
#include "dng_event.hpp"
#include "dng_main.hpp"
#include "fallen_chests.hpp"
#include "gamedata.hpp"
#include "log/log.hpp"
#include "mainloop.hpp"
#include "online_hub.hpp"
#include "online_label.hpp"
#include "online_words.hpp"
#include "platform/hub_link.hpp"
#include "platform/paths.hpp"
#include "platform/thor_settings.hpp"
#include "savedata.hpp"
#include "scene.hpp"
#include "sphida.hpp"
#include "userdata.hpp"

namespace fallen_chests {
namespace {

// server/hub/PROTOCOL.md.
constexpr uint8_t     kVersion = 1, kFell = 10, kChests = 11, kOwnName = 255;
constexpr std::size_t kChestBytes = 10, kKnown = 30, kMost = 2;

constexpr uint32_t kRareOne = 20;        // one in so many has the rare item
constexpr float    kStronger = 1.25f;    // a weapon this much over the finder's own is passed over
constexpr float    kFromPlayer = 160.0f; // a chest does not appear before the player's eyes
constexpr float    kNameWithin = 200.0f;
constexpr int      kTries = 60;    // steps, one place looked at in each
constexpr int      kSettle = 90;   // steps in which the floor's own boxes may still come
constexpr double   kGiveUp = 20.0; // seconds for an answer

struct Floor {
    int  dungeon = -1, floor = -1;
    bool operator==(const Floor &) const = default;
};

struct Found {
    uint32_t    id = 0;
    int         item = 0;
    std::string name;
    bool        gold = false;
    int         slot = -1;    // of the game's boxes, once placed
    bool        near = false; // a test's
    float       top[4] = {};
};

struct Left {
    Floor    where;
    uint32_t id = 0;
    int      item = 0, rare = 0;
};

struct State {
    Floor               here;
    bool                asked = false; // on this floor
    std::vector<Found>  chests;
    int                 fall = 0; // a test's: steps until the player falls, once
    bool                fell = false;
    int                 tries = 0;
    int                 settle = 0;   // steps left to wait for the floor's own boxes
    std::optional<Left> left;         // not yet heard by the hub
    bool                down = false; // the fall was seen
    uint8_t             talking = 0;  // what the connection is for, or 0
    Floor               about;        // and where
    double              since = 0.0, beat = 0.0;
    double              again = 0.0; // not before, after a failure
};

State                 g_state;
uint32_t              g_salt = 0; // this device's, for the roll: the one who leaves a chest cannot know it
std::vector<uint32_t> g_known;    // the player's own and the opened, the newest last
bool                  g_read = false;

double Now() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

uint32_t Random() {
    static std::random_device device; // not the game's own numbers, which a scripted run repeats
    return device();
}

std::filesystem::path File(const char *name) { return PathsSaveRoot() / ".." / name; }

void Write() {
    std::ofstream out(File("fallen-chests.txt"), std::ios::trunc);
    out << g_salt << '\n';
    for (const uint32_t id : g_known) {
        out << id << '\n';
    }
}

void Read() {
    if (std::exchange(g_read, true)) {
        return;
    }
    std::ifstream in(File("fallen-chests.txt"));
    in >> g_salt;
    for (uint32_t id = 0; in >> id;) {
        g_known.push_back(id);
    }
    if (g_salt == 0) {
        g_salt = Random() | 1U;
        Write();
    }
}

void Remember(uint32_t id) {
    std::erase(g_known, id);
    g_known.push_back(id);
    if (g_known.size() > kKnown) {
        g_known.erase(g_known.begin(), g_known.end() - static_cast<std::ptrdiff_t>(kKnown));
    }
    Write();
}

Floor Here() {
    const CSaveDataDungeon *dungeon = DngSaveDataDungeon;
    if (GetNowLoopNo() != LOOP_DUNGEON || dungeon == nullptr || dungeon->stage_id < 0 || dungeon->stage_id >= SAVE_DUNGEON_NUM) {
        return {};
    }
    return {dungeon->stage_id, dungeon->floor_id[dungeon->stage_id]};
}

// What may be thrown away or put in a Gift Capsule: ITEM_ATTRIBUTE_TRUSH says that, not that it is rubbish. So nothing of the story.
bool Common(const CDataCommon *common) {
    return common != nullptr && (common->attribute & ITEM_ATTRIBUTE_TRUSH) != 0 && (common->attribute & ITEM_ATTRIBUTE_UNIQUE) == 0;
}

// Things to use, eat, throw and make things from. Not what makes someone stronger for good: a copy of it costs nobody anything.
bool Plain(int item) {
    const CDataCommon *common = item > 0 ? GetCommonItemData(item) : nullptr;
    if (!Common(common)) {
        return false;
    }
    switch (item) {
        case ITEM_ID_FRUIT_OF_EDEN:
        case ITEM_ID_LEVEL_UP_POWDER:
        case ITEM_ID_POTATO_PIE:
        case ITEM_ID_WITCH_PARFAIT:
            return false;
        default:
            break;
    }
    return common->type == ITEM_DATA_GEORAMA_MATERIAL || common->type == ITEM_DATA_RECOVERY || common->type == ITEM_DATA_THROWING || common->type == ITEM_DATA_POWDER;
}

bool Rare(int item) {
    const CDataCommon *common = item > 0 ? GetCommonItemData(item) : nullptr;
    return Common(common) && item != ITEM_ID_FISHING_ROD && item != ITEM_ID_LURE_ROD &&
           common->type >= ITEM_DATA_MAX_MELEE && common->type <= ITEM_DATA_MONICA_BOOTS;
}

// A weapon new from its chest against the one in the same hand of the same character.
bool Fair(int item) {
    const int type = GetItemDataType(item);
    if (type > ITEM_DATA_MONICA_MAGIC) {
        return true; // clothes
    }
    CUserDataManager  *user = GetUserDataMan();
    const CDataWeapon *data = GetWeaponInfoData(item);
    const bool         monica = type >= ITEM_DATA_MONICA_MELEE;
    CHARA_DATA        *chara = user != nullptr ? user->GetCharaDataPtr(monica ? USER_CHARA_MONICA : USER_CHARA_MAX) : nullptr;
    if (data == nullptr || chara == nullptr) {
        return false;
    }
    const CGameDataUsed &own = chara->equip[type == ITEM_DATA_MAX_GUN || type == ITEM_DATA_MONICA_MAGIC ? CHARA_EQUIP_SUB : CHARA_EQUIP_MELEE];
    return own.used_type == USED_ITEM_TYPE_WEAPON && static_cast<float>(data->status[0]) <= static_cast<float>(own.data.weapon.status[0]) * kStronger;
}

// The finder's game decides, the same each time for the same chest.
int Contents(uint32_t id, int item, int rare) {
    uint32_t roll = id ^ g_salt;
    roll = (roll ^ (roll >> 16)) * 0x45D9F3BU;
    roll = (roll ^ (roll >> 16)) * 0x45D9F3BU;
    roll ^= roll >> 16;
    if (roll % kRareOne == 0 && Rare(rare) && Fair(rare)) {
        return rare;
    }
    return Plain(item) ? item : 0;
}

template <class T>
void Put(std::vector<uint8_t> &out, T value) {
    const auto *bytes = reinterpret_cast<const uint8_t *>(&value);
    out.insert(out.end(), bytes, bytes + sizeof value);
}

void Hear(const std::vector<uint8_t> &message) {
    if (message.empty()) {
        return;
    }
    if (g_state.talking == kFell && message[0] == kFell) {
        CT_LOG_INFO(Menu, "chests: one was left");
        g_state.left.reset();
        Release();
    } else if (g_state.talking == kChests && message[0] == kChests && message.size() >= 2) {
        const std::size_t count = std::min<std::size_t>(message[1], kMost);
        const bool        here = g_state.about == g_state.here && message.size() == 2 + (message[1] * kChestBytes);
        for (std::size_t i = 0; here && i < count; i++) {
            const uint8_t *at = message.data() + 2 + (i * kChestBytes);
            uint16_t       item = 0, rare = 0;
            Found          chest;
            std::memcpy(&chest.id, at, 4);
            std::memcpy(&item, at + 4, 2);
            std::memcpy(&rare, at + 6, 2);
            chest.item = Contents(chest.id, item, rare);
            chest.gold = at[8] == kOwnName && at[9] >= 1 && at[9] <= online::kOwnNames.size();
            chest.name = chest.gold ? online::kOwnNames[at[9] - 1U]
                                    : std::string(online::kDescribing[at[8] % online::kDescribing.size()]) + " " + online::kNamed[at[9] % online::kNamed.size()];
            if (chest.item != 0) {
                g_state.chests.push_back(std::move(chest));
            }
        }
        CT_LOG_INFO(Menu, "chests: {} here, {} to place", count, g_state.chests.size());
        Release();
    }
}

void Talk(uint8_t kind, const std::vector<uint8_t> &message, Floor about) {
    hub_link::Start(online::HubAddress(), message);
    g_state.talking = kind;
    g_state.about = about;
    g_state.since = g_state.beat = Now();
}

// A file "fallen-chests-test" in the run directory: a line "ITEM RARE" for each chest ("name WHO" before them says whose), in place of the hub's and before the player's feet.
// "fall" on the first line has the player fall four seconds later.
bool Pretend() {
    std::ifstream in(File("fallen-chests-test"));
    int           item = 0, rare = 0;
    bool          any = false;
    if (in.peek() == 'f') {
        std::string word;
        in >> word;
        any = true;
        g_state.fall = std::exchange(g_state.fell, true) ? 0 : 120;
    }
    std::string owner = "BRAVE TESTER";
    if ((in >> std::ws).peek() == 'n') {
        in >> owner >> owner;
    }
    for (uint32_t id = 1; in >> item >> rare; id++) {
        any = true;
        if (const int inside = Contents(id, item, rare); inside != 0 && g_state.chests.size() < kMost) { // more in one place overrun the game's own collision list
            g_state.chests.push_back({.id = id, .item = inside, .name = owner, .near = true});
        }
    }
    return any;
}

// The game puts boxes only on the floors that have a table for them: not a boss's.
bool HasBoxes() {
    return std::ranges::any_of(TreasureBoxMan->box, [](const CTreasureBox &box) { return box.state != TREASURE_BOX_STATE_NONE && (box.flags & TREASURE_BOX_FLAG_MIMIC) == 0; });
}

bool Stands(const Found &chest) {
    CTreasureBox &box = TreasureBoxMan->box[chest.slot];
    float         at[4];
    box.GetPosition(at);
    return box.state == TREASURE_BOX_STATE_UNOPENED && box.item[0] == chest.item && at[0] == chest.top[0] && at[2] == chest.top[2];
}

// One place looked at: true when the chest stands or never will.
bool Place(Found &chest, const float player[4]) {
    const auto slot = std::ranges::find_if(TreasureBoxMan->box, [](const CTreasureBox &box) { return box.state == TREASURE_BOX_STATE_NONE; });
    if (slot == std::end(TreasureBoxMan->box)) {
        return true;
    }
    float at[4] = {0.0f, 0.0f, 0.0f, 1.0f};
    if (chest.near) {
        std::copy_n(player, 3, at);
        at[chest.id % 2 == 0 ? 0 : 2] += 26.0f;
    } else if (!SearchMapFlatPosition(at, &AutoMapGen) || std::hypot(at[0] - player[0], at[2] - player[2]) < kFromPlayer || !TreasureBoxMan->CheckArea(at, 60.0f) || !CheckObjectPutArea(at)) {
        return false;
    }
    chest.slot = static_cast<int>(slot - std::begin(TreasureBoxMan->box));
    std::copy_n(at, 4, chest.top);
    chest.top[1] += 22.0f;
    const float turn = (static_cast<float>(Random() % 360U) / 180.0f - 1.0f) * std::numbers::pi_v<float>;
    TreasureBoxMan->PutTreasureBox(chest.slot, at, turn, 0x41, chest.item, 1, -1, 0); // 0x41: as the floor's own box with the map in it
    CT_LOG_INFO(Menu, "chests: item {} of {} at {:.0f} {:.0f} {:.0f}", chest.item, chest.name, at[0], at[1], at[2]);
    return true;
}

} // namespace

void Release() {
    if (std::exchange(g_state.talking, uint8_t{0}) != 0) {
        hub_link::Stop();
    }
}

void Watch() {
    const double now = Now();
    if (GetNowLoopNo() != LOOP_DUNGEON || !online::Enabled()) {
        Release(); // a chest that was left is told of in the next dungeon
        return;
    }
    if (g_state.talking != 0) {
        bool lost = false;
        for (const auto &message : hub_link::Receive(lost)) {
            Hear(message);
        }
        if (g_state.talking != 0 && (lost || now - g_state.since > kGiveUp)) {
            CT_LOG_INFO(Menu, "chests: no answer");
            Release();
            g_state.again = now + 60.0;
        } else if (g_state.talking != 0 && now - g_state.beat > 2.0) {
            g_state.beat = now;
            hub_link::Beat();
        }
        return;
    }
    if (now < g_state.again) {
        return;
    }
    if (g_state.left) {
        const Left          &left = *g_state.left;
        std::vector<uint8_t> message{kFell, kVersion, static_cast<uint8_t>(left.where.dungeon), static_cast<uint8_t>(left.where.floor)};
        Put(message, left.id);
        Put(message, static_cast<uint16_t>(left.item));
        Put(message, static_cast<uint16_t>(left.rare));
        const std::vector<uint8_t> key = thor_settings::OnlineKey();
        message.insert(message.end(), key.begin(), key.end());
        Talk(kFell, message, left.where);
    } else if (g_state.here.dungeon >= 0 && !g_state.asked) {
        g_state.asked = true;
        Read();
        std::vector<uint8_t> message{kChests, kVersion, static_cast<uint8_t>(g_state.here.dungeon), static_cast<uint8_t>(g_state.here.floor)};
        for (const uint32_t id : g_known) {
            Put(message, id);
        }
        Talk(kChests, message, g_state.here);
    }
}

void DungeonStarts() {
    g_state.here = {};
    g_state.chests.clear();
}

void Step(CScene *scene) {
    const CSphida *sphida = GetSphidaPtr();
    auto          *player = static_cast<CActionChara *>(scene->GetCharacter(0));
    if (player == nullptr || TreasureBoxMan == nullptr || (sphida != nullptr && sphida->play_flag != 0)) {
        return;
    }
    CBattleCharaInfo *info = GetBattleCharaInfo();
    if (info == nullptr || info->GetNowHp_i() <= 0) {
        return;
    }
    if (std::exchange(g_state.down, false)) {
        // The game may have begun the floor anew, with other boxes: what stood there and was not opened is put down again.
        for (Found &chest : g_state.chests) {
            if (chest.slot >= 0 && !Stands(chest)) {
                chest.slot = -1;
            }
        }
    }
    if (const Floor here = Here(); here != g_state.here) {
        g_state.here = here;
        g_state.chests.clear();
        g_state.tries = 0;
        Read();
        g_state.asked = true;
        g_state.settle = here.dungeon >= 0 ? kSettle : 0;
    }
    if (g_state.settle > 0) {
        g_state.settle--;
        if (HasBoxes()) {
            g_state.settle = 0;
            g_state.asked = Pretend();
        }
    }
    std::erase_if(g_state.chests, [&](Found &chest) {
        if (chest.slot < 0 || Stands(chest)) {
            return false;
        }
        Remember(chest.id);
        return true;
    });
    if (g_state.fall > 0 && --g_state.fall == 0) {
        info->SetHpRate(0.0f);
    }
    const auto next = std::ranges::find_if(g_state.chests, [](const Found &chest) { return chest.slot < 0; });
    if (next != g_state.chests.end()) {
        const bool done = Place(*next, player->position);
        if (done || ++g_state.tries >= kTries) {
            g_state.tries = 0;
            if (next->slot < 0) {
                g_state.chests.erase(next); // no room
            }
        }
    }
}

void Fell() {
    CUserDataManager *user = GetUserDataMan();
    CBattleCharaInfo *info = GetBattleCharaInfo();
    const Floor       here = Here();
    if (std::exchange(g_state.down, true) || user == nullptr || info == nullptr || !online::Enabled() || here.dungeon < 0 || TreasureBoxMan == nullptr || !HasBoxes() ||
        (info->chr_no != USER_CHARA_MAX && info->chr_no != USER_CHARA_MONICA)) {
        return;
    }
    std::vector<int> plain, rare;
    const auto       Look = [&](const CGameDataUsed &used) {
        if (used.used_type != USED_ITEM_TYPE_NONE && Plain(used.item_no)) {
            plain.push_back(used.item_no);
        } else if (used.used_type != USED_ITEM_TYPE_NONE && Rare(used.item_no)) {
            rare.push_back(used.item_no);
        }
    };
    std::ranges::for_each(user->used_data, Look);
    for (const CHARA_DATA &chara : user->chara_data) {
        std::ranges::for_each(chara.active_item, Look);
        std::ranges::for_each(chara.equip, Look);
    }
    if (plain.empty()) {
        return;
    }
    Read();
    Left left{.where = here, .id = Random() | 1U, .item = plain[Random() % plain.size()], .rare = rare.empty() ? 0 : rare[Random() % rare.size()]};
    Remember(left.id); // never the player's own
    CT_LOG_INFO(Menu, "chests: fell on {}:{}, leaves {} or {}", here.dungeon, here.floor, left.item, left.rare);
    g_state.left = left;
}

void DrawNames(CScene *scene) {
    const auto *player = static_cast<CActionChara *>(scene->GetCharacter(0));
    if (player == nullptr) {
        return;
    }
    std::vector<online::Label> labels;
    for (const Found &chest : g_state.chests) {
        if (chest.slot < 0 || std::hypot(chest.top[0] - player->position[0], chest.top[2] - player->position[2]) > kNameWithin) {
            continue;
        }
        online::Label label{.name = chest.name, .gold = chest.gold, .key = 0x4348455354ULL + (static_cast<uint64_t>(chest.slot) * 2)};
        std::copy_n(chest.top, 4, label.top);
        if (online::Place(label)) {
            labels.push_back(std::move(label));
        }
    }
    online::Arrange(labels);
    for (const online::Label &label : labels) {
        online::DrawLabel(label);
    }
}

} // namespace fallen_chests
