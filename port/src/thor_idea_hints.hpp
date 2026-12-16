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

// The hints, in the list's order (generated; see scripts/gen_idea_hints.py).
const std::span<const IdeaHintRow> IdeaHintRows();

} // namespace thor
