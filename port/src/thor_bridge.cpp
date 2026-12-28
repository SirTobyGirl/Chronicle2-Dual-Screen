#include "thor_bridge.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <format>
#include <map>
#include <set>

#include "actionchara.hpp"
#include "automap.hpp"
#include "character.hpp"
#include "collision.hpp"
#include "dng_event.hpp"
#include "dng_main.hpp"
#include "editloop.hpp"
#include "editmap.hpp"
#include "editparts.hpp"
#include "editriver.hpp"
#include "funcpoint.hpp"
#include "gamedata.hpp"
#include "inventmn.hpp"
#include "log/log.hpp"
#include "mainloop.hpp"
#include "map.hpp"
#include "mapload.hpp"
#include "mapparts.hpp"
#include "mapselect.hpp"
#include "menumain.hpp"
#include "menusys.hpp"
#include "mglib.hpp"
#include "nd_meswin.hpp"
#include "npccfg.hpp"
#include "object/world/georama_camera.hpp"
#include "padcontrol.hpp"
#include "savedatadungeon.hpp"
#include "scenesnd.hpp"
#include "sphida.hpp"
#include "subgame.hpp"
#include "sysmes.hpp"
#include "thor_mapbake.hpp"
#include "userdata.hpp"
#include "villagermngr.hpp"

// Retail's text-code converter (menucommon.cpp), which the pause menu runs a map's title through.
void ConvertFontCode(char *source, char *destination);

