#include "common.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstring>
#include <fstream>
#include <memory>
#include <numbers>
#include <span>
#include <string>
#include <vector>

#include "actionchara.hpp"
#include "log/log.hpp"
#include "online_hub.hpp"
#include "online_visitor.hpp"
#include "platform/hub_link.hpp"
#include "platform/paths.hpp"
#include "scene.hpp"
#include "scenesnd.hpp"
#include "userdata.hpp"

namespace online {
namespace {

// server/hub/PROTOCOL.md.
constexpr uint8_t     kVersion = 1;
constexpr std::size_t kLookBytes = 9, kMoveBytes = 18, kCapacity = 8;

enum FromGame : uint8_t {
    kHello = 1,
    kMove = 2,
    kLook = 4
};

enum ToGame : uint8_t {
    kWelcome = 1,
    kJoin = 2,
    kLeave = 3,
    kState = 4,
    kRefused = 6
};

constexpr int    kSendTicks = 3;      // the town runs 30 ticks a second
constexpr double kStillSeconds = 5.0; // someone who stands still says so this often
constexpr int    kLoadTicks = 20;     // between two visitors' loads: each stops the game for a moment

struct Hub {
    std::array<std::unique_ptr<Visitor>, kVisitors> slot;
    std::array<int, kCapacity>                      slot_of; // a player's place here, by their number in the plaza, or -1
    int                                             me = -1;
    std::int64_t                                    tick = 0;
    std::int64_t                                    load_at = 0;
    std::vector<uint8_t>                            sent;
    double                                          sent_at = 0.0;
    Look                                            my_look;

    Hub() { slot_of.fill(-1); }
};

Hub &g_hub = *new Hub; // never destroyed: as the app exits, the memory it draws from may already be gone

double Now() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

const std::string &Address() {
    static const std::string address = [] {
        std::ifstream in(PathsSaveRoot() / ".." / "online-hub-test");
        std::string   word;
        in >> word;
        return word;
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
}

Look TakeLook(std::span<const uint8_t> &in) {
    Look look;
    look.chara = Take<uint8_t>(in);
    look.arm = Take<uint16_t>(in);
    look.head = Take<uint16_t>(in);
    look.feet = Take<uint16_t>(in);
    look.clothes = Take<uint16_t>(in);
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
    }
    return Checked(look);
}

void Clear() {
    for (auto &visitor : g_hub.slot) {
        visitor.reset();
    }
    g_hub.slot_of.fill(-1);
    g_hub.me = -1;
    g_hub.sent.clear();
}

Visitor *Find(int id) {
    const int slot = id >= 0 && id < static_cast<int>(kCapacity) ? g_hub.slot_of[static_cast<std::size_t>(id)] : -1;
    return slot >= 0 ? g_hub.slot[static_cast<std::size_t>(slot)].get() : nullptr;
}

void Leave(int id) {
    if (Find(id) != nullptr) {
        int &slot = g_hub.slot_of[static_cast<std::size_t>(id)];
        g_hub.slot[static_cast<std::size_t>(slot)].reset();
        slot = -1;
    }
}

void Hear(std::span<const uint8_t> in) {
    if (in.empty()) {
        return;
    }
    const uint8_t kind = Take<uint8_t>(in);
    switch (kind) {
        case kWelcome:
            if (in.size() == 8) {
                Clear();
                g_hub.me = in[0];
                CT_LOG_INFO(Menu, "hub: in plaza {} as player {}, {} online", in[4] | in[5] << 8, in[0], in[6] | in[7] << 8);
            }
            break;
        case kJoin:
            if (in.size() == 3 + kLookBytes && in[0] < kCapacity && in[0] != g_hub.me) {
                const int id = in[0];
                in = in.subspan(3);
                const Look look = TakeLook(in);
                if (Find(id) == nullptr) {
                    const auto free = std::ranges::find_if(g_hub.slot, [](const auto &visitor) { return !visitor; });
                    if (free == g_hub.slot.end()) {
                        break;
                    }
                    const int slot = static_cast<int>(free - g_hub.slot.begin());
                    *free = std::make_unique<Visitor>(slot);
                    g_hub.slot_of[static_cast<std::size_t>(id)] = slot;
                }
                Find(id)->SetLook(look);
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
        case kRefused:
            CT_LOG_WARN(Menu, "hub: refused ({})", in.empty() ? 0 : in[0]);
            break;
        default:
            break; // a newer hub's message
    }
}

void Say(CScene *scene, double now) {
    if (g_hub.me < 0) {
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
    const auto *player = static_cast<CActionChara *>(scene->GetCharacter(scene->player_chara));
    if (g_hub.tick % kSendTicks != 0 || player == nullptr) {
        return;
    }
    int motion = 0;
    if (player->now_key != nullptr) {
        const auto found = std::ranges::find_if(kMotions, [&](const char *name) { return std::strncmp(name, player->now_key->name, sizeof player->now_key->name) == 0; });
        motion = found != kMotions.end() ? static_cast<int>(found - kMotions.begin()) : 0;
    }
    std::vector<uint8_t> out{kMove};
    Put(out, static_cast<int16_t>(std::max(scene->GetMainMapNo(), 0)));
    for (int i = 0; i < 3; i++) {
        Put(out, player->position[i]);
    }
    Put(out, static_cast<uint16_t>(static_cast<int>(std::lround(player->rotation[1] / kTurn * 65536.0f)) & 0xFFFF));
    out.push_back(static_cast<uint8_t>(motion));
    out.push_back(static_cast<uint8_t>(player->now_flags & 0xFF));
    if (out != g_hub.sent || now - g_hub.sent_at > kStillSeconds) {
        hub_link::Send(out);
        g_hub.sent = std::move(out);
        g_hub.sent_at = now;
    }
}

bool Showing(CScene *scene) { return !Address().empty() && scene != nullptr && scene->event_run == 0; }

} // namespace

void TownStarts() {
    for (auto &visitor : g_hub.slot) {
        if (visitor) {
            visitor->Unload();
        }
    }
}

void Step(CScene *scene) {
    if (Address().empty() || scene == nullptr) {
        return;
    }
    const double now = Now();
    if (g_hub.tick++ == 0) {
        g_hub.my_look = MyLook();
        std::vector<uint8_t> hello{kHello, kVersion};
        PutLook(hello, g_hub.my_look);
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
        if (visitor && visitor->WantsLoad() && g_hub.tick >= g_hub.load_at) {
            visitor->Load();
            g_hub.load_at = g_hub.tick + kLoadTicks;
        }
    }
    for (auto &visitor : g_hub.slot) {
        if (visitor) {
            visitor->Step(scene, now);
        }
    }
}

void DrawShadows(CScene *scene) {
    if (Showing(scene)) {
        for (auto &visitor : g_hub.slot) {
            if (visitor) {
                visitor->DrawShadow();
            }
        }
    }
}

void Draw(CScene *scene) {
    if (Showing(scene)) {
        for (auto &visitor : g_hub.slot) {
            if (visitor) {
                visitor->Draw(scene);
            }
        }
    }
}

} // namespace online
