#include "common.h"

#include "online_menu.hpp"

#ifdef __ANDROID__

namespace online_menu {

void Poll() {}

void Draw() {}

} // namespace online_menu

#else

#include <SDL3/SDL.h>

#include <algorithm>
#include <cstdint>
#include <format>
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "mainloop.hpp"
#include "online_hub.hpp"
#include "online_label.hpp"
#include "online_words.hpp"
#include "partner.hpp"
#include "platform/input.hpp"
#include "platform/input_script.hpp"

namespace online_menu {
namespace {

enum Page {
    kSay,
    kGroups,
    kPartners,
    kPages
};

constexpr const char *kTitles[kPages] = {"SAY", "GROUPS", "PARTNERS"};
constexpr int         kColumns = 3;
constexpr std::size_t kNear = 6;
constexpr uint16_t    kOpen = kInputL3 | kInputR3;

struct Item {
    std::string           text;
    std::function<void()> act; // none: only to be read
    bool                  closes = false;
};

bool     g_open = false;
bool     g_took = false; // the pad is held back from the game
bool     g_key = false;  // T, as it was last time
uint16_t g_held = 0;
int      g_page = kSay;
int      g_at = 0;
bool     g_who = false; // over the groups, who is in the player's own
int      g_unseen = 0;  // polls since the game last came to draw it

constexpr int kUnseen = 10; // then a menu, a scene or a loading screen is in its place, and has the pad

bool InTown() { return online::InHub() && GetNowLoopNo() == LOOP_EDIT; }

bool InDungeon() { return GetNowLoopNo() == LOOP_DUNGEON && !partner::Cards().empty(); }

bool Offered(int page) { return page == kPartners ? InTown() || InDungeon() : InTown(); }

std::vector<Item> Items(int page) {
    std::vector<Item> items;
    if (page == kSay) {
        for (int i = 0; i < static_cast<int>(online::kEmotes.size()); i++) {
            items.push_back({online::kEmotes[static_cast<std::size_t>(i)].words, [i] { online::Say(i); }, true});
        }
        if (online::RidepodOffer() == online::Ride::Ready) {
            items.push_back({online::Riding() ? "LEAVE THE RIDEPOD" : "RIDEPOD", [] { online::ToggleRidepod(); }, true});
        }
    } else if (page == kGroups && g_who) {
        for (const online::Member &member : online::Members()) {
            items.push_back({std::format("{}{}: {}", member.name, member.you ? " (YOU)" : "", member.place.empty() ? "SOMEWHERE IN TOWN" : member.place), {}, false});
        }
        items.push_back({"BACK", [] {
                             g_who = false;
                             g_at = 0;
                         },
                         false});
    } else if (page == kGroups) {
        const online::Status status = online::GetStatus();
        for (const online::Group &group : online::Groups()) {
            const bool here = group.number == status.group;
            const bool full = group.players >= online::kGroupSize;
            Item       item{std::format("GROUP {}: {} / {}{}", group.number, group.players, online::kGroupSize, here ? "  YOU ARE HERE: SEE WHO" : full ? "  FULL"
                                                                                                                                                        : ""),
                            {},
                      true};
            if (here) {
                item.act = [] {
                    g_who = true;
                    g_at = 0;
                };
                item.closes = false;
            } else if (!full) {
                item.act = [number = group.number] { online::ChangeGroup(number); };
            }
            items.push_back(std::move(item));
        }
        if (status.here > 1) {
            items.push_back({"A NEW GROUP", [] { online::ChangeGroup(0); }, true});
        }
    } else {
        const auto &cards = partner::Cards();
        for (std::size_t i = 0; i < cards.size(); i++) {
            const std::string &name = cards[i].who.name;
            if (InDungeon()) {
                if (partner::Called() == static_cast<int>(i)) {
                    items.push_back({std::format("SEND {} BACK", name), [] { partner::SendBack(); }, true});
                } else if (cards[i].energy > 0.0f) {
                    items.push_back({std::format("CALL {}", name), [i] { partner::Call(i); }, true});
                } else {
                    items.push_back({std::format("{} RESTS UNTIL THE NEXT FLOOR", name), {}, false});
                }
            } else {
                items.push_back({std::format("REMOVE {}", name), [i] { partner::Drop(i); }, false});
            }
        }
        if (InTown() && cards.size() < partner::kKept) {
            for (const online::Person &who : online::People(kNear)) {
                if (std::ranges::none_of(cards, [&](const partner::Card &card) { return card.who.name == who.name; })) {
                    items.push_back({std::format("ADD {}", who.name), [who] { partner::Keep(who); }, false});
                }
            }
        }
        if (items.empty()) {
            items.push_back({"NOBODY IS NEAR YOU", {}, false});
        }
    }
    return items;
}

int Columns(int page) { return page == kSay ? kColumns : 1; }

void Turn(int direction) {
    do {
        g_page = (g_page + direction + kPages) % kPages;
    } while (!Offered(g_page));
    g_at = 0;
    g_who = false;
}

// The left stick as a D-pad, for the menu alone.
uint16_t Buttons(const InputPadState &pad) {
    uint16_t      buttons = pad.buttons | pad.stick_dpad;
    constexpr int kFar = 80;
    const int     x = pad.left_x - kInputAxisCentre, y = pad.left_y - kInputAxisCentre;
    buttons |= x < -kFar ? kInputLeft : x > kFar ? kInputRight
                                                 : 0;
    buttons |= y < -kFar ? kInputUp : y > kFar ? kInputDown
                                               : 0;
    return buttons;
}

void Move(uint16_t pressed) {
    if ((pressed & kInputCircle) != 0 && std::exchange(g_who, false)) {
        g_at = 0;
        return;
    }
    if ((pressed & (kInputCircle | kInputTriangle | kInputStart)) != 0) {
        g_open = false;
        return;
    }
    if ((pressed & (kInputL1 | kInputR1)) != 0) {
        Turn((pressed & kInputR1) != 0 ? 1 : -1);
        return;
    }
    const std::vector<Item> items = Items(g_page);
    const int               count = static_cast<int>(items.size());
    if (count == 0) {
        return;
    }
    const int columns = Columns(g_page);
    const int step = ((pressed & kInputRight) != 0 && columns > 1 ? 1 : 0) - ((pressed & kInputLeft) != 0 && columns > 1 ? 1 : 0) +
                     ((pressed & kInputDown) != 0 ? columns : 0) - ((pressed & kInputUp) != 0 ? columns : 0);
    g_at = std::min(g_at, count - 1);
    if (g_at + step >= 0 && g_at + step < count) {
        g_at += step;
    }
    if ((pressed & kInputCross) != 0) {
        const Item &item = items[static_cast<std::size_t>(g_at)];
        if (item.act) {
            item.act();
            g_open = !item.closes;
        }
    }
}

} // namespace

void Poll() {
    if (std::exchange(g_took, false) && !InputScriptActive()) { // a script has set its own again, over ours
        InputSetOverride(0, nullptr);
    }
    const InputPadState pad = InputGetPad(0);
    const uint16_t      buttons = Buttons(pad);
    const uint16_t      pressed = buttons & static_cast<uint16_t>(~g_held);
    const bool         *keys = SDL_GetKeyboardState(nullptr);
    const bool          key = keys != nullptr && keys[SDL_SCANCODE_T];
    const bool          both = (buttons & kOpen) == kOpen && (g_held & kOpen) != kOpen;
    const bool          toggled = both || (key && !g_key);
    g_held = buttons;
    g_key = key;
    g_unseen = std::min(g_unseen + 1, kUnseen);
    if (g_unseen >= kUnseen || !Offered(kPartners)) {
        g_open = false;
        return;
    }
    if (toggled) {
        g_open = !g_open;
        g_page = Offered(kSay) ? kSay : kPartners;
        g_at = 0;
        g_who = false;
    } else if (g_open) {
        Move(pressed);
    }
    // Until what closed it is let go too, so that the game does not take it for its own.
    static bool letting_go = false;
    letting_go = g_open || (letting_go && buttons != 0);
    if (letting_go) {
        const InputPadState still{.connected = true};
        InputSetOverride(0, &still);
        g_took = true;
    }
}

void Draw() {
    g_unseen = 0;
    if (!g_open) {
        return;
    }
    std::vector<std::vector<std::pair<std::string, int>>> lines; // each row's words, and how they look
    std::vector<std::pair<std::string, int>>              titles;
    for (int page = 0; page < kPages; page++) {
        if (Offered(page)) {
            titles.emplace_back(kTitles[page], page == g_page ? 1 : 2);
        }
    }
    lines.push_back(std::move(titles));
    const std::vector<Item> items = Items(g_page);
    const int               columns = Columns(g_page);
    const int               at = std::min(g_at, static_cast<int>(items.size()) - 1);
    for (int i = 0; i < static_cast<int>(items.size()); i++) {
        if (i % columns == 0) {
            lines.emplace_back();
        }
        const Item &item = items[static_cast<std::size_t>(i)];
        lines.back().emplace_back(item.text, i == at ? 1 : item.act ? 0
                                                                    : 2);
    }
    online::DrawPanel(lines, columns);
}

} // namespace online_menu

#endif