namespace thor {

namespace {

Snapshot::ActiveSlot Describe(CGameDataUsed *item) {
    Snapshot::ActiveSlot slot;
    if (item == nullptr || item->item_no <= 0) {
        return slot;
    }
    slot.filled = true;
    slot.item_no = item->item_no;
    slot.count = item->GetNum();
    slot.spectrum_of = item->GetSpectolNo(); // retail's menu draws a synthsphere as its source item (DrawOneItem)
    if (const char *name = item->GetName(ITEM_NAME_TYPE_PLAIN)) {
        slot.name = name; // the game's own text; plain ASCII in the English game
    }
    return slot;
}

CGameDataUsed *PlaceItem(Place place) {
    if (place.active) {
        CBattleCharaInfo *chara = GetBattleCharaInfo();
        return place.index >= 0 && place.index < 3 && chara != nullptr ? chara->GetActiveItemInfo(place.index) : nullptr;
    }
    CUserDataManager *user = GetUserDataMan();
    if (user == nullptr || place.index < 0 || place.index >= GetNowBagMax(ITEM_BOARD_MAIN)) {
        return nullptr;
    }
    return user->GetUsedDataPtr(place.index);
}

const char *LoopName(int loop) {
    switch (loop) {
        case LOOP_DUNGEON:
            return "DUNGEON";
        default:
            return "TOWN / OTHER";
    }
}

} // namespace

Snapshot ReadSnapshot() {
    Snapshot snapshot;
    snapshot.loop = GetNowLoopNo();
    snapshot.loop_name = LoopName(snapshot.loop);
    if (snapshot.loop != LOOP_DUNGEON) {
        return snapshot;
    }
    snapshot.dungeon = DngStatus.dungeon_no;
    if (DngSaveDataDungeon != nullptr && snapshot.dungeon >= 0 && snapshot.dungeon < SAVE_DUNGEON_NUM) {
        snapshot.floor = DngSaveDataDungeon->floor_id[snapshot.dungeon];
    }
    if (CUserDataManager *user = GetUserDataMan()) {
        snapshot.character = user->GetActiveChrNo();
    }
    if (CBattleCharaInfo *chara = GetBattleCharaInfo()) {
        snapshot.hp = chara->GetNowHp_i();
        snapshot.max_hp = chara->GetMaxHp_i();
        for (int i = 0; i < 2; i++) {
            const Snapshot::ActiveSlot held = Describe(chara->GetEquipTablePtr(i));
            Snapshot::Weapon          &weapon = snapshot.weapon[i];
            weapon.filled = held.filled;
            weapon.item_no = held.item_no;
            weapon.name = held.name;
            if (held.filled) {
                int whp[2] = {0, 0};
                int abs[2] = {0, 0};
                chara->GetNowWhp(i, whp);
                chara->GetNowAbs(i, abs);
                weapon.whp = whp[0];
                weapon.whp_max = whp[1];
                weapon.abs = abs[0];
                weapon.abs_max = abs[1];
            }
        }
    }
    for (int i = 0; i < 3; i++) {
        snapshot.active[i] = Describe(PlaceItem({true, i}));
    }
    const int bag_size = GetNowBagMax(ITEM_BOARD_MAIN);
    snapshot.bag.reserve(bag_size > 0 ? bag_size : 0);
    for (int i = 0; i < bag_size; i++) {
        snapshot.bag.push_back(Describe(PlaceItem({false, i})));
    }
    snapshot.selected = DngStatus.active_item;
    snapshot.valid = true;
    return snapshot;
}

Vitals ReadVitals() {
    Vitals            vitals;
    const int         loop = GetNowLoopNo();
    CUserDataManager *user = GetUserDataMan();
    if (user == nullptr || (loop != LOOP_DUNGEON && loop != LOOP_EDIT)) {
        return vitals;
    }
    vitals.form = user->GetActiveChrNo();
    CBattleCharaInfo *chara = loop == LOOP_DUNGEON ? GetBattleCharaInfo() : nullptr;
    if (chara == nullptr) {
        return vitals;
    }
    vitals.fighting = true;
    vitals.hp = chara->GetNowHp_i();
    vitals.max_hp = chara->GetMaxHp_i();
    for (int i = 0; i < 2; i++) {
        const CGameDataUsed *held = chara->GetEquipTablePtr(i);
        if (held != nullptr && held->item_no != 0) {
            int whp[2] = {0, 0};
            chara->GetNowWhp(i, whp);
            vitals.whp[i] = whp[0];
            vitals.max_whp[i] = whp[1];
        }
    }
    return vitals;
}

namespace {
struct RawSymbol {
    float x, z;
    int   symbol;
};

std::vector<RawSymbol> *g_capture = nullptr;
} // namespace

bool CaptureSymbol(const float *position, int symbol) {
    if (g_capture == nullptr) {
        return false;
    }
    if (position != nullptr) {
        g_capture->push_back({position[0], position[2], symbol});
    }
    return true;
}

MapSnapshot ReadMap() {
    MapSnapshot map;
    if (!InDungeon() || BattleAreaScene == nullptr || MainChara__2 == nullptr || BattleAreaScene->boss_map != 0) {
        return map;
    }
    const auto  cells = AutoMapGen.GridCells();
    const int   w = AutoMapGen.grid_w;
    const int   h = AutoMapGen.grid_h;
    const float cell_w = AutoMapGen.cell_w;
    const float cell_d = AutoMapGen.cell_d;
    if (cells.empty() || w <= 0 || h <= 0 || static_cast<int>(cells.size()) < w * h || !(cell_w > 0.0f) || !(cell_d > 0.0f) ||
        !AutoMapGen.minimap_enable) {
        return map;
    }
    map.width = w;
    map.height = h;
    map.cells.resize(static_cast<size_t>(w) * h);
    for (int i = 0; i < w * h; i++) {
        const CAutoMapParts &in = cells[i];
        MapSnapshot::Cell   &out = map.cells[i];
        if (in.kind & AUTOMAP_KIND_HEALING) {
            out.kind = MapSnapshot::Healing;
        } else if (in.kind & AUTOMAP_KIND_ROAD_END) {
            out.kind = MapSnapshot::Way;
        } else if (in.kind & AUTOMAP_KIND_DOOR) {
            out.kind = MapSnapshot::Door;
        } else if (in.kind & (AUTOMAP_KIND_ROOM | AUTOMAP_KIND_ROOM_ALT | AUTOMAP_KIND_ENTRANCE | AUTOMAP_KIND_STEP | AUTOMAP_KIND_PART)) {
            out.kind = MapSnapshot::Room;
        } else if (in.kind & AUTOMAP_KIND_ROAD) {
            out.kind = MapSnapshot::Corridor;
        }
        out.walls = static_cast<uint8_t>(((in.wall & AUTOMAP_WALL_NEG_X) ? 1 : 0) | ((in.wall & AUTOMAP_WALL_NEG_Z) ? 2 : 0) |
                                         ((in.wall & AUTOMAP_WALL_POS_X) ? 4 : 0) | ((in.wall & AUTOMAP_WALL_POS_Z) ? 8 : 0));
        out.seen = in.visible != 0;
        out.hidden = (in.attr & AUTOMAP_ATTR_HIDE) != 0;
    }
    map.cell_w = cell_w;
    map.cell_d = cell_d;
    map.dimmed_unseen = (BattleAreaScene->minimap_reveal & MINIMAP_REVEAL_ROOMS) != 0;
    map.player_x = MainChara__2->position[0] / cell_w;
    map.player_z = MainChara__2->position[2] / cell_d;
    // Ask the game's own symbol sources what the mini map would draw (monsters in range, boxes, the geostone), taking
    // their positions instead of drawing them. The crystal item lifts the "must be explored" rule.
    std::vector<RawSymbol> raw;
    g_capture = &raw;
    GeoStone.DrawMiniMapSymbol(&AutoMapGen.mini_map);
    ActiveMonster->DrawMiniMapSymbol(&AutoMapGen.mini_map);
    TreasureBoxMan->DrawMiniMapSymbol(&AutoMapGen.mini_map);
    RandomCircle.DrawSymbol(&AutoMapGen.mini_map);
    g_capture = nullptr;
    const bool all = (BattleAreaScene->minimap_reveal & MINIMAP_REVEAL_SYMBOLS) != 0;
    for (const RawSymbol &r : raw) {
        MapSnapshot::Symbol out;
        switch (r.symbol) {
            case MINIMAP_SYMBOL_MONSTER:
                out.kind = MapSnapshot::Symbol::Monster;
                break;
            case MINIMAP_SYMBOL_MONSTER_BLINK:
                out.kind = MapSnapshot::Symbol::MonsterBlink;
                break;
            case MINIMAP_SYMBOL_TREASURE_BOX:
                out.kind = MapSnapshot::Symbol::Treasure;
                break;
            case MINIMAP_SYMBOL_RANDOM_CIRCLE:
                out.kind = MapSnapshot::Symbol::Circle;
                break;
            case MINIMAP_SYMBOL_GEOSTONE:
                out.kind = MapSnapshot::Symbol::Geostone;
                break;
            default:
                continue;
        }
        out.x = r.x / cell_w;
        out.z = r.z / cell_d;
        const int  cx = static_cast<int>(std::floor(out.x + 0.5f));
        const int  cz = static_cast<int>(std::floor(out.z + 0.5f));
        const bool inside = cx >= 0 && cz >= 0 && cx < w && cz < h;
        if (!all && !(inside && map.cells[static_cast<size_t>(cz) * w + cx].seen)) {
            continue;
        }
        map.symbols.push_back(out);
    }
    map.valid = true;
    return map;
}

namespace {

int g_newest_sphere = -1; // the bag place Spectrumizing filled last

CGameDataUsed *WeaponPtr(WeaponRef ref) {
    if (ref.equipped) {
        CBattleCharaInfo *chara = GetBattleCharaInfo();
        return ref.index >= 0 && ref.index < 2 && chara != nullptr ? chara->GetEquipTablePtr(ref.index) : nullptr;
    }
    return PlaceItem({false, ref.index});
}

bool IsFusableWeapon(CGameDataUsed *item) {
    return item != nullptr && item->item_no > 0 && item->used_type == USED_ITEM_TYPE_WEAPON && !item->IsFishingRod();
}

bool IsSphere(CGameDataUsed *item) { return item != nullptr && item->item_no > 0 && item->item_type == ITEM_DATA_SPECTOL; }

// Retail's tests for offering Spectrumize on an item (the item menu's command list), and the count limit it sets.
int SpectrumLimit(CGameDataUsed *item) {
    int limit = std::min(item->GetNum(), 100);
    if (item->item_type == 0x13) {
        limit = 1;
    }
    return std::max(limit, 1);
}

bool SpectrumAllowed(CGameDataUsed *item) {
    if (item == nullptr || item->item_no <= 0 || !item->IsSpectolTrans() || item->IsTrush() == 0 || IsDispTrushCommand(item) == 0 ||
        CheckFishingWeapon(item) == 1) {
        return false;
    }
    // (Splitting a stack needs a free place for the new synthsphere; Spectrumize checks that when it runs.)
    return true;
}

} // namespace

static std::string WeaponName(int item_no) {
    const char *name = GetItemMessage(item_no);
    return name != nullptr ? name : "?";
}

// The branches beyond a weapon: each weapon it can become and, under it, the ones after that (two tiers ahead).
static std::vector<std::string> LeadsFrom(CDataWeapon *target) {
    std::vector<std::string> lines;
    for (int i = 0; i < 3; i++) {
        CDataWeapon *next = GetWeaponInfoData(target->buildup_weapon[i]);
        if (next == nullptr) {
            continue;
        }
        std::string line = WeaponName(target->buildup_weapon[i]);
        std::string later;
        for (int k = 0; k < 3; k++) {
            if (GetWeaponInfoData(next->buildup_weapon[k]) != nullptr) {
                later += (later.empty() ? "" : ", ") + WeaponName(next->buildup_weapon[k]);
            }
        }
        if (!later.empty()) {
            line += " > " + later;
        }
        lines.push_back(std::move(line));
    }
    return lines;
}

// What the weapon can be built up into, and how near it is (retail's IsBuildUp test, with the figures kept).
static void FillBuilds(CGameDataUsed *item, WeaponCard &card) {
    CDataWeapon *info = GetWeaponInfoData(item->item_no);
    if (info == nullptr) {
        return;
    }
    const WEAPON_USED &weapon = item->data.weapon;
    card.have[0] = weapon.status[WEAPON_STAT_ATTACK];
    for (int i = 0; i < 8; i++) {
        card.have[i + 1] = weapon.attribute[i];
    }
    for (int i = 0; i < 3; i++) {
        CDataWeapon *target = GetWeaponInfoData(info->buildup_weapon[i]);
        if (target == nullptr) {
            continue;
        }
        BuildOption option;
        option.item_no = info->buildup_weapon[i];
        if (const char *name = GetItemMessage(option.item_no)) {
            option.name = name;
        }
        option.need[0] = 0.9f * target->status[WEAPON_STAT_ATTACK];
        for (int k = 0; k < 8; k++) {
            option.need[k + 1] = 0.9f * target->attribute[k];
        }
        option.stats_ok = true;
        for (int k = 0; k < 9; k++) {
            option.stats_ok = option.stats_ok && card.have[k] >= option.need[k];
        }
        option.monsters_ok = CheckBuildUpMonsterCondition(target) != 0;
        option.leads = LeadsFrom(target);
        card.builds.push_back(std::move(option));
    }
}

WeaponsSnapshot ReadWeapons() {
    WeaponsSnapshot   out;
    CUserDataManager *user = GetUserDataMan();
    if (!InDungeon() || user == nullptr || GetBattleCharaInfo() == nullptr) {
        return out;
    }
    out.character = user->GetActiveChrNo();
    out.valid = true;
    auto Card = [&](WeaponRef ref, CGameDataUsed *item) {
        WeaponCard card;
        card.ref = ref;
        card.item_no = item->item_no;
        if (const char *name = item->GetName(ITEM_NAME_TYPE_PLAIN)) {
            card.name = name;
        }
        card.level = item->GetLevel();
        card.whp = static_cast<int>(item->data.weapon.whp.now);
        card.whp_max = static_cast<int>(item->data.weapon.whp.max);
        card.abs = static_cast<int>(item->data.weapon.abs.now);
        card.abs_max = static_cast<int>(item->data.weapon.abs.max);
        card.points_left = item->RemainFusion();
        item->GetStatusParam(card.param);
        FillBuilds(item, card);
        return card;
    };
    for (int i = 0; i < 2; i++) {
        CGameDataUsed *held = WeaponPtr({true, i});
        if (IsFusableWeapon(held)) {
            out.weapons.push_back(Card({true, i}, held));
        }
    }
    const int bag_size = GetNowBagMax(ITEM_BOARD_MAIN);
    for (int i = 0; i < bag_size; i++) {
        CGameDataUsed *item = PlaceItem({false, i});
        if (item == nullptr || item->item_no <= 0) {
            continue;
        }
        if (IsFusableWeapon(item) && IsItemtypeWhoisEquip(item->item_no, nullptr) == out.character) {
            out.weapons.push_back(Card({false, i}, item));
        }
        if (IsSphere(item)) {
            SphereCard sphere;
            sphere.bag = i;
            sphere.item_no = item->item_no;
            if (const char *name = item->GetName(ITEM_NAME_TYPE_PLAIN)) {
                sphere.name = name;
            }
            sphere.cost = item->data.attach.spectol_value;
            sphere.count = item->GetNum();
            item->GetStatusParam(sphere.param);
            sphere.newest = i == g_newest_sphere;
            sphere.spectrum_of = item->GetSpectolNo();
            out.spheres.push_back(sphere);
            continue; // it cannot be Spectrumized again
        }
        SpectrumCard card;
        card.bag = i;
        card.item_no = item->item_no;
        if (const char *name = item->GetName(ITEM_NAME_TYPE_PLAIN)) {
            card.name = name;
        }
        card.count = item->GetNum();
        card.limit = SpectrumLimit(item);
        card.allowed = SpectrumAllowed(item);
        out.items.push_back(card);
    }
    // The newest synthsphere first.
    std::stable_partition(out.spheres.begin(), out.spheres.end(), [](const SphereCard &s) { return s.newest; });
    return out;
}

bool PreviewFuse(WeaponRef weapon, int sphere_bag, int16_t delta[10], std::string &reason) {
    CGameDataUsed *target = WeaponPtr(weapon);
    CGameDataUsed *sphere = PlaceItem({false, sphere_bag});
    if (!IsFusableWeapon(target) || !IsSphere(sphere)) {
        reason = "THAT CANNOT BE SYNTHESIZED";
        return false;
    }
    const int need = sphere->data.attach.spectol_value;
    if (target->RemainFusion() < need) {
        reason = "NOT ENOUGH SYNTHESIS POINTS";
        return false;
    }
    CGameDataUsed trial;
    trial.CopyGameData(target);
    CGameDataUsed part;
    part.CopyGameData(sphere);
    int16_t before[10] = {};
    int16_t after[10] = {};
    trial.GetStatusParam(before);
    AfterSpectolFusion(&trial, &part);
    trial.GetStatusParam(after);
    for (int i = 0; i < 10; i++) {
        delta[i] = static_cast<int16_t>(after[i] - before[i]);
    }
    return true;
}

bool FuseSphere(WeaponRef weapon, int sphere_bag) {
    int16_t     delta[10];
    std::string reason;
    if (!CanAct() || !PreviewFuse(weapon, sphere_bag, delta, reason)) {
        CT_LOG_INFO(Menu, "thor: synthesis refused ({})", reason.empty() ? "not in play" : reason);
        return false;
    }
    CGameDataUsed *target = WeaponPtr(weapon);
    CGameDataUsed *sphere = PlaceItem({false, sphere_bag});
    CGameDataUsed  part;
    part.CopyGameData(sphere);
    AfterSpectolFusion(target, &part);
    sphere->DeleteNum(1);
    CheckEnableHaveItemNum();
    CT_LOG_INFO(Menu, "thor: fused sphere {} into {}", part.item_no, target->item_no);
    return true;
}

bool BuildUpWeapon(WeaponRef weapon, int option) {
    CGameDataUsed *item = WeaponPtr(weapon);
    if (!CanAct() || !IsFusableWeapon(item)) {
        CT_LOG_INFO(Menu, "thor: build up refused (not in play)");
        return false;
    }
    WeaponCard card;
    FillBuilds(item, card);
    if (option < 0 || option >= static_cast<int>(card.builds.size()) || !card.builds[option].stats_ok || !card.builds[option].monsters_ok) {
        CT_LOG_INFO(Menu, "thor: build up refused (conditions not met)");
        return false;
    }
    const int old_no = item->item_no;
    BuildUpWeaponTrans(item, card.builds[option].item_no);
    CT_LOG_INFO(Menu, "thor: built weapon {} up into {}", old_no, item->item_no);
    return true;
}

bool Spectrumize(int bag, int count) {
    CGameDataUsed *item = PlaceItem({false, bag});
    if (!CanAct() || !SpectrumAllowed(item) || count < 1 || count > SpectrumLimit(item)) {
        CT_LOG_INFO(Menu, "thor: spectrumize refused");
        return false;
    }
    CUserDataManager *user = GetUserDataMan();
    int               target = bag;
    if (count != item->GetNum()) {
        target = user->SearchSpaceUsedData();
        if (target < 0 || target >= GetNowBagMax(ITEM_BOARD_MAIN)) {
            CT_LOG_INFO(Menu, "thor: spectrumize refused (no free place)");
            return false;
        }
    }
    CGameDataUsed before;
    before.CopyGameData(item);
    if (before.used_type == USED_ITEM_TYPE_ITEM) {
        before.data.item.num = static_cast<s16>(count);
    } else if (before.used_type == USED_ITEM_TYPE_ATTACH) {
        before.data.attach.num = static_cast<s16>(count);
    }
    const int item_no = item->item_no;
    item->DeleteNum(count);
    before.ToSpectolTrans(PlaceItem({false, target}), -1);
    g_newest_sphere = target;
    CheckEnableHaveItemNum();
    CT_LOG_INFO(Menu, "thor: spectrumized {} x{} into bag place {}", item_no, count, target);
    return true;
}

namespace {

// A baked model's triangles, put into the world with the matrix, appended as textured triangles.
void EmitBaked(std::vector<TownModel::Tri> &out, const mapbake::Model &model, const float m[12], const mapbake::Placement &placed = {}) {
    for (size_t i = 0; i + 2 < model.verts.size(); i += 3) {
        TownModel::Tri tri;
        float          p[3][3];
        for (int k = 0; k < 3; k++) {
            const mapbake::Vertex &v = model.verts[i + static_cast<size_t>(k)];
            mapbake::Transform(m, v.x, v.y, v.z, p[k]);
            tri.v[k * 3] = p[k][0];
            tri.v[k * 3 + 1] = p[k][1];
            tri.v[k * 3 + 2] = p[k][2];
            tri.uv[k * 2] = v.u;
            tri.uv[k * 2 + 1] = v.v;
            tri.texture = v.texture;
        }
        const float ax = p[1][0] - p[0][0], ay = p[1][1] - p[0][1], az = p[1][2] - p[0][2];
        const float bx = p[2][0] - p[0][0], by = p[2][1] - p[0][1], bz = p[2][2] - p[0][2];
        const float nx = ay * bz - az * by, ny = az * bx - ax * bz, nz = ax * by - ay * bx;
        const float length = std::sqrt(nx * nx + ny * ny + nz * nz);
        const float up = length > 1.0e-6f ? std::fabs(ny) / length : 1.0f;
        tri.wall = up < 0.5f;
        tri.shade = static_cast<uint8_t>(std::clamp(150.0f + 105.0f * up, 0.0f, 255.0f));
        if (tri.texture < 0) {
            tri.tinted = true; // a face with no picture: plain stone
            tri.rgb[0] = 0x8A, tri.rgb[1] = 0x80, tri.rgb[2] = 0x70;
        } else if (const int paint = model.verts[i].paint; paint >= 0) {
            const mapbake::Paint &made = model.paints[static_cast<size_t>(paint)];
            const bool            painted = made.colour >= 0 && made.colour < 4 && placed.paint[made.colour][3] > 0.0f;
            const float          *colour = painted ? placed.paint[made.colour] : made.rgb;
            tri.tinted = true;
            for (int c = 0; c < 3; c++) {
                tri.rgb[c] = static_cast<uint8_t>(std::clamp(colour[c], 0.0f, 1.0f) * 255.0f);
            }
        }
        if (placed.look == mapbake::Placement::River) {
            constexpr float kBank = -5.0f; // deeper than this in the model it is under water
            if (model.verts[i].y < kBank && model.verts[i + 1].y < kBank && model.verts[i + 2].y < kBank) {
                tri.texture = -1;
                tri.tinted = tri.water = true;
                tri.rgb[0] = 0x38, tri.rgb[1] = 0x74, tri.rgb[2] = 0xA8;
            }
        } else if (placed.look != mapbake::Placement::Plain) {
            const bool fits = placed.look == mapbake::Placement::Fits;
            tri.tinted = true;
            tri.rgb[0] = fits ? 0x90 : 0xFF, tri.rgb[1] = fits ? 0xC8 : 0x60, tri.rgb[2] = fits ? 0xFF : 0x60;
        }
        out.push_back(tri);
    }
}

// Rotation by euler angles as the scene files use them (Rz * Ry * Rx), 3x4.
void EulerRotation(float rx, float ry, float rz, float out[12]) {
    const float cx = std::cos(rx), sx = std::sin(rx), cy = std::cos(ry), sy = std::sin(ry), cz = std::cos(rz), sz = std::sin(rz);
    const float m[12] = {cz * cy, cz * sy * sx - sz * cx, cz * sy * cx + sz * sx, 0, sz * cy, sz * sy * sx + cz * cx, sz * sy * cx - cz * sx, 0,
                         -sy, cy * sx, cy * cx, 0};
    std::memcpy(out, m, sizeof m);
}

// The baked model as the town view's triangles: the fixed pieces once, the turning ones remade each call.
void ApplyBaked(TownModel &model, const std::shared_ptr<const mapbake::Baked> &baked) {
    model.baked = baked;
    model.tris.clear();
    for (const mapbake::Placement &placement : baked->placements) {
        for (const mapbake::Instance &instance : baked->parts[static_cast<size_t>(placement.part)].instances) {
            if (instance.spinner >= 0) {
                continue;
            }
            float m[12];
            mapbake::Multiply(placement.m, instance.m, m);
            EmitBaked(model.tris, baked->models[static_cast<size_t>(instance.model)], m);
        }
    }
    model.fixed_tris = model.scenery_tris = model.tris.size();
    model.built.clear();
    float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
    for (const TownModel::Tri &t : model.tris) {
        for (int k = 0; k < 3; k++) {
            for (int a = 0; a < 3; a++) {
                lo[a] = std::min(lo[a], t.v[k * 3 + a]);
                hi[a] = std::max(hi[a], t.v[k * 3 + a]);
            }
        }
    }
    for (int a = 0; a < 3; a++) {
        model.min[a] = lo[a] < hi[a] ? lo[a] : 0.0f;
        model.max[a] = lo[a] < hi[a] ? hi[a] : 0.0f;
    }
    model.valid = !model.tris.empty();
    CT_LOG_INFO(Menu, "thor: town view uses the baked model of {} ({} triangles)", baked->map, model.fixed_tris);
}

void AppendSpinners(TownModel &model) {
    // Game ticks since the map was drawn first, counted at the game's own rate (60 a second over the frames per tick).
    static auto  last = std::chrono::steady_clock::now();
    static float ticks = 0.0f;
    const auto   now = std::chrono::steady_clock::now();
    ticks += std::min(0.25f, std::chrono::duration<float>(now - last).count()) * 60.0f / static_cast<float>(std::max(1, mgFrameRate));
    last = now;
    model.tris.resize(model.fixed_tris);
    const auto &baked = model.baked;
    const auto  AppendTurning = [&](const mapbake::Placement &placement) {
        for (const mapbake::Instance &instance : baked->parts[static_cast<size_t>(placement.part)].instances) {
            if (instance.spinner < 0) {
                continue;
            }
            const mapbake::Spinner &spin = baked->spinners[static_cast<size_t>(instance.spinner)];
            float                   angles[3], turn[12];
            spin.Angles(ticks, angles);
            EulerRotation(angles[0], angles[1], angles[2], turn);
            float local[12], world[12];
            mapbake::Multiply(instance.m, turn, local);
            mapbake::Multiply(placement.m, local, world);
            EmitBaked(model.tris, baked->models[static_cast<size_t>(instance.model)], world, placement);
        }
    };
    std::for_each(baked->placements.begin(), baked->placements.end(), AppendTurning);
    std::for_each(model.built.begin(), model.built.end(), AppendTurning);
}

// The town the player builds, as its slots stand now (a peek: nothing of the game's is stepped or changed).
bool IsBuiltTown(CMap *map) {
    auto *town = dynamic_cast<CEditMap *>(map);
    return town != nullptr && town->edit_parts != nullptr &&
           std::any_of(town->edit_parts, town->edit_parts + town->edit_parts_max, [](const CEditParts &part) { return part.name[0] != 0 && part.state != EDIT_PARTS_STATE_NONE; });
}

bool PlacementOf(const mapbake::Baked &baked, const char *part, const float *position, const float *rotation, const float *scale, mapbake::Placement &out) {
    out.part = part != nullptr ? baked.PartIndex(part) : -1;
    if (out.part < 0) {
        return false;
    }
    EulerRotation(rotation[0], rotation[1], rotation[2], out.m);
    for (int row = 0; row < 3; row++) {
        for (int column = 0; column < 3; column++) {
            out.m[row * 4 + column] *= scale[column];
        }
        out.m[row * 4 + 3] = position[row];
    }
    return true;
}

// The river's cells, each of four quarters. The game sinks them and cuts the ground open above; here they
// are pressed flat and laid just over the ground, which from above is the same picture.
void ReadRiver(CEditMap &town, const mapbake::Baked &baked, std::vector<mapbake::Placement> &out) {
    constexpr float kFlat = 0.04f, kLift = 5.0f;
    const auto      Lay = [&](CMapParts *parts, const float turn[3][3], float x, float y, float z) {
        mapbake::Placement placement;
        placement.look = mapbake::Placement::River;
        placement.part = parts != nullptr ? baked.PartIndex(parts->name) : -1;
        if (placement.part < 0) {
            return;
        }
        for (int row = 0; row < 3; row++) {
            for (int column = 0; column < 3; column++) {
                placement.m[row * 4 + column] = turn[row][column] * (row == 1 ? kFlat : 1.0f);
            }
        }
        placement.m[3] = x, placement.m[7] = y + kLift, placement.m[11] = z;
        out.push_back(placement);
    };
    for (int g = 0; g < town.grid_max && g < EDIT_MAP_GRID_MAX; g++) {
        CEditGrid *grid = town.grid[g];
        if (grid == nullptr || grid->data == nullptr) {
            continue;
        }
        for (int gx = 0; gx < grid->num_x; gx++) {
            for (int gz = 0; gz < grid->num_z; gz++) {
                const CGridData *cell = grid->Get(gx, gz);
                if (cell == nullptr || cell->river == 0) {
                    continue;
                }
                const float x = grid->origin[0] + grid->step_x * (static_cast<float>(gx) + 0.5f);
                const float z = grid->origin[2] + grid->step_z * (static_cast<float>(gz) + 0.5f);
                for (int c = 0; c < EDIT_GRID_CORNER_MAX; c++) {
                    if (cell->piece[c] < 0 || cell->piece[c] >= EDIT_MAP_RIVER_PARTS_MAX || cell->rot[c] < 0 || cell->rot[c] >= EDIT_GRID_ROT_MAX) {
                        continue;
                    }
                    float turn[3][3];
                    for (int row = 0; row < 3; row++) {
                        for (int column = 0; column < 3; column++) {
                            turn[row][column] = grid->rot[cell->rot[c]][column][row]; // the game keeps a matrix's axes as its rows
                        }
                    }
                    Lay(town.river_parts[cell->piece[c]], turn, x + (c == 1 || c == 2 ? 0.25f : -0.25f) * grid->step_x, grid->origin[1],
                        z + (c >= 2 ? 0.25f : -0.25f) * grid->step_z);
                }
            }
        }
    }
}

void ApplyBuiltTown(TownModel &model, CEditMap &town) {
    const mapbake::Baked &baked = *model.baked;
    static std::vector<mapbake::Placement> now;
    now.clear();
    for (int i = 0; i < town.edit_parts_max; i++) {
        CEditParts &part = town.edit_parts[i];
        if (part.name[0] == 0 || part.state != EDIT_PARTS_STATE_PLACED || part.info == nullptr) {
            continue;
        }
        float              position[4], rotation[4], scale[4];
        mapbake::Placement placement;
        part.GetPosition(position);
        part.GetRotation(rotation);
        part.GetScale(scale);
        if (PlacementOf(baked, part.info->parts_name, position, rotation, scale, placement)) {
            for (int c = 0; c < std::min<int>(part.color_num, MAP_PARTS_COLOR_MAX); c++) {
                std::copy_n(part.color[c], 4, placement.paint[c]);
            }
            now.push_back(placement);
        }
    }
    ReadRiver(town, baked, now);
    PortEditHeld held;
    if (IsEditMode() != 0 && PortEditHeldParts(held)) {
        CEditPartsInfo    *info = town.GetePartsInfoAtID(held.info_id);
        const float        rotation[3] = {0.0f, held.angle, 0.0f}, scale[3] = {1.0f, 1.0f, 1.0f};
        mapbake::Placement placement;
        if (info != nullptr && (info->attr & EDIT_PARTS_ATR_RIVER) == 0 && PlacementOf(baked, info->parts_name, held.position, rotation, scale, placement)) {
            placement.look = held.fits ? mapbake::Placement::Fits : mapbake::Placement::Refused;
            now.push_back(placement);
        }
    }
    // Only what changed is made again: the pieces before the first difference keep their triangles.
    size_t same = 0;
    while (same < now.size() && same < model.built.size() && now[same] == model.built[same]) {
        same++;
    }
    if (same == now.size() && same == model.built.size()) {
        return;
    }
    static std::vector<size_t> ends; // after each piece, the count of triangles
    ends.resize(same);
    model.tris.resize(same > 0 ? ends[same - 1] : model.scenery_tris);
    for (size_t i = same; i < now.size(); i++) {
        for (const mapbake::Instance &instance : baked.parts[static_cast<size_t>(now[i].part)].instances) {
            if (instance.spinner < 0) {
                float m[12];
                mapbake::Multiply(now[i].m, instance.m, m);
                EmitBaked(model.tris, baked.models[static_cast<size_t>(instance.model)], m, now[i]);
            }
        }
        ends.push_back(model.tris.size());
    }
    model.fixed_tris = model.tris.size();
    model.built = now;
    CT_LOG_DEBUG_LIMIT(std::chrono::seconds(3), Menu, "thor: built town: {} pieces, {} triangles", now.size(), model.fixed_tris - model.scenery_tris);
}

// CScene::GetMap/GetCharacter wipe a slot whose resources are momentarily retired, which the pause menus cause while
// they rebuild the scene. The lower screen reads every frame, so it must only peek and never clear anything.
CMap *PeekMap(CScene *scene, int index) {
    if (index < 0 || index >= scene->map_num || index >= 4) {
        return nullptr;
    }
    CSceneMap &slot = scene->map[index];
    return slot.status != 0 && slot.ResourcesLive() ? slot.map : nullptr;
}

const char *PeekMapName(CScene *scene, int index) {
    if (index < 0 || index >= scene->map_num || index >= 4 || !scene->map[index].ResourcesLive()) {
        return nullptr;
    }
    return scene->map[index].name;
}

CCharacter2 *PeekCharacter(CScene *scene, int index) {
    if (index < 0 || index >= scene->chara_num || index >= 128) {
        return nullptr;
    }
    return scene->chara[index].GetCharacterView().Get();
}

} // namespace

const TownModel &ReadTown() {
    static TownModel model;
    static CMap     *built_for = nullptr;
    static int       built_parts = -1;
    CScene          *scene = GetMainScene();
    if (GetNowLoopNo() != LOOP_EDIT || scene == nullptr || scene->active_map < 0) {
        model.valid = false;
        return model;
    }
    CMap *map = PeekMap(scene, scene->active_map);
    if (map == nullptr) {
        model.valid = false;
        return model;
    }
    if (map != built_for || map->place_parts_num != built_parts) {
        built_for = map;
        built_parts = map->place_parts_num;
        model.tris.clear();
        model.marks.clear();
        model.baked.reset();
        model.fixed_tris = 0;
        model.valid = false;
        if (const char *name = PeekMapName(scene, scene->active_map)) {
            model.name = name;
        }
        const float big = 1.0e6f;
        mgVu0FBOX   box;
        box.min[0] = box.min[1] = box.min[2] = -big;
        box.max[0] = box.max[1] = box.max[2] = big;
        box.min[3] = box.max[3] = 1.0f;
        constexpr int       kChunk = 20000;
        std::vector<CCPoly> polys(kChunk);
        float               lo[3] = {big, big, big};
        float               hi[3] = {-big, -big, -big};
        for (int p = 0; p < map->place_parts_max; p++) {
            CMapParts *parts = &map->place_parts[p];
            if (parts->name[0] == 0 || parts->GetShow() == 0) {
                continue;
            }
            const int count = std::min(kChunk, std::max(0, parts->GetPoly(1, polys.data(), box, kChunk)));
            for (int i = 0; i < count; i++) {
                const CCPoly  &poly = polys[i];
                TownModel::Tri tri;
                for (int k = 0; k < 3; k++) {
                    for (int a = 0; a < 3; a++) {
                        tri.v[k * 3 + a] = poly.vertex[k][a];
                        lo[a] = std::min(lo[a], poly.vertex[k][a]);
                        hi[a] = std::max(hi[a], poly.vertex[k][a]);
                    }
                }
                const float up = std::fabs(poly.normal[1]);
                tri.wall = up < 0.5f;
                tri.shade = static_cast<uint8_t>(std::clamp(90.0f + 165.0f * up, 0.0f, 255.0f));
                model.tris.push_back(tri);
            }
        }
        for (int a = 0; a < 3; a++) {
            model.min[a] = lo[a] < hi[a] ? lo[a] : 0.0f;
            model.max[a] = lo[a] < hi[a] ? hi[a] : 0.0f;
        }
        // The event points: doors, ladders, and the rest.
        auto Add = [&](CFuncPoint *point) {
            if (point == nullptr) {
                return;
            }
            float matrix[4][4];
            point->frame.GetLWMatrix(matrix);
            TownModel::Mark mark;
            mark.x = matrix[3][0];
            mark.y = matrix[3][1];
            mark.z = matrix[3][2];
            const uint32_t flag = point->event.flag;
            if (flag & FUNC_EVENT_CLOSE_DOOR) {
                return; // a door that only shakes ("won't open"): scenery, not a way in
            }
            if (flag & (FUNC_EVENT_DOOR | FUNC_EVENT_ED_DOOR)) {
                mark.kind = TownModel::Mark::Door;
            } else if (flag & (FUNC_EVENT_LADDER_BOTTOM | FUNC_EVENT_LADDER_TOP)) {
                mark.kind = TownModel::Mark::Ladder;
            } else if (flag & (FUNC_EVENT_TREASURE_BOX | FUNC_EVENT_BOOK) || point->event.event_no <= 0) {
                return;
            }
            mark.target = std::string(point->event.target, strnlen(point->event.target, sizeof point->event.target));
            model.marks.push_back(mark);
        };
        map->func_point.GetStart(FUNC_POINT_EVENT);
        while (CFuncPoint *point = map->func_point.Get()) {
            Add(point);
        }
        for (int p = 0; p < map->place_parts_max; p++) {
            CMapParts      *parts = &map->place_parts[p];
            CFuncPointMngr *manager = &parts->func_point_mngr;
            if (parts->name[0] == 0 || !(manager->flag & FUNC_POINT_MNGR_EVENT)) {
                continue;
            }
            manager->GetStart(FUNC_POINT_EVENT);
            while (CFuncPoint *point = manager->Get()) {
                point->frame.SetReference(&parts->frame);
                Add(point);
                point->frame.DeleteReference();
            }
        }
        model.valid = !model.tris.empty();
        CT_LOG_INFO(Menu, "thor: town model of {}: {} triangles, {} marks", model.name, model.tris.size(), model.marks.size());
    }
    // The baked, textured model replaces the collision triangles once the worker thread has made it.
    // Every map the scene holds: a town streams its next area (a park, a square) into another slot as the player nears it,
    // without making it the active map.
    // The game lets an area go again once the player has walked out of it; the map keeps every area seen while in this town.
    static std::string           seen_for;
    static std::set<std::string> seen;
    if (seen_for != model.name) {
        seen_for = model.name;
        seen.clear();
        // Palm Brinks streams four areas off its main map as the player walks up to them (the town loop's sub-map loads:
        // m02 to m05, map numbers 11 to 14): the map has them all from the start, as one town.
        if (model.name == "m01") {
            seen = {"m02", "m03", "m04", "m05"};
        }
    }
    for (int m = 0; m < scene->map_num && m < 4; m++) {
        const char *other = m != scene->active_map && PeekMap(scene, m) != nullptr ? PeekMapName(scene, m) : nullptr;
        if (other != nullptr && other[0] != '\0' && model.name != other) {
            seen.insert(other);
        }
    }
    const bool  built_town = IsBuiltTown(map);
    model.building = built_town && IsEditMode() != 0;
    std::string bake_key = model.name + (built_town ? "*+g00*" : ""); // g00: the pieces every such town shares (trees, fences)
    for (const std::string &other : seen) {
        bake_key += "+" + other;
    }
    static std::string logged_key;
    if (bake_key != logged_key) {
        logged_key = bake_key;
        CT_LOG_INFO(Menu, "thor: scene maps {}", bake_key);
    }
    if (const auto baked = mapbake::Get(bake_key); baked && !baked->placements.empty()) {
        if (model.baked != baked) {
            ApplyBaked(model, baked);
        }
        if (built_town) {
            ApplyBuiltTown(model, *static_cast<CEditMap *>(map));
        }
        AppendSpinners(model);
    }
    if (CCharacter2 *chara = PeekCharacter(scene, scene->player_chara)) {
        float position[4];
        float rotation[4];
        chara->GetPosition(position);
        chara->GetRotation(rotation);
        for (int a = 0; a < 3; a++) {
            model.player[a] = position[a];
        }
        model.heading = rotation[1];
    }
    // The other characters of the scene: the townspeople, where they stand now.
    model.citizens.clear();
    for (int i = 8; i < scene->chara_num && i < 64; i++) { // slots 8..63 are the townspeople (ClsMes::StepNpcName)
        if (i == scene->player_chara) {
            continue;
        }
        CCharacter2 *chara = PeekCharacter(scene, i);
        if (chara == nullptr) {
            continue;
        }
        if (chara->show == 0 || chara->draw_off != 0) {
            continue; // not drawn: a spare slot or a hidden character
        }
        float position[4];
        chara->GetPosition(position);
        // Spare slots sit at the origin or far off the map; only those standing on the map are shown.
        const float margin = 0.05f * std::max(model.max[0] - model.min[0], model.max[2] - model.min[2]);
        if ((position[0] == 0.0f && position[2] == 0.0f) || position[0] < model.min[0] - margin || position[0] > model.max[0] + margin ||
            position[2] < model.min[2] - margin || position[2] > model.max[2] + margin) {
            continue;
        }
        TownModel::Mark mark;
        mark.kind = TownModel::Mark::Citizen;
        mark.slot = i;
        mark.x = position[0];
        mark.y = position[1];
        mark.z = position[2];
        // The game names its townspeople (the names it floats over them): the slot's character number.
        const char *given = GetNPCName(scene->chara[i].chara_no);
        mark.target = given != nullptr ? given : "";
        model.citizens.push_back(mark);
        mark.slot = i;
    }
    return model;
}

MedalSnapshot ReadMedals() {
    MedalSnapshot out;
    if (!InDungeon() || BattleAreaScene == nullptr || DngSaveDataDungeon == nullptr || ActiveMonster == nullptr) {
        return out;
    }
    CSaveData        *save = GetSaveData();
    const int         stage = DngSaveDataDungeon->stage_id;
    const int         floor = DngSaveDataDungeon->floor_id[stage];
    DNGMAP_ROOM_INFO *info = BattleAreaScene->floor_manager.GetDngMapFloorInfo(floor);
    DNG_FLOOR_SAVE   *saved = DngSaveDataDungeon->GetFloorInfoPtr(stage, floor);
    if (info == nullptr || saved == nullptr || save == nullptr) {
        return out;
    }
    out.valid = true;
    out.enemies = ActiveMonster->GetMonsterNum(-1.0f);
    if (TreasureBoxMan != nullptr) {
        out.enemies += TreasureBoxMan->MimicCount();
    }
    // Retail's own sum (IsClearMostFastDestroy): play time since the floor began, scaled to 1/60 seconds.
    const float seconds_per_tick = static_cast<float>(std::max(1, mgFrameRate)) / 60.0f;
    if (info->fast_destroy_time > 0) {
        const int elapsed = (static_cast<int>(save->play_time) - static_cast<int>(BattleAreaScene->subject_counter)) * 6 / 5;
        out.has_fast = true;
        out.fast_target = static_cast<float>(info->fast_destroy_time) / 60.0f;
        out.fast_left = static_cast<float>(info->fast_destroy_time - elapsed) / 60.0f;
        out.fast_have = (saved->flag & DNG_FLOOR_FLAG_FAST_DESTROY_CLEAR) != 0;
    }
    const uint32_t     mask = BattleAreaScene->practice_actions;
    constexpr uint32_t kOffence = DNG_PRACTICE_ACTION_MAX_MELEE | DNG_PRACTICE_ACTION_MAX_GUN | DNG_PRACTICE_ACTION_MONICA_MELEE |
                                  DNG_PRACTICE_ACTION_MONICA_MAGIC | DNG_PRACTICE_ACTION_RIDEPOD | DNG_PRACTICE_ACTION_MONSTER;
    const int type = info->practice_type;
    out.condition_have = (saved->flag & DNG_FLOOR_FLAG_PRACTICE_CLEAR) != 0;
    switch (type) {
        case DNGMAP_PRACTICE_TYPE_TIME:
            if (info->practice_param <= 0) {
                break; // a boss's room: no medal to win
            }
            out.has_condition = true;
            out.condition = "TIME LIMIT";
            out.timed = true;
            out.timed_left = static_cast<float>(info->practice_param - BattleAreaScene->timer) * seconds_per_tick;
            out.broken = BattleAreaScene->timer >= info->practice_param;
            break;
        case DNGMAP_PRACTICE_TYPE_ITEM_ONLY:
            out.has_condition = true;
            out.condition = "ITEMS ONLY";
            out.broken = (mask & kOffence) != 0;
            break;
        case DNGMAP_PRACTICE_TYPE_WEAPON_ONLY: {
            out.has_condition = true;
            static const char *const kWeapon[5] = {"", "WRENCH ONLY", "GUN ONLY", "SWORD ONLY", "MAGIC ONLY"};
            const int                which = info->practice_param;
            out.condition = which >= 1 && which <= 4 ? kWeapon[which] : "ONE WEAPON ONLY";
            const uint32_t others = (kOffence & ~(1u << which)) | DNG_PRACTICE_ACTION_ITEM;
            out.broken = which >= 1 && which <= 4 && (mask & others) != 0;
            break;
        }
        case DNGMAP_PRACTICE_TYPE_RIDEPOD_ONLY:
            out.has_condition = true;
            out.condition = "RIDEPOD ONLY";
            out.broken = (mask & (kOffence & ~DNG_PRACTICE_ACTION_RIDEPOD)) != 0 || (mask & DNG_PRACTICE_ACTION_ITEM) != 0;
            break;
        case DNGMAP_PRACTICE_TYPE_MONSTER_ONLY:
            out.has_condition = true;
            out.condition = "MONSTER ONLY";
            out.broken = (mask & (kOffence & ~DNG_PRACTICE_ACTION_MONSTER)) != 0 || (mask & DNG_PRACTICE_ACTION_ITEM) != 0;
            break;
        case DNGMAP_PRACTICE_TYPE_NO_HEAL:
            out.has_condition = true;
            out.condition = "NO HEALING";
            out.broken = (mask & DNG_PRACTICE_ACTION_HEAL) != 0;
            break;
        default:
            break;
    }
    CT_LOG_DEBUG_LIMIT(std::chrono::seconds(3), Menu, "thor: medals floor {} fast {:.1f}/{:.1f}s condition {} broken {} timer {} actions {:#x} play {} counter {} enemies {}", floor,
                       out.fast_left, out.fast_target, out.condition, out.broken, BattleAreaScene->timer, mask, static_cast<long long>(save->play_time),
                       static_cast<long long>(BattleAreaScene->subject_counter), out.enemies);
    return out;
}

TownModel ModelFromMap(const MapSnapshot &map) {
    TownModel model;
    if (!map.valid) {
        return model;
    }
    model.name = "DUNGEON";
    model.pole = 1.1f;
    model.arrow = 0.6f;
    model.min[0] = model.min[1] = model.min[2] = 0.0f;
    model.max[0] = static_cast<float>(map.width);
    model.max[1] = 0.6f;
    model.max[2] = static_cast<float>(map.height);
    constexpr float kWall = 0.6f;
    auto            Quad = [&](const float(&p)[4][3], bool wall, uint8_t r, uint8_t g, uint8_t b, uint8_t shade) {
        for (int t = 0; t < 2; t++) {
            TownModel::Tri tri;
            const int      idx[3] = {0, t == 0 ? 1 : 2, t == 0 ? 2 : 3};
            for (int k = 0; k < 3; k++) {
                for (int a = 0; a < 3; a++) {
                    tri.v[k * 3 + a] = p[idx[k]][a];
                }
            }
            tri.wall = wall;
            tri.shade = shade;
            tri.tinted = true;
            tri.rgb[0] = r;
            tri.rgb[1] = g;
            tri.rgb[2] = b;
            model.tris.push_back(tri);
        }
    };
    for (int z = 0; z < map.height; z++) {
        for (int x = 0; x < map.width; x++) {
            const MapSnapshot::Cell &c = map.cells[static_cast<size_t>(z) * map.width + x];
            if (c.kind == MapSnapshot::Empty || c.hidden || (!c.seen && !map.dimmed_unseen)) {
                continue;
            }
            uint8_t r = 0x9A, g = 0x82, b = 0x5A;
            switch (c.kind) {
                case MapSnapshot::Room:
                    r = 0x7E, g = 0x5E, b = 0x36;
                    break;
                case MapSnapshot::Door:
                    r = 0xC8, g = 0x48, b = 0x38;
                    break;
                case MapSnapshot::Healing:
                    r = 0x44, g = 0xC8, b = 0x68;
                    break;
                case MapSnapshot::Way:
                    r = 0x58, g = 0x98, b = 0xE8;
                    break;
                default:
                    break;
            }
            if (!c.seen) {
                r /= 2, g /= 2, b /= 2; // an unexplored room the floor's map item shows
            }
            const float x0 = static_cast<float>(x), x1 = x0 + 1.0f, z0 = static_cast<float>(z), z1 = z0 + 1.0f;
            const float floor[4][3] = {
                {x0, 0, z0},
                {x1, 0, z0},
                {x1, 0, z1},
                {x0, 0, z1}
            };
            Quad(floor, false, r, g, b, 255);
            auto Wall = [&](float ax, float az, float bx, float bz, uint8_t shade) {
                const float w[4][3] = {
                    {ax, 0,     az},
                    {bx, 0,     bz},
                    {bx, kWall, bz},
                    {ax, kWall, az}
                };
                Quad(w, true, 0xE0, 0xB8, 0x58, shade);
            };
            if (c.walls & 1) {
                Wall(x0, z0, x0, z1, 190);
            }
            if (c.walls & 2) {
                Wall(x0, z0, x1, z0, 150);
            }
            if (c.walls & 4) {
                Wall(x1, z0, x1, z1, 190);
            }
            if (c.walls & 8) {
                Wall(x0, z1, x1, z1, 150);
            }
        }
    }
    for (const MapSnapshot::Symbol &symbol : map.symbols) {
        TownModel::Mark mark;
        switch (symbol.kind) {
            case MapSnapshot::Symbol::Treasure:
                mark.kind = TownModel::Mark::Treasure;
                break;
            case MapSnapshot::Symbol::Circle:
                mark.kind = TownModel::Mark::Circle;
                break;
            case MapSnapshot::Symbol::Geostone:
                mark.kind = TownModel::Mark::Geostone;
                break;
            default:
                mark.kind = TownModel::Mark::Monster;
                break;
        }
        mark.x = symbol.x + 0.5f;
        mark.z = symbol.z + 0.5f;
        model.marks.push_back(mark);
    }
    model.player[0] = map.player_x + 0.5f;
    model.player[2] = map.player_z + 0.5f;
    if (MainChara__2 != nullptr) {
        float rotation[4];
        MainChara__2->GetRotation(rotation);
        model.heading = rotation[1];
    }
    model.valid = !model.tris.empty();
    return model;
}

TownModel ModelFromFloor(const MapSnapshot &map) {
    TownModel base = ModelFromMap(map);
    if (!map.valid || DngMainScene == nullptr) {
        return base;
    }
    CScene     *scene = DngMainScene;
    CMap       *live = PeekMap(scene, scene->active_map);
    const char *name = PeekMapName(scene, scene->active_map);
    if (live == nullptr || name == nullptr) {
        return base;
    }
    const auto         baked = mapbake::Get(name);
    static std::string logged;
    if (!baked || baked->parts.empty()) {
        if (logged != name) {
            logged = name;
            CT_LOG_INFO(Menu, "thor: floor model of {}: {}", name, baked ? "the baked map has no parts" : "not baked yet (or no scene file)");
        }
        return base;
    }
    int seen = 0;
    for (const MapSnapshot::Cell &c : map.cells) {
        seen += c.seen ? 1 : 0;
    }
    static const CMap                 *built_for = nullptr;
    static int                         built_parts = -1, built_seen = -1;
    static bool                        built_dimmed = false;
    static const mapbake::Baked       *built_baked = nullptr;
    static std::vector<TownModel::Tri> tris;
    if (live != built_for || live->place_parts_num != built_parts || seen != built_seen || map.dimmed_unseen != built_dimmed || baked.get() != built_baked) {
        built_for = live;
        built_parts = live->place_parts_num;
        built_seen = seen;
        built_dimmed = map.dimmed_unseen;
        built_baked = baked.get();
        tris.clear();
        int         used = 0, missing = 0;
        std::string missing_names;
        for (int p = 0; p < live->place_parts_max; p++) {
            CMapParts *parts = &live->place_parts[p];
            if (parts->name[0] == 0 || parts->GetShow() == 0) {
                continue;
            }
            const int part_index = baked->PartIndex(parts->name);
            if (part_index < 0) {
                if (missing++ < 6) {
                    missing_names += std::string(parts->name) + " ";
                }
                continue;
            }
            float matrix[4][4];
            parts->frame.GetLWMatrix(matrix);
            float placement[12];
            for (int r = 0; r < 3; r++) {
                for (int c = 0; c < 3; c++) {
                    placement[r * 4 + c] = matrix[c][r];
                }
                placement[r * 4 + 3] = matrix[3][r];
            }
            used++;
            std::vector<TownModel::Tri> piece;
            for (const mapbake::Instance &instance : baked->parts[static_cast<size_t>(part_index)].instances) {
                float m[12];
                mapbake::Multiply(placement, instance.m, m);
                EmitBaked(piece, baked->models[static_cast<size_t>(instance.model)], m);
            }
            for (TownModel::Tri &t : piece) {
                // Only where the floor has been explored (all of it with the floor's map item).
                const float cx = (t.v[0] + t.v[3] + t.v[6]) / 3.0f / map.cell_w;
                const float cz = (t.v[2] + t.v[5] + t.v[8]) / 3.0f / map.cell_d;
                const int   ix = static_cast<int>(std::floor(cx + 0.5f));
                const int   iz = static_cast<int>(std::floor(cz + 0.5f));
                const bool  inside = ix >= 0 && iz >= 0 && ix < map.width && iz < map.height;
                if (!map.dimmed_unseen && !(inside && map.cells[static_cast<size_t>(iz) * map.width + ix].seen)) {
                    continue;
                }
                for (int k = 0; k < 3; k++) {
                    t.v[k * 3] = t.v[k * 3] / map.cell_w + 0.5f;
                    t.v[k * 3 + 1] = t.v[k * 3 + 1] / map.cell_w;
                    t.v[k * 3 + 2] = t.v[k * 3 + 2] / map.cell_d + 0.5f;
                }
                tris.push_back(t);
            }
        }
        CT_LOG_INFO(Menu, "thor: floor model of {}: {} of {} parts baked, {} triangles shown{}{}", name, used, used + missing, tris.size(),
                    missing > 0 ? ", missing: " : "", missing_names);
    }
    if (tris.empty()) {
        return base;
    }
    base.tris = tris;
    base.baked = baked;
    base.fixed_tris = tris.size();
    base.unit = map.cell_w;
    if (MainChara__2 != nullptr) {
        base.player[1] = MainChara__2->position[1] / map.cell_w;
    }
    float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
    for (const TownModel::Tri &t : base.tris) {
        for (int k = 0; k < 3; k++) {
            for (int a = 0; a < 3; a++) {
                lo[a] = std::min(lo[a], t.v[k * 3 + a]);
                hi[a] = std::max(hi[a], t.v[k * 3 + a]);
            }
        }
    }
    // Frame the explored part (at least a few cells across), not the whole grid.
    for (int a = 0; a < 3; a++) {
        const float centre = (lo[a] + hi[a]) / 2.0f;
        const float half = std::max((hi[a] - lo[a]) / 2.0f, a == 1 ? 0.0f : 3.0f);
        base.min[a] = centre - half;
        base.max[a] = centre + half;
    }
    return base;
}

bool HasPhoto(int photo_no) {
    CInventUserData *book = GetInventUserDataPtr();
    if (book == nullptr || photo_no <= 0) {
        return false;
    }
    const SCOOP_INFO *scoop = book->GetScoopData()->GetScoopInfo(photo_no); // null for an idea
    return book->CheckNetaFlag(photo_no) >= 0 || book->CheckNetaFlagHavePhoto(photo_no) >= 0 || (scoop != nullptr && scoop->obtained != 0);
}

IdeaList ReadIdeas() {
    static CScene                   *built_scene = nullptr;
    static std::vector<const CMap *> built_maps;
    static std::vector<int>          built_parts;
    static std::vector<Idea>         found;
    CScene                          *scene = GetNowLoopNo() == LOOP_DUNGEON ? DngMainScene : GetMainScene();
    if (scene == nullptr || (GetNowLoopNo() != LOOP_DUNGEON && GetNowLoopNo() != LOOP_EDIT)) {
        return {};
    }
    std::vector<const CMap *> maps;
    std::vector<int>          parts_count;
    for (int i = 0; i < scene->map_num && i < 4; i++) {
        if (CMap *map = PeekMap(scene, i)) {
            maps.push_back(map);
            parts_count.push_back(map->place_parts_num);
        }
    }
    if (scene != built_scene || maps != built_maps || parts_count != built_parts) {
        built_scene = scene;
        built_maps = maps;
        built_parts = parts_count;
        found.clear();
        auto Add = [&](CFuncPoint *point) {
            const int id = point->invent.neta_no;
            if (id <= 0 || id == 30001) {
                return;
            }
            for (const Idea &entry : found) {
                if (entry.id == id) {
                    return;
                }
            }
            float matrix[4][4];
            point->frame.GetLWMatrix(matrix);
            char name[64] = {};
            GetPhotoNameStr(id, std::span<char>(name, sizeof name));
            Idea idea;
            idea.id = id;
            idea.name = name;
            for (int a = 0; a < 3; a++) {
                idea.pos[a] = matrix[3][a];
            }
            found.push_back(std::move(idea));
        };
        for (int i = 0; i < scene->map_num && i < 4; i++) {
            CMap *map = PeekMap(scene, i);
            if (map == nullptr) {
                continue;
            }
            map->func_point.GetStart(FUNC_POINT_INVENT);
            while (CFuncPoint *point = map->func_point.Get()) {
                Add(point);
            }
            for (int p = 0; p < map->place_parts_max; p++) {
                CMapParts *parts = &map->place_parts[p];
                if (parts->name[0] == 0) {
                    continue;
                }
                parts->func_point_mngr.GetStart(FUNC_POINT_INVENT);
                while (CFuncPoint *point = parts->func_point_mngr.Get()) {
                    point->frame.SetReference(&parts->frame);
                    Add(point);
                    point->frame.DeleteReference();
                }
            }
        }
        CT_LOG_INFO(Menu, "thor: {} ideas in this room", found.size());
    }
    IdeaList         list;
    CInventUserData *book = GetInventUserDataPtr();
    for (const Idea &entry : found) {
        Idea idea = entry;
        if (book != nullptr && book->CheckNetaFlag(idea.id) >= 0) {
            idea.state = Idea::State::Learned;
        } else if (book != nullptr && book->CheckNetaFlagHavePhoto(idea.id) >= 0) {
            idea.state = Idea::State::Photo;
        }
        list.ideas.push_back(std::move(idea));
    }
    if (CCharacter2 *chara = PeekCharacter(scene, scene->player_chara)) {
        float position[4];
        chara->GetPosition(position);
        for (int a = 0; a < 3; a++) {
            list.player[a] = position[a];
        }
        list.have_player = true;
    }
    return list;
}

float MapHour() {
    CScene *scene = GetNowLoopNo() == LOOP_DUNGEON ? DngMainScene : GetMainScene();
    if (scene == nullptr || (GetNowLoopNo() != LOOP_DUNGEON && GetNowLoopNo() != LOOP_EDIT)) {
        return -1.0f;
    }
    CMap *map = PeekMap(scene, scene->active_map);
    return map != nullptr ? map->GetNowTime() : -1.0f;
}

std::string AreaName() {
    if (GetNowLoopNo() != LOOP_EDIT) {
        return {};
    }
    CScene *scene = GetMainScene();
    if (scene == nullptr || scene->active_map < 0) {
        return {};
    }
    const char *name = PeekMapName(scene, scene->active_map);
    return name != nullptr ? name : "";
}

std::string AreaTitle() {
    if (GetNowLoopNo() != LOOP_EDIT) {
        return {};
    }
    CScene *scene = GetMainScene();
    if (scene == nullptr) {
        return {};
    }
    // The pause menu's choice (MenuMainInit): map 10 is named by the part of it the player is in.
    int map_no = scene->GetNowMapNo();
    if (map_no == 10 && scene->now_sub_map_no >= 0) {
        map_no = scene->now_sub_map_no;
    }
    char *title = GetMapTitle(map_no);
    if (title == nullptr || title[0] == '\0' || std::strlen(title) > 120) {
        return {};
    }
    char converted[256] = {};
    ConvertFontCode(title, converted);
    std::string result;
    for (const char *c = converted; *c != '\0'; c++) {
        if (static_cast<unsigned char>(*c) >= 0x20 && static_cast<unsigned char>(*c) < 0x7F) {
            result += *c;
        }
    }
    CT_LOG_DEBUG_LIMIT(std::chrono::seconds(5), Menu, "thor: area map {} title '{}'", map_no, result);
    return result;
}

bool InDungeon() { return GetNowLoopNo() == LOOP_DUNGEON; }

SphedaSnapshot ReadSpheda() {
    SphedaSnapshot snapshot;
    const CSphida *sphida = GetNowLoopNo() == LOOP_DUNGEON ? GetSphidaPtr() : nullptr;
    if (sphida == nullptr || sphida->play_flag == 0) {
        return snapshot;
    }
    for (int a = 0; a < 3; a++) {
        snapshot.ball[a] = sphida->ball_pos[a];
        snapshot.pin[a] = sphida->pin_pos[a];
    }
    snapshot.par = sphida->par_count;
    snapshot.club = sphida->club_no;
    snapshot.bonus = sphida->omake_mode == 1;
    if (sphida->mm_line_flag == 1) {
        for (int i = 0; i < 5; i++) {
            const float *p = sphida->mm_line_pos[i];
            if (p[0] == 0.0f && p[1] == 0.0f && p[2] == 0.0f) {
                break; // the guide stopped short (it hit something)
            }
            for (int a = 0; a < 3; a++) {
                snapshot.aim[snapshot.aim_points][a] = p[a];
            }
            snapshot.aim_points++;
        }
    }
    snapshot.active = true;
    return snapshot;
}

PartySnapshot ReadParty() {
    PartySnapshot     party;
    CUserDataManager *user = GetUserDataMan();
    if (GetNowLoopNo() != LOOP_DUNGEON || user == nullptr) {
        return party;
    }
    const bool busy = !CanAct();
    for (int c = 0; c < 2; c++) {
        PartyMember      &member = party.member[c];
        const CHARA_DATA &data = user->chara_data[c];
        const int         form = user->GetActiveChrNo(); // 0 Max, 1 Monica, 2 ridepod, 3 monster
        member.active = (form == USER_CHARA_MAX || form == USER_CHARA_ROBO ? 0 : 1) == c;
        member.in_form = member.active && form >= USER_CHARA_ROBO;
        member.hp = static_cast<int>(data.hp.now);
        member.max_hp = static_cast<int>(data.hp.max);
        for (int i = 0; i < 2; i++) {
            const CGameDataUsed &held = data.equip[i];
            PartyMember::Weapon &weapon = member.weapon[i];
            if (held.item_no == 0) {
                continue;
            }
            weapon.filled = true;
            weapon.item_no = held.item_no;
            if (const char *name = const_cast<CGameDataUsed &>(held).GetName(ITEM_NAME_TYPE_PLAIN)) {
                weapon.name = name;
            }
            weapon.whp = static_cast<int>(held.data.weapon.whp.now);
            weapon.whp_max = static_cast<int>(held.data.weapon.whp.max);
            weapon.abs = static_cast<int>(held.data.weapon.abs.now);
            weapon.abs_max = static_cast<int>(held.data.weapon.abs.max);
        }
        int       reason = 0;
        const int state = user->CheckQuickChange(c, &reason);
        member.unlocked = (user->GetEnableCharaChangeFlag() & (1 << c)) != 0;
        member.joined = (state & QUICK_CHANGE_STATE_IN_PARTY) != 0 || member.active;
        if (member.active) {
            const int alt = c == 0 ? USER_CHARA_ROBO : USER_CHARA_MONSTER;
            if (busy) {
                member.why_form = "WAIT";
            } else if (ChangeSetUnit(DNG_CHANGE_UNIT_RIDE) >= 0) {
                member.can_form = true;
            } else if (!member.in_form && !(user->CheckQuickChange(alt, nullptr) & QUICK_CHANGE_STATE_IN_PARTY)) {
                member.why_form = c == 0 ? "NO RIDEPOD YET" : "NO BADGES YET";
            } else {
                member.why_form = "NOT NOW";
            }
            continue;
        }
        member.why_form = "SWITCH FIRST";
        const u16 floor_flags = GetMainScene() != nullptr ? GetMainScene()->battle_area.floor_status : 0;
        if (!member.unlocked) {
            member.why_not = (floor_flags & (c == 0 ? DNG_FLOOR_DISABLE_MAX : DNG_FLOOR_DISABLE_MONICA)) ? "NOT ON THIS FLOOR" : "NOT IN THE PARTY YET";
        } else if (!(reason & CHARA_CHANGE_REASON_ALIVE)) {
            member.why_not = "DOWN";
        } else if (!(reason & CHARA_CHANGE_REASON_STATUS_OK)) {
            member.why_not = "CANNOT MOVE";
        } else if (reason & CHARA_CHANGE_REASON_FLOOR_LIMITED) {
            member.why_not = "NOT ON THIS FLOOR";
        } else if (!(state & QUICK_CHANGE_STATE_ENABLED)) {
            member.why_not = "NOT NOW";
        } else if (busy) {
            member.why_not = "WAIT";
        } else if (form >= USER_CHARA_ROBO) {
            member.why_not = c == 0 ? "LEAVE THE MONSTER" : "LEAVE THE RIDEPOD";
        } else {
            member.can_switch = true;
        }
    }
    party.valid = true;
    return party;
}

namespace {
bool StartChange(int kind) {
    if (!CanAct() || GetBattleCharaInfo() == nullptr || GetBattleCharaInfo()->GetNowHp_i() <= 0) {
        return false;
    }
    const int unit = ChangeSetUnit(kind); // refuses while the last change's effect plays
    if (unit < 0) {
        return false;
    }
    // What the dungeon loop does when the stick button asks for the change (DngMainKey), at the same point in the tick.
    VoiceUnit.StopVoice(10);
    MenuArg.param[0] = unit;
    MenuArg.open_type = MENU_OPEN_MAIN_CHARA_BG_DUNGEON;
    DngStatus.mode = DNG_STATUS_MENU;
    DngMainScene->fade.ResetFade();
    BattleAreaScene->SetStatusBarNow(0);
    MainChara__2->RemoveThrowItem();
    WarningGage2.warning[0] = false;
    WarningGage2.warning[1] = false;
    WarningGage2.warning[2] = false;
    LockOnModel.pos[3] = 0.0f;
    CT_LOG_INFO(Menu, "thor: change to unit {}", unit);
    return true;
}
} // namespace

bool SwitchCharacter() { return StartChange(DNG_CHANGE_UNIT_PARTNER); }

bool ChangeForm() { return StartChange(DNG_CHANGE_UNIT_RIDE); }

bool InPlay() {
    if (GetNowLoopNo() != LOOP_DUNGEON || DngStatus.mode != DNG_STATUS_FIELD || DngStatus.eye_view != 0) {
        return false;
    }
    return BattleAreaScene != nullptr && (BattleAreaScene->pause_flag & DNG_PAUSE_PLAYER_CONTROL) == 0 && MainChara__2 != nullptr;
}

bool CanAct() {
    // Also not while the character is held in an action: an attack, a hit, an event (CheckRunEvent).
    // Nor while fishing or at Spheda: those hold on to the character's hands, and a change there crashed.
    const CSphida *sphida = GetSphidaPtr();
    if (SubGameRunning() != 0 || (sphida != nullptr && sphida->play_flag)) {
        return false;
    }
    return InPlay() && MainChara__2->CheckRunEvent() != 0;
}

namespace {
// The kinds of the item's use, as CActionChara::UsedItemAction tells them apart: whatever can be thrown is thrown, food too.
u32 ItemActions(int item_no) {
    USEITEM_EFFECT effect{};
    return GetUsedItemAfterEffect(item_no, &effect) != 0 ? effect.action_flags : 0;
}

constexpr u32 kThrown = ITEM_ACTION_THROW | ITEM_ACTION_THROW_ALT;
constexpr u32 kTaken = ITEM_ACTION_USE | ITEM_ACTION_DRINK_WATER | ITEM_ACTION_EAT;
} // namespace

bool UseItemAt(Place place) {
    if (!CanAct()) {
        return false;
    }
    CBattleCharaInfo *chara = GetBattleCharaInfo();
    CGameDataUsed    *item = PlaceItem(place);
    if (chara == nullptr || item == nullptr || item->item_no == 0) {
        return false;
    }
    if (place.active && (ItemActions(item->item_no) & kThrown) != 0) {
        // The game's own item button on this slot: the character's script, which runs later in this tick, does the throw and
        // takes one from the stack as it leaves the hand, so the slot stays the chosen one.
        if (chara->chr_no != USER_CHARA_MAX && chara->chr_no != USER_CHARA_MONICA) {
            return false;
        }
        DngStatus.active_item = place.index;
        PadCtrl.btn[PAD_BTN_ACTION_SQUARE].value = 1;
        CT_LOG_INFO(Menu, "thor: throw slot {} item {}", place.index, item->item_no);
        return true;
    }
    if ((ItemActions(item->item_no) & kTaken) == 0) {
        return false; // nothing to drink, eat or apply
    }
    // Retail's check applies the item to the character and takes one from the stack, as the dungeon's own use does.
    const int  item_no = item->item_no;
    const bool used = chara->UseActiveItem(item) != 0;
    CT_LOG_INFO(Menu, "thor: use {}{} item {} -> {}", place.active ? "slot " : "bag ", place.index, item_no, used ? "used" : "refused");
    return used;
}

bool UseActiveItem(int slot) {
    if (slot < 0 || slot > 2) {
        return false;
    }
    return UseItemAt({true, slot});
}

} // namespace thor

