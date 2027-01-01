#include "common.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstring>
#include <fstream>
#include <memory>
#include <numbers>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "actionchara.hpp"
#include "editloop.hpp"
#include "fallen_chests.hpp"
#include "gamepad.hpp"
#include "log/log.hpp"
#include "mainloop.hpp"
#include "mapselect.hpp"
#include "menucommon.hpp"
#include "object/world/town_control.hpp"
#include "online_hub.hpp"
#include "online_label.hpp"
#include "online_visitor.hpp"
#include "online_words.hpp"
#include "platform/hub_link.hpp"
#include "platform/paths.hpp"
#include "platform/thor_settings.hpp"
#include "scene.hpp"
#include "scenesnd.hpp"
#include "userdata.hpp"

namespace online {
namespace {

// server/hub/PROTOCOL.md.
constexpr uint8_t     kVersion = 1;
constexpr std::size_t kLookBytes = 18, kMoveBytes = 18, kCapacity = 8;

enum FromGame : uint8_t {
    kHello = 1,
    kMove = 2,
    kEmote = 3,
    kLook = 4,
    kMine = 5,
    kGroups = 6,
    kGo = 7
};

enum ToGame : uint8_t {
    kWelcome = 1,
    kJoin = 2,
    kLeave = 3,
    kState = 4,
    kEmoted = 5,
    kRefused = 6,
    kGroupList = 7
};

constexpr int    kSendTicks = 3;      // the town runs 30 ticks a second
constexpr double kStillSeconds = 5.0; // someone who stands still says so this often
constexpr double kEmoteSeconds = 4.0;
constexpr double kGestureSeconds = 2.0;
constexpr float  kNameWithin = 550.0f;
constexpr int    kLined = 1; // how many visitors have the game's dark line, and how near
constexpr float  kLinedWithin = 160.0f;
constexpr int    kShadows = 2; // the same for shadows
constexpr float  kShadowsWithin = 200.0f;
constexpr int    kLoadTicks = 20; // between two visitors' loads: each stops the game for a moment

// A scene of the story or a talk has the town, not the player. The town marks that by who has control; event_run is set only by
// the few events the player walks through.
bool InScene(const CScene *scene) { return scene->event_run != 0 || PortTownControlMode == EDIT_CONTROL_EVENT; }

// TownOf where the player is. Asked every pass (Watch), so it knows where a built house was entered from.
int TownNow(CScene *scene) {
    static int from = 0;
    const int  map = scene->GetNowMapNo();
    if (!BuiltHouse(map)) {
        from = TownOf(map);
    }
    return from;
}

struct Hub {
    std::array<std::unique_ptr<Visitor>, kVisitors> slot;
    std::array<int, kCapacity>                      slot_of; // a player's place here, by their number in the plaza, or -1
    int                                             me = -1;
    std::int64_t                                    tick = 0;
    std::int64_t                                    load_at = 0;
    std::vector<uint8_t>                            sent;
    double                                          sent_at = 0.0;
    Look                                            my_look;
    int                                             rider = -1;     // who began the ride: Max his Ridepod, Monica her monster
    bool                                            riding = false; // the player wants to: Riding() says whether they are now
    bool                                            quiet = false;  // the player's own steps are not heard, inside it
    std::unique_ptr<Visitor>                        ridepod;
    int                                             joined = 0; // the town the connection is wanted for (TownOf); 0 for none
    double                                          beat_at = 0.0;
    bool                                            toggle = false; // the bottom screen's button
    std::string                                     my_name;
    bool                                            my_known = false;
    int                                             group = 0;  // the plaza's number in the town
    int                                             picked = 0; // the one the player went to, found again after a lost connection; -1 for a new one
    std::vector<Group>                              groups;
    std::vector<std::array<uint8_t, 4>>             my_walks;   // the numbers of the player's own, the newest last
    int                                             emote = -1; // the player's own, and until when
    double                                          emote_until = 0.0;

