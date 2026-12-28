#include "thor_mapbake.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <compare>
#include <cstring>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>

#include "funcpoint.hpp"
#include "log/log.hpp"
#include "platform/datapacks.hpp"
#include "platform/vfs.hpp"

namespace thor::mapbake {

void Transform(const float m[12], float x, float y, float z, float out[3]) {
    out[0] = m[0] * x + m[1] * y + m[2] * z + m[3];
    out[1] = m[4] * x + m[5] * y + m[6] * z + m[7];
    out[2] = m[8] * x + m[9] * y + m[10] * z + m[11];
}

void Multiply(const float a[12], const float b[12], float out[12]) {
    float r[12];
    for (int row = 0; row < 3; row++) {
        for (int col = 0; col < 3; col++) {
            r[row * 4 + col] = a[row * 4] * b[col] + a[row * 4 + 1] * b[4 + col] + a[row * 4 + 2] * b[8 + col];
        }
        r[row * 4 + 3] = a[row * 4] * b[3] + a[row * 4 + 1] * b[7] + a[row * 4 + 2] * b[11] + a[row * 4 + 3];
    }
    std::memcpy(out, r, sizeof r);
}

void Spinner::Angles(float ticks, float out[3]) const {
    switch (mode) {
        case Loop:
            break;
        case Hold:
            ticks = std::min(ticks, span);
            break;
        case Repeat:
            ticks = span > 0.0f ? std::fmod(ticks, span) : 0.0f;
            break;
        case PingPong:
            ticks = span > 0.0f ? span - std::abs(std::fmod(ticks, span * 2.0f) - span) : 0.0f;
            break;
    }
    for (int i = 0; i < 3; i++) {
        out[i] = param[i] + speed[i] * ticks;
    }
}

int Baked::PartIndex(const std::string &name) const {
    for (size_t i = 0; i < parts.size(); i++) {
        if (parts[i].name == name) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

namespace {

using Json = nlohmann::json;

// 4x4 row-major doubles, for composing the nodes of a model.
struct M4 {
    double m[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
};

M4 Mul(const M4 &a, const M4 &b) {
    M4 r;
    for (int i = 0; i < 4; i++) {
        for (int j = 0; j < 4; j++) {
            double s = 0;
            for (int k = 0; k < 4; k++) {
                s += a.m[i * 4 + k] * b.m[k * 4 + j];
            }
            r.m[i * 4 + j] = s;
        }
    }
    return r;
}

M4 FromQuat(double x, double y, double z, double w) {
    M4 r;
    r.m[0] = 1 - 2 * (y * y + z * z);
    r.m[1] = 2 * (x * y - z * w);
    r.m[2] = 2 * (x * z + y * w);
    r.m[4] = 2 * (x * y + z * w);
    r.m[5] = 1 - 2 * (x * x + z * z);
    r.m[6] = 2 * (y * z - x * w);
    r.m[8] = 2 * (x * z - y * w);
    r.m[9] = 2 * (y * z + x * w);
    r.m[10] = 1 - 2 * (x * x + y * y);
    return r;
}

M4 NodeMatrix(const Json &node) {
    if (node.contains("matrix")) {
        M4 r;
        for (int i = 0; i < 4; i++) { // glTF stores columns
            for (int j = 0; j < 4; j++) {
                r.m[j * 4 + i] = node["matrix"][i * 4 + j].get<double>();
            }
        }
        return r;
    }
    M4 s;
    if (node.contains("scale")) {
        for (int i = 0; i < 3; i++) {
            s.m[i * 5] = node["scale"][i].get<double>();
        }
    }
    M4 r = s;
    if (node.contains("rotation")) {
        const auto &q = node["rotation"];
        r = Mul(FromQuat(q[0].get<double>(), q[1].get<double>(), q[2].get<double>(), q[3].get<double>()), s);
    }
    if (node.contains("translation")) {
        for (int i = 0; i < 3; i++) {
            r.m[i * 4 + 3] = node["translation"][i].get<double>();
        }
    }
    return r;
}

// Rz * Ry * Rx * S with a translation, as the scene files' euler angles are used.
M4 EulerMatrix(const Json &rot, const Json &scale, const Json &pos) {
    const double rx = rot[0].get<double>(), ry = rot[1].get<double>(), rz = rot[2].get<double>();
    const double cx = std::cos(rx), sx = std::sin(rx), cy = std::cos(ry), sy = std::sin(ry), cz = std::cos(rz), sz = std::sin(rz);
    M4           Rx, Ry, Rz, S;
    Rx.m[5] = cx, Rx.m[6] = -sx, Rx.m[9] = sx, Rx.m[10] = cx;
    Ry.m[0] = cy, Ry.m[2] = sy, Ry.m[8] = -sy, Ry.m[10] = cy;
    Rz.m[0] = cz, Rz.m[1] = -sz, Rz.m[4] = sz, Rz.m[5] = cz;
    S.m[0] = scale[0].get<double>(), S.m[5] = scale[1].get<double>(), S.m[10] = scale[2].get<double>();
    M4 r = Mul(Mul(Mul(Rz, Ry), Rx), S);
    for (int i = 0; i < 3; i++) {
        r.m[i * 4 + 3] = pos[i].get<double>();
    }
    return r;
}

void To34(const M4 &a, float out[12]) {
    for (int i = 0; i < 12; i++) {
        out[i] = static_cast<float>(a.m[i]);
    }
}

std::string NormPath(const std::string &base, const std::string &rel) {
    std::string              dir = base.substr(0, base.rfind('/') == std::string::npos ? 0 : base.rfind('/'));
    std::vector<std::string> parts;
    std::string              all = dir + "/" + rel;
    size_t                   start = 0;
    while (start <= all.size()) {
        size_t end = all.find('/', start);
        if (end == std::string::npos) {
            end = all.size();
        }
        const std::string part = all.substr(start, end - start);
        if (part == "..") {
            if (!parts.empty()) {
                parts.pop_back();
            }
        } else if (!part.empty() && part != ".") {
            parts.push_back(part);
        }
        start = end + 1;
    }
    std::string out;
    for (const auto &p : parts) {
        out += (out.empty() ? "" : "/") + p;
    }
    return out;
}

// What the baker reads from: the game's base data, by name.
struct Files {
    std::shared_ptr<const vfs::Mount>       mount;
    std::unordered_map<std::string, size_t> index; // exact name -> entry

    bool Build() {
        mount = datapacks::Base();
        if (!mount) {
            return false;
        }
        const size_t count = mount->Count();
        index.reserve(count);
        for (size_t i = 0; i < count; i++) {
            index.emplace(mount->Name(i), i);
        }
        return true;
    }

    bool Exists(const std::string &name) const { return index.count(name) != 0; }

    bool Read(const std::string &name, std::vector<uint8_t> &bytes) const {
        const auto found = index.find(name);
        return found != index.end() && mount->Read(found->second, bytes, 256ull * 1024 * 1024);
    }

    std::optional<std::string> FindSuffix(const std::string &prefix, const std::string &suffix) const {
        std::optional<std::string> best;
        for (const auto &entry : index) {
            const std::string &n = entry.first;
            if (n.size() >= suffix.size() && n.compare(n.size() - suffix.size(), suffix.size(), suffix) == 0 && n.compare(0, prefix.size(), prefix) == 0) {
                if (!best || n < *best) {
                    best = n;
                }
            }
        }
        return best;
    }
};

Json ReadJson(const Files &files, const std::string &name) {
    std::vector<uint8_t> bytes;
    if (!files.Read(name, bytes)) {
        return Json();
    }
    return Json::parse(bytes.begin(), bytes.end(), nullptr, false);
}

struct RawTri {
    float pos[3][3];
    float uv[3][2];
    int   texture; // index into the baker's texture list, or -1
    bool  fades;   // a corner's own alpha is nothing
    int   light;   // the sheet of added light it belongs to (RawModel::lights), or -1
    int   paint;   // the painted surface it is part of, or -1
};

struct RawModel {
    std::vector<RawTri> tris;
    int                 lights = 0; // sheets the game adds to what is behind them
};

// A material of a frame that the scene paints: the material_no-th of those the frame uses.
struct PaintedMaterial {
    std::string frame;
    int         material = 0;
    int         colour = -1;
    float       rgb[3] = {1, 1, 1};
    auto        operator<=>(const PaintedMaterial &) const = default;
};

// How a frame is mixed with what is behind it, from the flags after "--" in its name (read as mgSetFrameAttr does).
enum class Mix {
    Unsaid,
    Plain,
    Add,
    Subtract
};

Mix MixOf(const std::string &name) {
    const size_t marker = name.find("--");
    if (marker == std::string::npos) {
        return Mix::Unsaid;
    }
    const auto Lower = [&](size_t at) { return at < name.size() ? static_cast<char>(std::tolower(static_cast<unsigned char>(name[at]))) : '\0'; };
    for (size_t i = marker + 2; i < name.size(); i++) {
        switch (Lower(i)) {
            case 'a': {
                const char first = Lower(i + 1), second = Lower(i + 2);
                if (first == 'p' && second == 'p') {
                    return Mix::Add;
                }
                if (first == 'n' && second == 'n') {
                    return Mix::Subtract;
                }
                if (first == 'o' && second == 'f') {
                    return Mix::Plain;
                }
                i += 2;
                break;
            }
            case 'z':
                i += Lower(i + 1) == 'p' ? 2 : 1;
                break;
            case 'c':
            case 'n':
            case 'f':
            case 's':
            case 'm':
            case 'b':
            case 'o':
                i++;
                break;
            default:
                break;
        }
    }
    return Mix::Unsaid;
}

struct Gltf {
    Json                 doc;
    std::vector<uint8_t> bin;
    std::string          path;

    bool Load(const Files &files, const std::string &p) {
        path = p;
        doc = ReadJson(files, p);
        if (doc.is_discarded() || doc.is_null() || !doc.contains("buffers") || doc["buffers"].empty()) {
            return false;
        }
        return files.Read(NormPath(p, doc["buffers"][0]["uri"].get<std::string>()), bin);
    }

    // The accessor's values as doubles, `width` per element.
    bool Accessor(int index, std::vector<double> &out, int &width) const {
        const Json       &a = doc["accessors"][index];
        const Json       &view = doc["bufferViews"][a["bufferView"].get<int>()];
        const std::string type = a["type"].get<std::string>();
        width = type == "SCALAR" ? 1 : type == "VEC2" ? 2
                                   : type == "VEC3"   ? 3
                                                      : 4;
        const int    component = a["componentType"].get<int>();
        const size_t size = component == 5126 || component == 5125 ? 4 : component == 5123 || component == 5122 ? 2
                                                                                                                : 1;
        const size_t count = a["count"].get<size_t>();
        const size_t offset = (view.contains("byteOffset") ? view["byteOffset"].get<size_t>() : 0) + (a.contains("byteOffset") ? a["byteOffset"].get<size_t>() : 0);
        const size_t item = size * static_cast<size_t>(width);
        const size_t stride = view.contains("byteStride") && view["byteStride"].get<size_t>() != 0 ? view["byteStride"].get<size_t>() : item;
        if (offset + stride * (count ? count - 1 : 0) + item > bin.size()) {
            return false;
        }
        out.resize(count * static_cast<size_t>(width));
        for (size_t i = 0; i < count; i++) {
            for (int c = 0; c < width; c++) {
                const uint8_t *p = bin.data() + offset + i * stride + static_cast<size_t>(c) * size;
                double         v = 0;
                switch (component) {
                    case 5126: {
                        float f;
                        std::memcpy(&f, p, 4);
                        v = f;
                        break;
                    }
                    case 5125: {
                        uint32_t u;
                        std::memcpy(&u, p, 4);
                        v = u;
                        break;
                    }
                    case 5123: {
                        uint16_t u;
                        std::memcpy(&u, p, 2);
                        v = u;
                        break;
                    }
                    case 5122: {
                        int16_t u;
                        std::memcpy(&u, p, 2);
                        v = u;
                        break;
                    }
                    case 5121:
                        v = *p;
                        break;
                    default:
                        v = static_cast<int8_t>(*p);
                        break;
                }
                out[i * static_cast<size_t>(width) + static_cast<size_t>(c)] = v;
            }
        }
        return true;
    }

    // The node of that name, looked for as the game does (mgCFrame::SearchFrame: names end at "--"), or -1. `parent` becomes the
    // transform it hangs from.
    int FindNode(const std::string &name, M4 &parent) const {
        if (!doc.contains("scenes") || !doc.contains("nodes")) {
            return -1;
        }
        const std::string wanted = name.substr(0, name.find("--"));
        auto              Search = [&](auto &&self, int node_index, const M4 &above) -> int {
            const Json       &node = doc["nodes"][node_index];
            const std::string own = node.value("name", "");
            if (own.substr(0, own.find("--")) == wanted) {
                parent = above;
                return node_index;
            }
            if (node.contains("children")) {
                const M4 world = Mul(above, NodeMatrix(node));
                for (const Json &child : node["children"]) {
                    if (const int found = self(self, child.get<int>(), world); found >= 0) {
                        return found;
                    }
                }
            }
            return -1;
        };
        for (const Json &root : doc["scenes"][doc.value("scene", 0)]["nodes"]) {
            if (const int found = Search(Search, root.get<int>(), M4()); found >= 0) {
                return found;
            }
        }
        return -1;
    }

    bool Holds(int node_index, int wanted) const {
        const Json &node = doc["nodes"][node_index];
        if (!node.contains("children")) {
            return false;
        }
        return std::any_of(node["children"].begin(), node["children"].end(),
                           [&](const Json &child) { return child.get<int>() == wanted || Holds(child.get<int>(), wanted); });
    }

    // Every triangle of the model, in the model's own space (the nodes' transforms applied), without the nodes in `cuts` and what
    // hangs from them. With `only` a node, that one and what hangs from it instead, about its own origin. `texture_of` registers a
    // texture path. A frame passes its way of mixing on to what hangs from it; frames that darken what is behind them are left out.
    template <class F>
    void Triangles(RawModel &model, F &&texture_of, int only = -1, const std::vector<int> &cuts = {},
                   const std::vector<PaintedMaterial> &paints = {}) const {
        if (!doc.contains("scenes") || !doc.contains("nodes")) {
            return;
        }
        const Json &scene = doc["scenes"][doc.value("scene", 0)];
        auto        Walk = [&](auto &&self, int node_index, const M4 &parent, Mix above) -> void {
            if (std::find(cuts.begin(), cuts.end(), node_index) != cuts.end()) {
                return;
            }
            const Json &node = doc["nodes"][node_index];
            const M4    world = Mul(parent, NodeMatrix(node));
            const Mix   own = MixOf(node.value("name", ""));
            const Mix   mix = own == Mix::Unsaid ? above : own;
            if (node.contains("mesh") && mix != Mix::Subtract) {
                std::vector<int> materials; // the frame's, in the order it uses them
                for (const Json &prim : doc["meshes"][node["mesh"].get<int>()]["primitives"]) {
                    const int mode = prim.value("mode", 4);
                    if (mode != 4 && mode != 5 && mode != 6) {
                        continue;
                    }
                    std::vector<double> pos, uv, idx;
                    int                 pw = 0, uw = 0, iw = 0;
                    if (!Accessor(prim["attributes"]["POSITION"].get<int>(), pos, pw)) {
                        continue;
                    }
                    const bool          has_uv = prim["attributes"].contains("TEXCOORD_0") && Accessor(prim["attributes"]["TEXCOORD_0"].get<int>(), uv, uw);
                    const size_t        vertex_count = pos.size() / 3;
                    std::vector<double> colour;
                    int                 cw = 0;
                    const bool          has_alpha = prim["attributes"].contains("COLOR_0") &&
                                           Accessor(prim["attributes"]["COLOR_0"].get<int>(), colour, cw) && cw == 4 && colour.size() / 4 >= vertex_count;
                    double faint = 0.05;
                    if (has_alpha) {
                        const int component = doc["accessors"][prim["attributes"]["COLOR_0"].get<int>()]["componentType"].get<int>();
                        faint *= component == 5121 ? 255.0 : (component == 5123 ? 65535.0 : 1.0);
                    }
                    std::vector<uint32_t> indices;
                    if (prim.contains("indices") && Accessor(prim["indices"].get<int>(), idx, iw)) {
                        for (double d : idx) {
                            indices.push_back(static_cast<uint32_t>(d));
                        }
                    } else {
                        for (size_t i = 0; i < vertex_count; i++) {
                            indices.push_back(static_cast<uint32_t>(i));
                        }
                    }
                    std::vector<std::array<uint32_t, 3>> tris;
                    if (mode == 4) {
                        for (size_t i = 0; i + 2 < indices.size(); i += 3) {
                            tris.push_back({indices[i], indices[i + 1], indices[i + 2]});
                        }
                    } else if (mode == 5) {
                        for (size_t i = 0; i + 2 < indices.size(); i++) {
                            tris.push_back(i % 2 == 0 ? std::array<uint32_t, 3>{indices[i], indices[i + 1], indices[i + 2]}
                                                             : std::array<uint32_t, 3>{indices[i + 1], indices[i], indices[i + 2]});
                        }
                    } else {
                        for (size_t i = 1; i + 1 < indices.size(); i++) {
                            tris.push_back({indices[0], indices[i], indices[i + 1]});
                        }
                    }
                    int    texture = -1;
                    double alpha = 1.0;
                    if (prim.contains("material")) {
                        const Json &mat = doc["materials"][prim["material"].get<int>()];
                        if (mat.contains("pbrMetallicRoughness")) {
                            const Json &pbr = mat["pbrMetallicRoughness"];
                            if (pbr.contains("baseColorFactor")) {
                                alpha = pbr["baseColorFactor"][3].get<double>();
                            }
                            if (pbr.contains("baseColorTexture")) {
                                const Json &t = doc["textures"][pbr["baseColorTexture"]["index"].get<int>()];
                                const Json &image = doc["images"][t["source"].get<int>()];
                                texture = texture_of(NormPath(path, image["uri"].get<std::string>()));
                            }
                        }
                    }
                    int paint = -1;
                    if (!paints.empty() && prim.contains("material")) {
                        const int  id = prim["material"].get<int>();
                        const auto used = std::find(materials.begin(), materials.end(), id);
                        const int  number = static_cast<int>(used - materials.begin());
                        if (used == materials.end()) {
                            materials.push_back(id);
                        }
                        const std::string frame = node.value("name", "");
                        for (size_t i = 0; i < paints.size(); i++) {
                            if (paints[i].material == number && paints[i].frame == frame.substr(0, paints[i].frame.size()) &&
                                (frame.size() == paints[i].frame.size() || frame.compare(paints[i].frame.size(), 2, "--") == 0)) {
                                paint = static_cast<int>(i);
                            }
                        }
                    }
                    if (alpha < 0.3) {
                        continue;
                    }
                    const int light = mix == Mix::Add ? model.lights++ : -1;
                    for (const auto &t : tris) {
                        RawTri r;
                        r.light = light;
                        r.texture = texture;
                        r.paint = paint;
                        r.fades = false;
                        bool ok = true;
                        for (int k = 0; k < 3; k++) {
                            if (t[static_cast<size_t>(k)] >= vertex_count) {
                                ok = false;
                                break;
                            }
                            r.fades = r.fades || (has_alpha && colour[t[static_cast<size_t>(k)] * 4 + 3] <= faint);
                            const double *p = &pos[t[static_cast<size_t>(k)] * 3];
                            r.pos[k][0] = static_cast<float>(world.m[0] * p[0] + world.m[1] * p[1] + world.m[2] * p[2] + world.m[3]);
                            r.pos[k][1] = static_cast<float>(world.m[4] * p[0] + world.m[5] * p[1] + world.m[6] * p[2] + world.m[7]);
                            r.pos[k][2] = static_cast<float>(world.m[8] * p[0] + world.m[9] * p[1] + world.m[10] * p[2] + world.m[11]);
                            r.uv[k][0] = has_uv && t[static_cast<size_t>(k)] * 2 + 1 < uv.size() ? static_cast<float>(uv[t[static_cast<size_t>(k)] * 2]) : 0.0f;
                            r.uv[k][1] = has_uv && t[static_cast<size_t>(k)] * 2 + 1 < uv.size() ? static_cast<float>(uv[t[static_cast<size_t>(k)] * 2 + 1]) : 0.0f;
                        }
                        if (!ok) {
                            continue;
                        }
                        const float ax = r.pos[1][0] - r.pos[0][0], ay = r.pos[1][1] - r.pos[0][1], az = r.pos[1][2] - r.pos[0][2];
                        const float bx = r.pos[2][0] - r.pos[0][0], by = r.pos[2][1] - r.pos[0][1], bz = r.pos[2][2] - r.pos[0][2];
                        const float cx = ay * bz - az * by, cy = az * bx - ax * bz, cz = ax * by - ay * bx;
                        if (std::sqrt(cx * cx + cy * cy + cz * cz) / 2.0f < 0.5f) {
                            continue; // too small to show on a map
                        }
                        model.tris.push_back(r);
                    }
                }
            }
            if (node.contains("children")) {
                for (const Json &child : node["children"]) {
                    self(self, child.get<int>(), world, mix);
                }
            }
        };
        if (only >= 0) {
            const M4 own = NodeMatrix(doc["nodes"][only]);
            M4       back;
            for (int i = 0; i < 3; i++) {
                back.m[i * 4 + 3] = -own.m[i * 4 + 3];
            }
            Walk(Walk, only, back, Mix::Unsaid);
            return;
        }
        for (const Json &root : scene["nodes"]) {
            Walk(Walk, root.get<int>(), M4(), Mix::Unsaid);
        }
    }
};

// What an anime point does to the angles, or nothing if it leaves them alone here: the hands of a clock, what looks at the player
// and what trembles stay as they were built.
std::optional<Spinner> MakeSpinner(const Json &anime) {
    // The game keeps these in degrees (CObjAnime::SetParam turns them into radians for the frame).
    constexpr float kRadians = 3.14159265f / 180.0f;
    const char     *axes[3][3] = {
        {"param_x", "speed_x", "end_x"},
        {"param_y", "speed_y", "end_y"},
        {"param_z", "speed_z", "end_z"}
    };
    Spinner s;
    float   span = -1.0f; // until the first axis is past its end, which stops all three (CheckOver)
    for (int i = 0; i < 3; i++) {
        const float param = anime.value(axes[i][0], 0.0f), speed = anime.value(axes[i][1], 0.0f), end = anime.value(axes[i][2], 0.0f);
        s.param[i] = param * kRadians;
        s.speed[i] = speed * kRadians;
        if (speed != 0.0f) {
            const float ticks = std::max(0.0f, (end - param) / speed);
            span = span < 0.0f ? ticks : std::min(span, ticks);
        }
    }
    if (span < 0.0f) {
        return std::nullopt;
    }
    s.span = span;
    switch (anime.value("mode", 0)) {
        case OBJ_ANIME_MODE_LOOP:
            s.mode = Spinner::Loop;
            break;
        case OBJ_ANIME_MODE_STOP:
            s.mode = Spinner::Hold;
            break;
        case OBJ_ANIME_MODE_REPEAT:
            s.mode = Spinner::Repeat;
            break;
        case OBJ_ANIME_MODE_PINGPONG:
            s.mode = Spinner::PingPong;
            break;
        default:
            return std::nullopt;
    }
    return s;
}

// A light beam: pure white across the face and faded away at one end. The game adds these to the picture behind them; drawn
// here they would be solid bars across the map (the shafts of light in Rainbow Butterfly Wood).
bool IsLightBeam(const RawTri &t, const Texture &picture) {
    if (!t.fades) {
        return false;
    }
    auto White = [&](float u, float v) {
        const auto     x = std::min(picture.width - 1, static_cast<uint32_t>((u - std::floor(u)) * static_cast<float>(picture.width)));
        const auto     y = std::min(picture.height - 1, static_cast<uint32_t>((v - std::floor(v)) * static_cast<float>(picture.height)));
        const uint8_t *texel = &picture.rgba[(static_cast<size_t>(y) * picture.width + x) * 4];
        return texel[0] >= 245 && texel[1] >= 245 && texel[2] >= 245;
    };
    return White(t.uv[0][0], t.uv[0][1]) && White(t.uv[1][0], t.uv[1][1]) && White(t.uv[2][0], t.uv[2][1]) &&
           White((t.uv[0][0] + t.uv[1][0] + t.uv[2][0]) / 3.0f, (t.uv[0][1] + t.uv[1][1] + t.uv[2][1]) / 3.0f);
}

// Whether a face of added light has black in its picture, looked for at its corners, along its edges and in its middle. Black adds
// nothing in the game, but drawn here it would cover what is behind.
bool ShowsBlack(const RawTri &t, const Texture &picture) {
    constexpr int kSteps = 4;
    for (int i = 0; i <= kSteps; i++) {
        for (int j = 0; i + j <= kSteps; j++) {
            const float    a = static_cast<float>(i) / kSteps, b = static_cast<float>(j) / kSteps, c = 1.0f - a - b;
            const float    u = a * t.uv[0][0] + b * t.uv[1][0] + c * t.uv[2][0], v = a * t.uv[0][1] + b * t.uv[1][1] + c * t.uv[2][1];
            const auto     x = std::min(picture.width - 1, static_cast<uint32_t>((u - std::floor(u)) * static_cast<float>(picture.width)));
            const auto     y = std::min(picture.height - 1, static_cast<uint32_t>((v - std::floor(v)) * static_cast<float>(picture.height)));
            const uint8_t *texel = &picture.rgba[(static_cast<size_t>(y) * picture.width + x) * 4];
            if (texel[3] >= 16 && std::max(texel[0], std::max(texel[1], texel[2])) <= 16) {
                return true;
            }
        }
    }
    return false;
}

std::shared_ptr<const Baked> BakeMap(const std::string &asked) {
    const bool        every_part = !asked.empty() && asked.back() == '*';
    const std::string name = every_part ? asked.substr(0, asked.size() - 1) : asked;
    Files files;
    if (!files.Build()) {
        return nullptr;
    }
    const auto scene_path = files.FindSuffix("gameplay/map/", "/" + name + ".map.json");
    if (!scene_path) {
        CT_LOG_INFO(Menu, "thor: no scene file for map {}", name);
        return nullptr;
    }
    const Json scene = ReadJson(files, *scene_path);
    if (scene.is_discarded() || scene.is_null() || !scene.contains("info")) {
        return nullptr;
    }
    std::string map_dir = scene_path->substr(std::strlen("gameplay/"));
    map_dir = map_dir.substr(0, map_dir.rfind('/'));
    std::vector<std::string> pcp_dirs;
    if (scene["info"].contains("model_packs")) {
        for (const Json &pack : scene["info"]["model_packs"]) {
            pcp_dirs.push_back(map_dir + "/" + name + ".mpk/" + pack.get<std::string>());
        }
    }

    std::map<std::string, const Json *> parts;
    if (scene.contains("parts")) {
        for (const Json &part : scene["parts"]) {
            parts[part["name"].get<std::string>()] = &part;
        }
    }
    std::vector<const Json *> placements;
    if (scene.contains("placements")) {
        for (const Json &p : scene["placements"]) {
            if (p.value("show", 1)) {
                placements.push_back(&p);
            }
        }
    }
    if (every_part && name == "g00") {
        placements.clear(); // the shared pieces are no place of their own
    }
    std::vector<std::string> wanted;
    if (placements.empty() || every_part) {
        for (const auto &entry : parts) {
            if (entry.second->contains("pieces") && !(*entry.second)["pieces"].empty()) {
                wanted.push_back(entry.first);
            }
        }
    } else {
        std::unordered_set<std::string> seen;
        for (const Json *p : placements) {
            const std::string def = (*p)["definition"].get<std::string>();
            if (seen.insert(def).second) {
                wanted.push_back(def);
            }
        }
    }

    // What the scene turns: anime points name a part, one of its pieces and mostly a frame of that piece, which then turns alone.
    std::map<std::pair<std::string, std::string>, std::map<std::string, const Json *>> spin_by_piece;
    auto                                                                               CollectSpins = [&](const Json &points, const std::string *part_name) {
        for (const Json &point : points) {
            if (point.value("type", "") == "anime" && point.contains("anime") && point["anime"].value("kind", 0) == 2) {
                const Json &a = point["anime"];
                spin_by_piece[{part_name ? *part_name : a.value("parts_name", ""), a.value("piece_name", "")}][a.value("frame_name", "")] = &a;
            }
        }
    };
    if (scene.contains("func_points")) {
        CollectSpins(scene["func_points"], nullptr);
    }

    auto baked = std::make_shared<Baked>();
    baked->map = name;

    struct Wanted {
        std::string                  path;
        int                          only = -1; // one node of it
        std::vector<int>             cuts;      // or all but these
        std::vector<PaintedMaterial> paints;    // its painted surfaces
        auto                         operator<=>(const Wanted &) const = default;
    };

    std::vector<Wanted>   model_list;
    std::map<Wanted, int> model_index;
    auto                  ModelOf = [&](const Wanted &model) {
        const auto [entry, added] = model_index.try_emplace(model, static_cast<int>(model_list.size()));
        if (added) {
            model_list.push_back(model);
        }
        return entry->second;
    };
    auto AddSpinner = [&](const Spinner &s) {
        baked->spinners.push_back(s);
        return static_cast<int>(baked->spinners.size()) - 1;
    };

    // The map's own floor model: map/.../<name>.gltf outside the model packs.
    std::optional<std::string> floor;
    for (const auto &entry : files.index) {
        const std::string &n = entry.first;
        const std::string  tail = "/" + name + ".gltf";
        if (n.compare(0, 4, "map/") == 0 && n.size() >= tail.size() && n.compare(n.size() - tail.size(), tail.size(), tail) == 0 &&
            n.find("mpk") == std::string::npos && (!floor || n < *floor)) {
            floor = n;
        }
    }
    if (floor) {
        Part part;
        part.name = "__floor__";
        Instance instance;
        instance.model = ModelOf({*floor, -1, {}, {}});
        const M4 identity;
        To34(identity, instance.m);
        part.instances.push_back(instance);
        baked->parts.push_back(part);
    }
    for (const std::string &pname : wanted) {
        const auto found = parts.find(pname);
        if (found == parts.end() || !found->second->contains("pieces")) {
            continue;
        }
        if (found->second->contains("func_points")) {
            CollectSpins((*found->second)["func_points"], &pname);
        }
        Part part;
        part.name = pname;
        for (const Json &piece : (*found->second)["pieces"]) {
            if (!piece.value("show", 1) || piece.value("model", "").empty()) {
                continue;
            }
            if (every_part && piece.contains("time") && piece["time"].size() == 2 && piece["time"][0].get<float>() > piece["time"][1].get<float>()) {
                continue; // what a house shows at night, in the place of what it shows by day
            }
            std::string model;
            for (const std::string &pcp : pcp_dirs) {
                if (files.Exists(pcp + "/" + piece["model"].get<std::string>())) {
                    model = pcp + "/" + piece["model"].get<std::string>();
                }
            }
            if (model.empty()) {
                continue;
            }
            const M4 own = EulerMatrix(piece["rotation"], piece["scale"], piece["position"]);
            Instance instance;
            Wanted   rest{model, -1, {}, {}};
            if (piece.contains("materials") && piece["materials"].contains("entries")) {
                for (const Json &entry : piece["materials"]["entries"]) {
                    PaintedMaterial painted{entry.value("frame", ""), entry.value("material_no", 0), entry.value("color_no", -1)};
                    for (size_t c = 0; c < 3 && entry.contains("color") && c < entry["color"].size(); c++) {
                        painted.rgb[c] = entry["color"][c].get<float>();
                    }
                    rest.paints.push_back(std::move(painted));
                }
            }
            To34(own, instance.m);
            const auto spin = spin_by_piece.find({pname, piece.value("name", "")});
            if (spin != spin_by_piece.end()) {
                struct Turning {
                    Spinner spinner;
                    M4      parent;
                };

                std::map<int, Turning> turning; // by node
                Gltf                   g;
                const bool             loaded = g.Load(files, model);
                for (const auto &[frame, anime] : spin->second) {
                    const std::optional<Spinner> s = MakeSpinner(*anime);
                    if (!s) {
                        continue;
                    }
                    M4        parent;
                    const int node = loaded && !frame.empty() ? g.FindNode(frame, parent) : -1;
                    if (node >= 0) {
                        turning[node] = {*s, parent};
                    } else if (instance.spinner < 0) {
                        instance.spinner = AddSpinner(*s); // no such frame: the game turns the piece
                    }
                }
                if (instance.spinner >= 0) {
                    turning.clear(); // the whole piece turns, and its frames with it
                }
                for (const auto &[node, turn] : turning) {
                    // One that hangs from another goes round with that.
                    if (std::any_of(turning.begin(), turning.end(), [&, inner = node](const auto &other) { return g.Holds(other.first, inner); })) {
                        continue;
                    }
                    rest.cuts.push_back(node);
                    const M4 local = NodeMatrix(g.doc["nodes"][node]);
                    M4       place;
                    for (int i = 0; i < 3; i++) {
                        place.m[i * 4 + 3] = local.m[i * 4 + 3];
                    }
                    Instance frame;
                    frame.model = ModelOf({model, node, {}, rest.paints});
                    frame.spinner = AddSpinner(turn.spinner);
                    To34(Mul(Mul(own, turn.parent), place), frame.m);
                    part.instances.push_back(frame);
                }
            }
            instance.model = ModelOf(rest);
            part.instances.push_back(instance);
        }
        if (!part.instances.empty()) {
            baked->parts.push_back(std::move(part));
        }
    }

    // The models, their textures listed as they are met.
    std::vector<std::string>   textures;
    std::map<std::string, int> texture_index;
    auto                       TextureOf = [&](const std::string &path) {
        if (!files.Exists(path)) {
            return -1;
        }
        const auto found = texture_index.find(path);
        if (found != texture_index.end()) {
            return found->second;
        }
        textures.push_back(path);
        texture_index[path] = static_cast<int>(textures.size()) - 1;
        return static_cast<int>(textures.size()) - 1;
    };
    std::vector<RawModel> raw(model_list.size());
    for (size_t i = 0; i < model_list.size(); i++) {
        Gltf g;
        if (g.Load(files, model_list[i].path)) {
            g.Triangles(raw[i], TextureOf, model_list[i].only, model_list[i].cuts, model_list[i].paints);
        }
    }

    // Each picture is kept whole (halved down to at most 256 a side) with its alpha, for the panel to repeat and filter.
    baked->textures.resize(textures.size());
    for (size_t i = 0; i < textures.size(); i++) {
        std::vector<uint8_t> png, rgba;
        uint32_t             w = 0, h = 0;
        std::string          error;
        if (!files.Read(textures[i], png) || !datapacks::DecodePng(png, w, h, rgba, error) || w == 0 || h == 0) {
            continue;
        }
        while (w > 256 || h > 256) {
            const uint32_t       nw = std::max(1u, w / 2), nh = std::max(1u, h / 2);
            std::vector<uint8_t> half(static_cast<size_t>(nw) * nh * 4);
            for (uint32_t y = 0; y < nh; y++) {
                for (uint32_t x = 0; x < nw; x++) {
                    for (int c = 0; c < 4; c++) {
                        const uint32_t x1 = std::min(w - 1, x * 2 + 1), y1 = std::min(h - 1, y * 2 + 1);
                        const uint32_t sum = rgba[(static_cast<size_t>(y * 2) * w + x * 2) * 4 + c] + rgba[(static_cast<size_t>(y * 2) * w + x1) * 4 + c] +
                                             rgba[(static_cast<size_t>(y1) * w + x * 2) * 4 + c] + rgba[(static_cast<size_t>(y1) * w + x1) * 4 + c];
                        half[(static_cast<size_t>(y) * nw + x) * 4 + c] = static_cast<uint8_t>(sum / 4);
                    }
                }
            }
            rgba.swap(half);
            w = nw;
            h = nh;
        }
        baked->textures[i].width = w;
        baked->textures[i].height = h;
        baked->textures[i].rgba = std::move(rgba);
    }
    baked->models.resize(raw.size());
    size_t beams = 0, glows = 0;
    for (size_t i = 0; i < raw.size(); i++) {
        for (const PaintedMaterial &painted : model_list[i].paints) {
            baked->models[i].paints.push_back({painted.colour, {painted.rgb[0], painted.rgb[1], painted.rgb[2]}});
        }
        // Sheets of added light that fade to black (a lamp's glow on the floor) are left out whole; water and waterfalls, added too
        // but without black, stay.
        std::vector<int> faces(static_cast<size_t>(raw[i].lights)), black(static_cast<size_t>(raw[i].lights));
        for (const RawTri &t : raw[i].tris) {
            if (t.light >= 0 && t.texture >= 0 && static_cast<size_t>(t.texture) < baked->textures.size() && baked->textures[static_cast<size_t>(t.texture)].width != 0) {
                faces[static_cast<size_t>(t.light)]++;
                black[static_cast<size_t>(t.light)] += ShowsBlack(t, baked->textures[static_cast<size_t>(t.texture)]) ? 1 : 0;
            }
        }
        for (const RawTri &t : raw[i].tris) {
            if (t.texture < 0 || static_cast<size_t>(t.texture) >= baked->textures.size() || baked->textures[static_cast<size_t>(t.texture)].width == 0) {
                continue; // no picture to show (collision hulls and helper planes)
            }
            if (IsLightBeam(t, baked->textures[static_cast<size_t>(t.texture)])) {
                beams++;
                continue;
            }
            if (t.light >= 0 && black[static_cast<size_t>(t.light)] * 3 >= faces[static_cast<size_t>(t.light)]) {
                glows++;
                continue;
            }
            for (int k = 0; k < 3; k++) {
                Vertex v;
                v.x = t.pos[k][0], v.y = t.pos[k][1], v.z = t.pos[k][2];
                v.u = t.uv[k][0];
                v.v = t.uv[k][1];
                v.texture = t.texture;
                v.paint = t.paint;
                baked->models[i].verts.push_back(v);
            }
        }
    }

    for (const Json *p : placements) {
        const int index = baked->PartIndex((*p)["definition"].get<std::string>());
        if (index < 0) {
            continue;
        }
        Placement placement;
        placement.part = index;
        To34(EulerMatrix((*p)["rotation"], (*p)["scale"], (*p)["position"]), placement.m);
        baked->placements.push_back(placement);
    }
    if (floor && !baked->parts.empty() && baked->parts[0].name == "__floor__") {
        Placement placement;
        placement.part = 0;
        To34(M4(), placement.m);
        baked->placements.insert(baked->placements.begin(), placement);
    }
    if (scene.contains("func_points")) {
        for (const Json &point : scene["func_points"]) {
            if (point.value("type", "") != "event") {
                continue;
            }
            Mark mark;
            mark.name = point.value("name", "");
            mark.kind = (mark.name.find("dungeon") != std::string::npos || mark.name.find("street") != std::string::npos ||
                         mark.name.find("goto") != std::string::npos || mark.name.find("door") != std::string::npos ||
                         mark.name.find("exit") != std::string::npos)
                            ? Mark::Exit
                            : ((mark.name.find("ladder") != std::string::npos || mark.name.find("kaidan") != std::string::npos) ? Mark::Ladder : Mark::Other);
            const Json &position = point["transform"]["position"];
            mark.x = position[0].get<float>(), mark.y = position[1].get<float>(), mark.z = position[2].get<float>();
            baked->marks.push_back(mark);
        }
    }
    size_t triangles = 0;
    for (const Model &m : baked->models) {
        triangles += m.verts.size() / 3;
    }
    CT_LOG_INFO(Menu, "thor: baked map {}: {} models ({} triangles), {} parts, {} placed, {} textures, {} spinners, {} light beam and {} glow triangles left out", name, baked->models.size(),
                triangles, baked->parts.size(), baked->placements.size(), textures.size(), baked->spinners.size(), beams, glows);
    return baked;
}

// Several maps the scene holds at once (a town streams its next area in beside it): one model of them all. The scene files
// share the world's coordinates, so their placements go together unchanged; only the indices move.
std::shared_ptr<const Baked> BakeMaps(const std::string &names) {
    auto   merged = std::make_shared<Baked>();
    size_t start = 0;
    while (start <= names.size()) {
        const size_t      end = std::min(names.find('+', start), names.size());
        const std::string name = names.substr(start, end - start);
        start = end + 1;
        if (name.empty()) {
            continue;
        }
        const std::shared_ptr<const Baked> one = BakeMap(name);
        if (!one) {
            continue;
        }
        const int models = static_cast<int>(merged->models.size());
        const int textures = static_cast<int>(merged->textures.size());
        const int parts = static_cast<int>(merged->parts.size());
        const int spinners = static_cast<int>(merged->spinners.size());
        for (Model model : one->models) {
            for (Vertex &v : model.verts) {
                v.texture = v.texture >= 0 ? v.texture + textures : -1;
            }
            merged->models.push_back(std::move(model));
        }
        merged->textures.insert(merged->textures.end(), one->textures.begin(), one->textures.end());
        for (Part part : one->parts) {
            for (Instance &instance : part.instances) {
                instance.model += models;
                instance.spinner = instance.spinner >= 0 ? instance.spinner + spinners : -1;
            }
            merged->parts.push_back(std::move(part));
        }
        merged->spinners.insert(merged->spinners.end(), one->spinners.begin(), one->spinners.end());
        for (Placement placement : one->placements) {
            placement.part += parts;
            merged->placements.push_back(placement);
        }
        merged->marks.insert(merged->marks.end(), one->marks.begin(), one->marks.end());
        merged->map += merged->map.empty() ? one->map : "+" + one->map;
    }
    if (merged->models.empty()) {
        return nullptr;
    }
    return merged;
}

struct State {
    bool                         started = false;
    std::shared_ptr<const Baked> result;
};

std::mutex g_lock;
// Never destroyed: a map may still be baking on its own thread when the game closes.
std::map<std::string, State> &g_states = *new std::map<std::string, State>;

} // namespace

std::shared_ptr<const Baked> Get(const std::string &map) {
    std::lock_guard guard(g_lock);
    State          &state = g_states[map];
    if (!state.started) {
        state.started = true;
        std::thread([map] {
            std::shared_ptr<const Baked> made;
            try {
                made = map.find('+') == std::string::npos ? BakeMap(map) : BakeMaps(map);
            } catch (const std::exception &e) {
                CT_LOG_WARN(Menu, "thor: baking map {} failed: {}", map, e.what());
            }
            std::lock_guard inner(g_lock);
            g_states[map].result = made;
        }).detach();
    }
    return state.result;
}

} // namespace thor::mapbake
