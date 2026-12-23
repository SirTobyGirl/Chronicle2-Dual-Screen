#pragma once

#include <span>

namespace thor {

// One written hint for an idea of the inventions tab: where to find it, from the community's list of Dark Chronicle's ideas.
struct IdeaHintRow {
    const char *name;
    const char *area;
    bool        missable; // can be lost for good as the story goes on
    const char *text;
};

// One townsperson of the community's list: where to find them, and whether they can join the town's cast.
struct NpcRow {
    const char *name;
    const char *area;
    const char *where;
    const char *chapter;
    bool        recruitable;
};

const std::span<const NpcRow> NpcRows();

// A photo worth a warning: a scoop (a photo of an enemy or moment) or an idea that can be lost for good.
struct AlertRow {
    int         photo_no; // the game's number for it (neta_id)
    const char *name;
    const char *area;
    bool        scoop;
    bool        missable;
    const char *text;
};

const std::span<const AlertRow> AlertRows();

// The hints, in the list's order (generated; see scripts/gen_idea_hints.py).
const std::span<const IdeaHintRow> IdeaHintRows();

} // namespace thor