    Hub() { slot_of.fill(-1); }
};

Hub &g_hub = *new Hub; // never destroyed: as the app exits, the memory it draws from may already be gone

double Now() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

const std::string &Address() {
    static const std::string address = [] {
        std::ifstream in(PathsSaveRoot() / ".." / "online-hub-test");
        std::string   word;
        in >> word;
        return word.empty() ? hub_link::Address() : word;
    }();
    return address;
}

template <class T>
void Put(std::vector<uint8_t> &out, T value) {
    const auto *bytes = reinterpret_cast<const uint8_t *>(&value);
    out.insert(out.end(), bytes, bytes + sizeof value); // arm64 and x86-64 are little-endian, as the protocol is
}

template <class T>
T Take(std::span<const uint8_t> &in) {
    T value;
    std::memcpy(&value, in.data(), sizeof value);
    in = in.subspan(sizeof value);
    return value;
}

void PutLook(std::vector<uint8_t> &out, const Look &look) {
    out.push_back(static_cast<uint8_t>(look.chara));
    for (const int item : {look.arm, look.head, look.feet, look.clothes}) {
        Put(out, static_cast<uint16_t>(item));
    }
    // Monica's monster goes in the place of a Ridepod's arm, with no legs: a build that knows no monsters, up to 1409, sees nobody
    // riding and shows her in her clothes.
    for (std::size_t i = 0; i < std::size(look.robo); i++) {
        Put(out, static_cast<uint16_t>(i == ROBO_PART_ARM && look.monster > 0 ? look.monster : look.robo[i]));
    }
    out.push_back(static_cast<uint8_t>(look.flair));
}

Look TakeLook(std::span<const uint8_t> &in) {
    Look look;
    look.chara = Take<uint8_t>(in);
    look.arm = Take<uint16_t>(in);
    look.head = Take<uint16_t>(in);
    look.feet = Take<uint16_t>(in);
    look.clothes = Take<uint16_t>(in);
    for (int &item : look.robo) {
        item = Take<uint16_t>(in);
    }
    if (look.chara == USER_CHARA_MONICA && !look.Riding()) {
        look.monster = std::exchange(look.robo[ROBO_PART_ARM], 0);
    }
    look.flair = Take<uint8_t>(in);
    return look;
}

constexpr float kTurn = 2.0f * std::numbers::pi_v<float>;

Move TakeMove(std::span<const uint8_t> &in) {
    Move move;
    move.map = Take<int16_t>(in);
    for (float &axis : move.position) {
        axis = Take<float>(in);
        axis = std::isfinite(axis) ? std::clamp(axis, -50000.0f, 50000.0f) : 0.0f;
    }
    move.turn = static_cast<float>(Take<uint16_t>(in)) / 65536.0f * kTurn;
    move.motion = Take<uint8_t>(in);
    move.flags = Take<uint8_t>(in);
    return move;
}

bool RideNow() { return g_hub.riding && RidepodOffer() == Ride::Ready; }

Look MyLook() {
    CUserDataManager *user = GetUserDataMan();
    Look              look;
    if (user != nullptr) {
        look.chara = user->active_chr_no == USER_CHARA_MONICA ? USER_CHARA_MONICA : USER_CHARA_MAX;
        if (const CHARA_DATA *data = user->GetCharaDataPtr(look.chara)) {
            look.arm = data->equip[CHARA_EQUIP_SUB].item_no;
            look.head = data->equip[CHARA_EQUIP_HEAD].item_no;
            look.feet = data->equip[CHARA_EQUIP_FEET].item_no;
            look.clothes = data->equip[CHARA_EQUIP_CLOTHES].item_no;
        }
        if (RideNow() && look.chara == USER_CHARA_MONICA) {
            look.monster = user->monster_id;
        } else if (RideNow()) {
            for (int i = 0; i < 4; i++) {
                look.robo[i] = user->robo_data.parts[i].item_no;
            }
            look.robo[ROBO_PART_LEG] = std::max(look.robo[ROBO_PART_LEG], 1); // Checked makes sure of the parts
        }
    }
    if (!look.Riding() && look.monster <= 0 && thor_settings::OnlineFlotsam()) {
        look.chara = kFlotsam; // to the others only: the player's own game shows Max or Monica
    }
    look = Checked(look);
    look.flair = thor_settings::OnlineFlair();
    return look;
}

// "BRAVE WRENCH", from the two numbers of a name.
bool Known(uint8_t describing, uint8_t named) { return describing == kOwnName && named >= 1 && named <= kOwnNames.size(); }

std::string Name(uint8_t describing, uint8_t named) {
    if (Known(describing, named)) {
        return kOwnNames[named - 1U];
    }
    return std::string(kDescribing[describing % kDescribing.size()]) + " " + kNamed[named % kNamed.size()];
}

void Clear() {
    for (auto &visitor : g_hub.slot) {
        visitor.reset();
    }
    g_hub.slot_of.fill(-1);
    g_hub.me = -1;
    g_hub.sent.clear();
    g_hub.groups.clear();
}

Visitor *Find(int id) {
    const int slot = id >= 0 && id < static_cast<int>(kCapacity) ? g_hub.slot_of[static_cast<std::size_t>(id)] : -1;
    return slot >= 0 ? g_hub.slot[static_cast<std::size_t>(slot)].get() : nullptr;
}

void Leave(int id) {
    if (Find(id) != nullptr) {
        Find(id)->Go();
        g_hub.slot_of[static_cast<std::size_t>(id)] = -1;
    }
}

// The server keeps walks to show later as ghosts, and gives each a number when it starts. The player's own numbers stay on this
// device; the server is told them for the visit, so that nobody meets their own ghost.
void RememberWalk(std::span<const uint8_t> number) {
    constexpr std::size_t kWalks = 30;
    const auto            path = PathsSaveRoot() / ".." / "my-walks.bin";
    auto                 &walks = g_hub.my_walks;
    if (walks.empty()) {
        std::ifstream          in(path, std::ios::binary);
        std::array<uint8_t, 4> each{};
        while (in.read(reinterpret_cast<char *>(each.data()), each.size())) {
            walks.push_back(each);
        }
    }
    std::array<uint8_t, 4> mine{};
    std::copy_n(number.begin(), mine.size(), mine.begin());
    if (walks.empty() || walks.back() != mine) { // the same one after a change of group
        walks.push_back(mine);
    }
    if (walks.size() > kWalks) {
        walks.erase(walks.begin(), walks.end() - kWalks);
    }
    std::ofstream        out(path, std::ios::binary | std::ios::trunc);
    std::vector<uint8_t> message{kMine};
    for (const auto &each : walks) {
        out.write(reinterpret_cast<const char *>(each.data()), each.size());
        message.insert(message.end(), each.begin(), each.end());
    }
    hub_link::Send(message);
}

void Go(int group) { hub_link::Send(std::array<uint8_t, 2>{kGo, static_cast<uint8_t>(std::max(group, 0))}); }

void Hear(std::span<const uint8_t> in) {
    if (in.empty()) {
        return;
    }
    const uint8_t kind = Take<uint8_t>(in);
    switch (kind) {
        case kWelcome:
            if (in.size() == 12) {
                Clear();
                g_hub.me = in[0];
                g_hub.my_name = Name(in[1], in[2]);
                g_hub.my_known = Known(in[1], in[2]);
                CT_LOG_INFO(Menu, "hub: town {}, in plaza {} as player {}, {} online", g_hub.joined, in[4] | in[5] << 8, in[0], in[6] | in[7] << 8);
                RememberWalk(in.subspan(8));
                g_hub.group = in[4] | in[5] << 8;
                if (g_hub.picked < 0) {
                    g_hub.picked = g_hub.group;
                } else if (g_hub.picked != 0 && g_hub.picked != g_hub.group) {
                    Go(g_hub.picked); // back to a friend; it stays here when that one is full or gone
                }
                hub_link::Send(std::array<uint8_t, 1>{kGroups});
            }
            break;
        case kJoin:
            if (in.size() == 4 + kLookBytes && in[0] < kCapacity && in[0] != g_hub.me) {
                const int         id = in[0];
                const std::string name = Name(in[1], in[2]);
                const bool        known = Known(in[1], in[2]);
                const bool        ghost = in[3] == 1;
                in = in.subspan(4);
                Look      look = TakeLook(in);
                const int flair = std::exchange(look.flair, 0);
                if (Find(id) == nullptr) {
                    const auto Pick = [&](auto &&fits) { return std::ranges::find_if(g_hub.slot, fits); };
                    auto       free = Pick([&](const auto &visitor) { return visitor && visitor->Gone() && visitor->Fits(look, ghost); });
                    if (free == g_hub.slot.end()) {
                        free = Pick([](const auto &visitor) { return !visitor; });
                    }
                    if (free == g_hub.slot.end()) {
                        free = Pick([](const auto &visitor) { return visitor->Gone(); });
                    }
                    if (free == g_hub.slot.end()) {
                        free = Pick([](const auto &visitor) { return visitor->Going(); });
                    }
                    if (free == g_hub.slot.end()) {
                        break;
                    }
                    const int slot = static_cast<int>(free - g_hub.slot.begin());
                    if (*free && (*free)->Fits(look, ghost)) {
                        (*free)->Come();
                    } else {
                        free->reset(); // before the next one takes its memory
                        *free = std::make_unique<Visitor>(slot);
                    }
                    g_hub.slot_of[static_cast<std::size_t>(id)] = slot;
                }
                Find(id)->SetLook(look, ghost);
                Find(id)->name = name;
                Find(id)->known = known;
                Find(id)->flair = flair;
            }
            break;
        case kLeave:
            if (in.size() == 1) {
                Leave(in[0]);
            }
            break;
        case kState:
            if (!in.empty() && in.size() == 1 + in[0] * (1 + kMoveBytes)) {
                const double now = Now();
                for (int count = Take<uint8_t>(in); count > 0; count--) {
                    const int  id = Take<uint8_t>(in);
                    const Move move = TakeMove(in);
                    if (Visitor *visitor = Find(id)) {
                        visitor->Hear(move, now);
                    }
                }
            }
            break;
        case kEmoted:
            if (in.size() == 2 && in[1] < kEmotes.size()) {
                if (Visitor *visitor = Find(in[0]); visitor != nullptr && !visitor->Ghost()) {
                    visitor->emote = in[1];
                    visitor->emote_until = Now() + kEmoteSeconds;
                }
            }
            break;
        case kGroupList:
            if (!in.empty() && in.size() == 1U + (in[0] * 2U)) {
                g_hub.groups.clear();
                for (std::size_t i = 1; i < in.size(); i += 2) {
                    g_hub.groups.push_back({.number = in[i], .players = in[i + 1]});
                }
            }
            break;
        case kRefused:
            CT_LOG_WARN(Menu, "hub: refused ({})", in.empty() ? 0 : in[0]);
            break;
        default:
            break; // a newer hub's message
    }
}

// Where the player is; no map when there is nobody to ask.
Move MyMove(CScene *scene) {
    Move        move;
    const auto *player = static_cast<CActionChara *>(scene->GetCharacter(scene->player_chara));
    if (player == nullptr) {
        return move;
    }
    move.map = std::max(scene->GetMainMapNo(), 0);
    std::copy_n(player->position, 3, move.position);
    move.turn = player->rotation[1];
    if (player->now_key != nullptr) {
        const auto found = std::ranges::find_if(kMotions, [&](const char *name) { return std::strncmp(name, player->now_key->name, sizeof player->now_key->name) == 0; });
        move.motion = found != kMotions.end() ? static_cast<int>(found - kMotions.begin()) : 0;
    }
    move.flags = static_cast<uint8_t>(player->now_flags & 0xFF);
    return move;
}

// The game's own name for a map, in the letters the overlay's font has.
std::string PlaceName(int map) {
    char *title = map >= 0 ? GetMapTitle(map) : nullptr;
    if (title == nullptr || std::strlen(title) > 120) {
        return {};
    }
    char converted[256] = {};
    ConvertFontCode(title, converted);
    std::string place;
    for (const char *c = converted; *c != '\0'; c++) {
        if (*c >= ' ' && *c <= '~') {
            place += static_cast<char>(std::toupper(static_cast<unsigned char>(*c)));
        }
    }
    return place;
}

// The player's own Ridepod, over Max, who goes on walking unseen inside it, and Monica's monster over her. Indoors and in a scene they
// are themselves, and in it again after; changing to the other one ends it.
void Drive(CScene *scene) {
    const Ride offer = RidepodOffer();
    if (std::exchange(g_hub.toggle, false) && offer == Ride::Ready) {
        g_hub.riding = !g_hub.riding;
        g_hub.rider = GetUserDataMan()->active_chr_no;
    }
    if (offer == Ride::No || GetUserDataMan()->active_chr_no != g_hub.rider) {
        g_hub.riding = false;
    }
    const bool now = RideNow();
    if (now) {
        if (!g_hub.ridepod) {
            g_hub.ridepod = std::make_unique<Visitor>(kVisitors);
        }
        g_hub.ridepod->SetLook(MyLook());
        if (g_hub.ridepod->WantsLoad()) {
            g_hub.ridepod->Load();
        }
        g_hub.ridepod->LoadSounds();
    }
    auto *player = static_cast<CActionChara *>(scene->GetCharacter(scene->player_chara));
    if (player != nullptr && (Riding() || g_hub.quiet)) {
        g_hub.quiet = Riding();
        player->sound_info.foot_sound_enable = g_hub.quiet ? 0 : 1;
    }
    if (!g_hub.ridepod) {
        return;
    }
    if (now && scene->CheckDrawChara(scene->player_chara) != 0) {
        g_hub.ridepod->Place(scene, MyMove(scene));
    } else {
        g_hub.ridepod->Hide(); // on foot, or looking through the player's own eyes
    }
}

void Say(CScene *scene, double now) {
    if (g_hub.me < 0 || InScene(scene)) { // a scene of the story moves the player about: nobody's business
        return;
    }
    if (g_hub.tick % 30 == 0) {
        if (const Look look = MyLook(); look != g_hub.my_look) {
            g_hub.my_look = look;
            std::vector<uint8_t> out{kLook};
            PutLook(out, look);
            hub_link::Send(out);
        }
    }
    if (g_hub.tick % kSendTicks != 0) {
        return;
    }
    const Move move = MyMove(scene);
    if (move.map < 0) {
        return;
    }
    std::vector<uint8_t> out{kMove};
    Put(out, static_cast<int16_t>(move.map));
    for (const float axis : move.position) {
        Put(out, axis);
    }
    Put(out, static_cast<uint16_t>(static_cast<int>(std::lround(move.turn / kTurn * 65536.0f)) & 0xFFFF));
    out.push_back(static_cast<uint8_t>(move.motion));
    out.push_back(move.flags);
    if (out != g_hub.sent || now - g_hub.sent_at > kStillSeconds) {
        hub_link::Send(out);
        g_hub.sent = std::move(out);
        g_hub.sent_at = now;
    }
}

void DrawLabels(CScene *scene) {
    const double now = Now();
    const auto  *player = static_cast<CActionChara *>(scene->GetCharacter(scene->player_chara));
    if (player == nullptr) {
        return;
    }
    const auto Words = [&](int emote, double until) {
        return emote >= 0 && now < until ? std::string(kEmotes[static_cast<std::size_t>(emote)].words) : std::string();
    };
    std::vector<Label> labels;
    for (std::size_t slot = 0; slot < g_hub.slot.size(); slot++) {
        const Visitor *visitor = g_hub.slot[slot].get();
        if (visitor == nullptr || !visitor->Shown() || visitor->Going()) {
            continue;
        }
        Label label{.words = Words(visitor->emote, visitor->emote_until), .key = 0x4855420000ULL + (slot * 2)};
        visitor->Top(label.top);
        const float away = std::hypot(label.top[0] - player->position[0], label.top[1] - player->position[1], label.top[2] - player->position[2]);
        if (away < kNameWithin) {
            label.name = visitor->name;
            label.faint = visitor->Ghost();
            label.gold = visitor->known;
            label.flair = visitor->flair;
        }
        labels.push_back(std::move(label));
    }
    if (scene->CheckDrawChara(scene->player_chara) != 0) {
        labels.push_back({
            .words = Words(g_hub.emote, g_hub.emote_until),
            .top = {player->position[0], player->position[1] + HeadHeight(Riding()), player->position[2], 1.0f},
            .key = 0x4855420100ULL
        });
    }
    std::erase_if(labels, [](Label &label) { return (label.name.empty() && label.words.empty()) || !Place(label); });
    Arrange(labels);
    for (const Label &label : labels) {
        DrawLabel(label);
    }
}

// Nobody while the player builds: the town does not draw its own people then either.
bool Showing(CScene *scene) { return (g_hub.joined != 0 || g_hub.riding) && scene != nullptr && !InScene(scene) && IsEditMode() == 0; }

// The visitors on screen and how far they are from the player, squared, the nearest first.
std::vector<std::pair<float, Visitor *>> Nearest(CScene *scene) {
    const auto                              *player = scene->GetCharacter(scene->player_chara);
    std::vector<std::pair<float, Visitor *>> shown;
    for (auto &visitor : g_hub.slot) {
        if (visitor && visitor->Shown()) {
            shown.emplace_back(player != nullptr ? visitor->Away(player->position) : 0.0f, visitor.get());
        }
    }
    std::ranges::sort(shown);
    return shown;
}

std::optional<bool> &Setting() {
    static std::optional<bool> on;
    return on;
}

} // namespace

bool Available() { return !Address().empty(); }

bool Enabled() {
    if (!Setting()) {
        Setting() = thor_settings::Online();
    }
    return *Setting() && Available();
}

std::string HubAddress() { return Address(); }

void SetEnabled(bool on) {
    Setting() = on;
    thor_settings::SetOnline(on);
}

void Watch() {
    CScene   *scene = GetNowLoopNo() == LOOP_EDIT ? GetMainScene() : nullptr;
    const int here = scene != nullptr ? TownNow(scene) : 0;
    const int town = Enabled() ? here : 0;
    if (g_hub.joined != 0 && g_hub.joined != town) {
        CT_LOG_INFO(Menu, "hub: left town {}", g_hub.joined);
        hub_link::Stop();
        Clear();
        g_hub.joined = 0;
        g_hub.picked = 0;
        g_hub.emote = -1;
    }
    if (g_hub.riding && !RidesIn(here)) {
        g_hub.riding = false;
    }
    if (const double now = Now(); g_hub.joined != 0 && now - g_hub.beat_at > 2.0) {
        g_hub.beat_at = now;
        hub_link::Beat();
    }
}

void TownStarts() {
    for (auto &visitor : g_hub.slot) {
        if (visitor) {
            visitor->Unload();
        }
    }
    if (g_hub.ridepod) {
        g_hub.ridepod->Unload();
    }
}

void Gesture(CScene *scene) {
    if (g_hub.joined == 0 || scene == nullptr || g_hub.emote < 0 || Riding() || Now() > g_hub.emote_until - (kEmoteSeconds - kGestureSeconds)) {
        return;
    }
    auto     *player = static_cast<CActionChara *>(scene->GetCharacter(scene->player_chara));
    const int motion = kEmotes[static_cast<std::size_t>(g_hub.emote)].motion;
    // Only in place of standing: whoever walks on goes on walking.
    if (player == nullptr || motion < 0 || player->next_key == nullptr || std::strncmp(kMotions[0], player->next_key->name, sizeof player->next_key->name) != 0) {
        return;
    }
    std::string name = kMotions[static_cast<std::size_t>(motion)];
    player->CCharacter2::SetMotion(name.data(), 0);
    player->SetStep(player->next_key->step);
}

void Step(CScene *scene) {
    if (scene != nullptr && (g_hub.riding || g_hub.toggle || g_hub.quiet)) {
        Drive(scene); // online or not
    }
    const int town = scene != nullptr && Enabled() ? TownNow(scene) : 0;
    if (town == 0 || (g_hub.joined != 0 && g_hub.joined != town)) { // Watch leaves the last one first
        return;
    }
    const double now = Now();
    g_hub.tick++;
    if (g_hub.joined == 0) {
        g_hub.joined = town;
        g_hub.my_look = MyLook();
        std::vector<uint8_t> hello{kHello, kVersion, static_cast<uint8_t>(town)};
        PutLook(hello, g_hub.my_look);
        const std::vector<uint8_t> key = thor_settings::OnlineKey();
        hello.insert(hello.end(), key.begin(), key.end());
        fallen_chests::Release();
        hub_link::Start(Address(), hello);
    }
    bool lost = false;
    for (const std::vector<uint8_t> &message : hub_link::Receive(lost)) {
        Hear(message);
    }
    if (lost) {
        CT_LOG_INFO(Menu, "hub: connection lost");
        Clear();
    }
    Say(scene, now);
    for (auto &visitor : g_hub.slot) {
        if (visitor && !visitor->Going() && visitor->WantsLoad() && g_hub.tick >= g_hub.load_at) {
            visitor->Load();
            g_hub.load_at = g_hub.tick + kLoadTicks;
        }
    }
    for (auto &visitor : g_hub.slot) {
        if (visitor && visitor->Gone()) {
            visitor->Hide(); // kept for the next one who looks the same
        } else if (visitor) {
            visitor->Step(scene, now);
            if (InScene(scene)) {
                visitor->Hide(); // and fades in again after it
            }
        }
    }
}

void DrawShadows(CScene *scene) {
    if (Showing(scene)) {
        // A shadow is a solid cast from the whole character: six cost the Thor's own driver five milliseconds.
        int shadows = 0;
        for (const auto &[away, visitor] : Nearest(scene)) {
            if (shadows < kShadows && away < kShadowsWithin * kShadowsWithin && !visitor->Ghost()) {
                visitor->DrawShadow();
                shadows++;
            }
        }
        if (g_hub.ridepod) {
            g_hub.ridepod->DrawShadow();
        }
    }
}

void Draw(CScene *scene) {
    if (Showing(scene)) {
        // The dark line only round the nearest: each lined character costs the GPU a millisecond, and from afar it hardly shows.
        auto       shown = Nearest(scene);
        const auto ghosts = std::ranges::stable_partition(shown, [](const auto &each) { return !each.second->Ghost(); });
        int        lined = 0;
        for (auto each = shown.begin(); each != ghosts.begin(); ++each) {
            each->second->Draw(scene, lined++ < kLined && each->first < kLinedWithin * kLinedWithin);
        }
        for (auto each = shown.end(); each != ghosts.begin();) { // seen through, so after everyone else and the furthest first
            (--each)->second->Draw(scene, false);
        }
        if (g_hub.ridepod) {
            g_hub.ridepod->Draw(scene, false);
        }
    }
}

void DrawNames(CScene *scene) {
    if (Showing(scene)) {
        DrawLabels(scene);
    }
}

bool InHub() { return g_hub.me >= 0; }

bool AsMonster() {
    const CUserDataManager *user = GetUserDataMan();
    return user != nullptr && user->active_chr_no == USER_CHARA_MONICA;
}

bool Riding() { return RideNow() && g_hub.ridepod && g_hub.ridepod->Loaded(); }

float Speed() { return Riding() && !AsMonster() ? 1.6f : 1.0f; }

float CameraDistance() { return Riding() && !AsMonster() ? 1.5f : 1.0f; }

Status GetStatus() {
    Status status;
    status.connected = g_hub.me >= 0;
    status.here = status.connected ? 1 + static_cast<int>(std::ranges::count_if(g_hub.slot, [](const auto &visitor) { return visitor != nullptr && !visitor->Ghost() && !visitor->Going(); })) : 0;
    status.name = g_hub.my_name;
    status.known = g_hub.my_known;
    status.group = status.connected ? g_hub.group : 0;
    return status;
}

std::vector<Person> People(std::size_t most) {
    std::vector<Person> people;
    CScene             *scene = InHub() && GetNowLoopNo() == LOOP_EDIT ? GetMainScene() : nullptr;
    if (scene == nullptr || !Showing(scene)) {
        return people;
    }
    for (const auto &[away, visitor] : Nearest(scene)) {
        if (people.size() >= most || away > kNameWithin * kNameWithin) {
            break;
        }
        const Look &look = visitor->Wears();
        people.push_back({visitor->name, visitor->known, visitor->Ghost(), look.chara, look.arm, look.head, look.feet, look.clothes});
    }
    return people;
}

std::vector<Member> Members() {
    std::vector<Member> members;
    CScene             *scene = InHub() && GetNowLoopNo() == LOOP_EDIT ? GetMainScene() : nullptr;
    if (scene == nullptr) {
        return members;
    }
    for (const auto &visitor : g_hub.slot) {
        if (visitor && !visitor->Ghost() && !visitor->Going()) {
            members.push_back({.name = visitor->name, .place = PlaceName(visitor->Map())});
        }
    }
    std::ranges::sort(members, {}, &Member::name);
    const Move move = MyMove(scene);
    members.insert(members.begin(), {.name = g_hub.my_name, .place = PlaceName(District(move.map, move.position[0], move.position[2])), .you = true});
    return members;
}

const std::vector<Group> &Groups() {
    static double asked = 0.0;
    if (const double now = Now(); InHub() && now - asked > 2.0) {
        asked = now;
        hub_link::Send(std::array<uint8_t, 1>{kGroups});
    }
    return g_hub.groups;
}

void ChangeGroup(int number) {
    if (InHub() && number != g_hub.group) {
        g_hub.picked = number > 0 ? number : -1;
        Go(number);
    }
}

Ride RidepodOffer() {
    CScene           *scene = GetNowLoopNo() == LOOP_EDIT ? GetMainScene() : nullptr;
    CUserDataManager *user = GetUserDataMan();
    if (scene == nullptr || user == nullptr || !RidesIn(TownNow(scene))) {
        return Ride::No;
    }
    const int chara = user->GetActiveChrNo();
    if ((chara != USER_CHARA_MAX && chara != USER_CHARA_MONICA) ||
        (user->CheckQuickChange(chara == USER_CHARA_MAX ? USER_CHARA_ROBO : USER_CHARA_MONSTER, nullptr) & QUICK_CHANGE_STATE_IN_PARTY) == 0) {
        return Ride::No;
    }
    // Not on a ladder either, nor fishing.
    return OutOfDoors(scene->GetMainMapNo()) && !InScene(scene) && IsEditMode() == 0 && PortEditLadderMode == 0 && SubGameRunning() == 0 ? Ride::Ready : Ride::Waiting;
}

void ToggleRidepod() { g_hub.toggle = true; }

void Say(int emote) {
    if (g_hub.me < 0 || emote < 0 || emote >= static_cast<int>(kEmotes.size()) || Now() < g_hub.emote_until - kEmoteSeconds + 1.0) {
        return; // the hub passes on one a second
    }
    g_hub.emote = emote;
    g_hub.emote_until = Now() + kEmoteSeconds;
    hub_link::Send(std::array<uint8_t, 2>{kEmote, static_cast<uint8_t>(emote)});
}

} // namespace online