namespace thor {

namespace {

// Whether an item may sit in one of the character's active slots (retail's item menu offers "set as active item" only for
// these): marked as an active item and usable by the character.
bool FitsActiveSlot(CGameDataUsed *item) {
    if (item == nullptr || item->item_no <= 0) {
        return true; // emptying a slot is always fine
    }
    CDataCommon *common = GetCommonItemData(item->item_no);
    const int    chara = GetUserDataMan() != nullptr ? GetUserDataMan()->GetActiveChrNo() : -1;
    return common != nullptr && common->active_set != 0 && (chara == USER_CHARA_MAX || chara == USER_CHARA_MONICA) &&
           CheckItemEquip(chara, item->item_no) != 0;
}

} // namespace

bool MoveItem(Place from, Place to) {
    if (!CanAct() || (from.active == to.active && from.index == to.index)) {
        return false;
    }
    CGameDataUsed *source = PlaceItem(from);
    CGameDataUsed *destination = PlaceItem(to);
    if (source == nullptr || destination == nullptr || source->item_no <= 0) {
        return false;
    }
    if ((to.active && !FitsActiveSlot(source)) || (from.active && !FitsActiveSlot(destination))) {
        CT_LOG_INFO(Menu, "thor: move item {} refused (not an active item)", source->item_no);
        return false;
    }
    // The same stackable item: pour as much as the stack holds, as the item menu does.
    if (destination->item_no == source->item_no && source->CheckTypeEnableStack() != 0) {
        CDataCommon *common = GetCommonItemData(source->item_no);
        if (common != nullptr) {
            int add = source->GetNum();
            while (add > 0 && common->stack_num < add + destination->GetNum()) {
                add--;
            }
            if (add > 0) {
                destination->AddNum(add, 1);
                source->AddNum(-add, 1);
                return true;
            }
        }
    }
    GameDataSwap(destination, source, 1);
    CheckEnableHaveItemNum();
    CT_LOG_INFO(Menu, "thor: moved {}{} to {}{}", from.active ? "slot " : "bag ", from.index, to.active ? "slot " : "bag ", to.index);
    return true;
}

bool CanDiscard(Place place) {
    CGameDataUsed *item = PlaceItem(place);
    if (item == nullptr || item->item_no <= 0 || item->IsTrush() == 0) {
        return false;
    }
    if (CheckFishingWeapon(item) == 1) {
        return false; // the weapon remembered for after fishing has its own rule in the item menu; not offered here
    }
    return IsDispTrushCommand(item) != 0;
}

bool DiscardItem(Place place) {
    if (!CanAct() || !CanDiscard(place)) {
        CGameDataUsed *held = PlaceItem(place);
        CT_LOG_INFO(Menu, "thor: discard refused (can act {}, item {}, throwable {})", CanAct(), held != nullptr ? held->item_no : -1,
                    held != nullptr ? held->IsTrush() : -1);
        return false;
    }
    CGameDataUsed *item = PlaceItem(place);
    const int      item_no = item->item_no;
    const int      count = item->GetNum();
    item->DeleteNum(count > 0 ? count : 1); // retail's throw-away offers the whole stack first
    CheckEnableHaveItemNum();
    CT_LOG_INFO(Menu, "thor: discarded {} x{}", item_no, count);
    return true;
}

std::vector<ItemCommand> ItemCommands(Place place) {
    std::vector<ItemCommand> commands;
    CGameDataUsed           *item = PlaceItem(place);
    CBattleCharaInfo        *chara = GetBattleCharaInfo();
    if (item == nullptr || item->item_no <= 0 || chara == nullptr) {
        return commands;
    }
    if ((ItemActions(item->item_no) & kTaken) != 0) {
        ItemCommand use;
        use.id = ItemCommand::Use;
        use.label = GetUserDataMan()->GetActiveChrNo() == 1 ? "USE ON MONICA" : "USE ON MAX";
        commands.push_back(use);
    }
    if (!place.active && FitsActiveSlot(item)) {
        ItemCommand set;
        set.id = ItemCommand::SetActive;
        set.label = "SET AS ACTIVE ITEM";
        bool room = false;
        for (int i = 0; i < 3; i++) {
            CGameDataUsed *held = PlaceItem({true, i});
            room = room || held == nullptr || held->item_no <= 0 || held->item_no == item->item_no;
        }
        set.enabled = room;
        commands.push_back(set);
    }
    if (place.active) {
        ItemCommand remove;
        remove.id = ItemCommand::RemoveActive;
        remove.label = "BACK TO THE BAG";
        commands.push_back(remove);
    }
    if (!place.active && SpectrumAllowed(item)) {
        ItemCommand spectrum;
        spectrum.id = ItemCommand::Spectrumize;
        spectrum.label = "SPECTRUMIZE";
        spectrum.arg = SpectrumLimit(item);
        commands.push_back(spectrum);
    }
    if (CanDiscard(place)) {
        ItemCommand discard;
        discard.id = ItemCommand::Discard;
        discard.label = "THROW AWAY";
        commands.push_back(discard);
    }
    return commands;
}

bool SetActiveItem(Place bag) {
    CGameDataUsed *item = PlaceItem(bag);
    if (bag.active || item == nullptr || item->item_no <= 0) {
        return false;
    }
    int target = -1;
    for (int i = 0; i < 3 && target < 0; i++) {
        CGameDataUsed *held = PlaceItem({true, i});
        if (held != nullptr && held->item_no == item->item_no) {
            target = i; // pour into the same item's stack
        }
    }
    for (int i = 0; i < 3 && target < 0; i++) {
        CGameDataUsed *held = PlaceItem({true, i});
        if (held == nullptr || held->item_no <= 0) {
            target = i;
        }
    }
    return target >= 0 && MoveItem(bag, {true, target});
}

bool RemoveActiveItem(Place slot) {
    if (!slot.active) {
        return false;
    }
    const int bag_size = GetNowBagMax(ITEM_BOARD_MAIN);
    for (int i = 0; i < bag_size; i++) {
        CGameDataUsed *held = PlaceItem({false, i});
        if (held != nullptr && held->item_no <= 0) {
            return MoveItem(slot, {false, i});
        }
    }
    return false;
}

} // namespace thor

