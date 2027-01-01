#pragma once

#include <array>

// The hub's words: everything players can say or be called, so that nothing has to be typed or watched over. The hub sends
// numbers (server/hub/PROTOCOL.md); add at the end, never in between.
namespace online {

inline constexpr std::array<const char *, 32> kDescribing = {
    "BRAVE",
    "SLEEPY",
    "MIGHTY",
    "CURIOUS",
    "LUCKY",
    "GRUMPY",
    "SHINY",
    "CLEVER",
    "HUNGRY",
    "SPEEDY",
    "GENTLE",
    "RUSTY",
    "GOLDEN",
    "SNEAKY",
    "COSMIC",
    "MERRY",
    "DUSTY",
    "NOBLE",
    "WOBBLY",
    "FEARLESS",
    "TINY",
    "GRAND",
    "BOUNCY",
    "CRUNCHY",
    "MOONLIT",
    "STORMY",
    "JOLLY",
    "HUMBLE",
    "DIZZY",
    "ROYAL",
    "WILD",
    "PATIENT",
};

inline constexpr std::array<const char *, 32> kNamed = {
    "WRENCH",
    "TINKER",
    "ANGLER",
    "GOLFER",
    "INVENTOR",
    "BAKER",
    "PILOT",
    "CAPTAIN",
    "GARDENER",
    "PUMPKIN",
    "TRUMPET",
    "LANTERN",
    "TEAPOT",
    "ENGINE",
    "COMET",
    "BUTTERFLY",
    "DUMPLING",
    "GEAR",
    "BARREL",
    "COMPASS",
    "ROCKET",
    "PEBBLE",
    "SPANNER",
    "ACORN",
    "WHISTLE",
    "KETTLE",
    "ANCHOR",
    "MARBLE",
    "PICKLE",
    "FEATHER",
    "BISCUIT",
    "SPROCKET",
};

// Names of their own, by number from 1. The hub gives one only to a device with its key, and sends kOwnName before the number in
// place of a describing word.
inline constexpr int                         kOwnName = 255;
inline constexpr std::array<const char *, 1> kOwnNames = {"SirTobyGirl"};

// A mark beside the name: 0 for none, a crash report sent, and the answer to "Enjoying the app?". Numbers as sent; add at the end.
enum Flair {
    kNoFlair = 0,
    kBugHunter = 1,
    kThumbsUp = 2,
    kThumbsDown = 3,
    kDiamond = 4,    // for playing in the first season: thor_settings::Season
    kHandyStick = 5, // for having ICO Dual Screen installed: ChronicleTwoFlair.java
    kDarkCloud = 6,  // and for Dark Cloud Dual Screen, the sword of that name
    kFlairs = 7
};

inline constexpr std::array<const char *, kFlairs> kFlairNames = {"NONE", "BUG HUNTER", "THUMBS UP", "THUMBS DOWN", "DIAMOND", "HANDY STICK", "DARK CLOUD"};

struct Emote {
    const char *words;
    int         motion; // kMotions, or -1 for none
};

inline constexpr int kTalking = 14, kNoNo = 15;

inline constexpr std::array<Emote, 12> kEmotes = {
    {{"HELLO", kTalking},
     {"YES", kTalking},
     {"NO WAY", kNoNo},
     {"THANK YOU", kTalking},
     {"FOLLOW ME", kTalking},
     {"WAIT", kNoNo},
     {"WOW", kTalking},
     {"HA HA", kTalking},
     {"SORRY", kNoNo},
     {"NICE ONE", kTalking},
     {"NICE OUTFIT", kTalking},
     {"BYE", kTalking}}
};

} // namespace online
