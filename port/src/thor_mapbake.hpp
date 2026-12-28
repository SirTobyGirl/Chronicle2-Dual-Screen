#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

// The lower screen's 3D map: a small textured model of a map, made on the device from the game's own converted data
// (the user's disc). Nothing here is shipped: the pieces are read from the data the app already holds, put where the map's
// scene file places them, and their pictures kept apart (each repeats where the model's coordinates run past 1). Ported from scripts/bake_map.py (the prototype that
// shows the result as a picture on the PC); the file format that script writes is not used on the device, the model is made
// in memory on a worker thread.
namespace thor::mapbake {

struct Vertex {
    float x, y, z;
    float u, v;         // the model's own texture coordinates (they may run past 1: the picture repeats)
    int   texture = -1; // index into Baked::textures, the same for a triangle's three corners
    int   paint = -1;   // index into Model::paints, or -1 for the picture's own colours
};

// One of the map's pictures, as the game's converted data holds it (larger than 256 on a side are halved down to that).
struct Texture {
    uint32_t             width = 0, height = 0;
    std::vector<uint8_t> rgba; // RGBA8
};

// A surface the scene gives a colour of its own, and which of its part's colours the player's paint changes (-1: none).
struct Paint {
    int   colour = -1;
    float rgb[3] = {1, 1, 1};
};

struct Model {
    std::vector<Vertex> verts; // three per triangle
    std::vector<Paint>  paints;
};

struct Instance {
    int   model = 0;
    int   spinner = -1; // index into Baked::spinners, or -1
    float m[12] = {};   // 3x4, row-major: the instance's own placement inside its part
};

struct Part {
    std::string           name;
    std::vector<Instance> instances;
};

struct Placement {
    enum Look : uint8_t {
        Plain,
        River,  // sunken faces are water
        Fits,   // the piece in the player's hand, where it can stand
        Refused // and where it cannot
    };

    int   part = 0;
    float m[12] = {};
    float paint[4][4] = {}; // the colours painted on it; a fourth number of 0 leaves a colour as it was made
    Look  look = Plain;

    bool operator==(const Placement &) const = default;
};

// Something the scene turns, a whole piece or one frame of it (a gauge's needle): its euler angles (radians) are param at the
// start and change by speed every game tick, as the game's own CObjAnime does.
struct Spinner {
    enum Mode {
        Loop,    // on and on
        Hold,    // until `span` ticks are over, then it stays
        Repeat,  // `span` ticks, then from the start again
        PingPong // `span` ticks there and as many back
    } mode = Loop;

    float param[3] = {0, 0, 0};
    float speed[3] = {0, 0, 0};
    float span = 0;

    void Angles(float ticks, float out[3]) const;
};

struct Mark {
    enum Kind {
        Exit,
        Ladder,
        Other
    } kind = Other;

    float       x = 0, y = 0, z = 0;
    std::string name;
};

struct Baked {
    std::string            map;
    std::vector<Model>     models;
    std::vector<Part>      parts;
    std::vector<Placement> placements; // a fixed map's; a dungeon floor has none (the game places its parts)
    std::vector<Spinner>   spinners;
    std::vector<Mark>      marks;
    std::vector<Texture>   textures;

    int PartIndex(const std::string &name) const;
};

// A name with a "*" after it (a town the player builds) gets every part of its scene, not only those the scene places.
// Asks for the map's model to be made, if it has not been. Returns it once it is ready, null while it is being made or if it
// could not be (a map without a scene file). Cheap to call every frame.
std::shared_ptr<const Baked> Get(const std::string &map);

// Applies a 3x4 row-major matrix to a point.
void Transform(const float m[12], float x, float y, float z, float out[3]);
// a * b for 3x4 row-major matrices (b applied first).
void Multiply(const float a[12], const float b[12], float out[12]);

} // namespace thor::mapbake