namespace thor {

namespace {

// The message tables' glyph codes for the English game: a space is 0, then ASCII follows up to "Z" at code - 0x20 and, past a
// few punctuation marks the font lacks, lower case at code - 0x21. Anything else is shown as '?'.
char GlyphToAscii(u16 code) {
    if (code < 0x3B) {
        return static_cast<char>(code + 0x20);
    }
    if (code >= 0x40 && code <= 0x5A) {
        return static_cast<char>(code + 0x21);
    }
    return '?';
}

} // namespace

std::string ItemHelp(int item_no) {
    static std::map<int, std::string> cache;
    if (item_no <= 0) {
        return {};
    }
    if (const auto found = cache.find(item_no); found != cache.end()) {
        return found->second;
    }
    // The menu's message file holds each item's description (the system file only its name); the dungeon keeps the menu pack
    // loaded, so it can be read here.
    static dc2::text::MessageTable menu_messages;
    if (menu_messages == nullptr) {
        menu_messages = GetMenuMainMessageBuffer();
    }
    const int number = GetItemMessageNo(item_no, 1);
    if (menu_messages == nullptr || number < 0) {
        return {};
    }
    std::string text;
    for (const u16 code : menu_messages.Line(number)) {
        if (code == MES_CODE_END) {
            break;
        }
        if (code == MES_CODE_NEWLINE || code == MES_CODE_PAGE) {
            if (!text.empty() && text.back() != ' ') {
                text += ' '; // retail breaks lines for its own window's width; the panel wraps to its own
            }
        } else if (code == MES_CODE_SPACE) {
            text += ' ';
        } else if (code < 0xF000) {
            text += GlyphToAscii(code);
        } // colours, waits, inserted names and external characters are left out
    }
    while (!text.empty() && text.back() == ' ') {
        text.pop_back();
    }
    CT_LOG_DEBUG(Menu, "thor: help for item {}: {}", item_no, text);
    return cache.emplace(item_no, text).first->second;
}

} // namespace thor
