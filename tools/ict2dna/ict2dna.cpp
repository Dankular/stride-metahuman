// Builds a DNA file from ICT-FaceKit's FaceXModel folder (MIT licence, USC Institute for Creative Technologies).
// One DNA mesh per material group and one raw control per expression OBJ. Each control drives joints (jaw and eye
// rotations, face joint translations) and a corrective blend shape holding what the joints do not reproduce.
//   ict2dna <FaceXModel dir> <out.dna>
#include <riglogic/RigLogic.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace fs = std::filesystem;
struct V3 { float x, y, z; };
struct Corner { std::uint32_t position, uv; };
struct Group { std::string name; std::vector<std::vector<Corner>> faces; };

static std::vector<V3> positionsOf(const fs::path& path) {
    std::ifstream in(path);
    std::vector<V3> out;
    for (std::string line; std::getline(in, line);) {
        V3 v;
        if (std::sscanf(line.c_str(), "v %f %f %f", &v.x, &v.y, &v.z) == 3) out.push_back(v);
    }
    return out;
}

// Rig layout. Pivots and weights are derived from the expression data itself.
enum : std::uint16_t { Root, Head, Jaw, EyeL, EyeR, FirstFaceJoint };
constexpr int FaceJoints = 200;
constexpr float Degrees = 57.2957795f;

static V3 operator+(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
static V3 operator-(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
static V3 operator*(V3 a, float k) { return {a.x * k, a.y * k, a.z * k}; }
static float dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

// Rotation about X (axis 0) or Y (axis 1) through pivot, returned as the movement of v.
static V3 turn(V3 v, V3 pivot, int axis, float angle) {
    const V3 r = v - pivot;
    const float c = std::cos(angle), s = std::sin(angle);
    const V3 q = axis == 0 ? V3{r.x, c * r.y - s * r.z, s * r.y + c * r.z}
                           : V3{c * r.x + s * r.z, r.y, -s * r.x + c * r.z};
    return q - r;
}

// Best rigid angle about one axis taking the points `from` to `to` (both already centred on the pivot or centroid).
static float fitAngle(const std::vector<V3>& from, const std::vector<V3>& to, int axis) {
    float sine = 0, cosine = 0;
    for (std::size_t i = 0; i < from.size(); ++i) {
        const V3 a = from[i], b = to[i];
        if (axis == 0) { sine += a.y * b.z - a.z * b.y; cosine += a.y * b.y + a.z * b.z; }
        else { sine += a.z * b.x - a.x * b.z; cosine += a.z * b.z + a.x * b.x; }
    }
    return std::atan2(sine, cosine);
}

struct Influence { std::uint16_t joint; float weight; };

int main(int argc, char** argv) {
    if (argc != 3) { std::fprintf(stderr, "usage: ict2dna <FaceXModel dir> <out.dna>\n"); return 2; }
    const fs::path dir = argv[1];

    const auto neutral = positionsOf(dir / "generic_neutral_mesh.obj");
    std::vector<std::pair<float, float>> uvs;
    std::vector<Group> groups;
    std::ifstream in(dir / "generic_neutral_mesh.obj");
    for (std::string line; std::getline(in, line);) {
        float u, v;
        if (std::sscanf(line.c_str(), "vt %f %f", &u, &v) == 2) uvs.emplace_back(u, v);
        else if (line.rfind("usemtl ", 0) == 0) groups.push_back({line.substr(7, line.find_last_not_of(" \r") - 6), {}});
        else if (line.rfind("f ", 0) == 0 && !groups.empty()) {
            std::istringstream words(line.substr(2));
            std::vector<Corner> face;
            for (std::string word; words >> word;) {
                unsigned p = 0, t = 0;
                if (std::sscanf(word.c_str(), "%u/%u", &p, &t) != 2 || p == 0 || p > neutral.size() || t == 0 || t > uvs.size()) return 1;
                face.push_back({p - 1, t - 1});
            }
            groups.back().faces.push_back(std::move(face));
        }
    }
    if (neutral.empty() || groups.empty()) { std::fprintf(stderr, "no neutral mesh in %s\n", argv[1]); return 1; }

    // Smooth normals from the faces (Newell's method).
    std::vector<V3> normals(neutral.size(), {0, 0, 0});
    for (const auto& g : groups)
        for (const auto& f : g.faces) {
            V3 n{0, 0, 0};
            for (std::size_t i = 0; i < f.size(); ++i) {
                const V3 a = neutral[f[i].position], b = neutral[f[(i + 1) % f.size()].position];
                n.x += (a.y - b.y) * (a.z + b.z); n.y += (a.z - b.z) * (a.x + b.x); n.z += (a.x - b.x) * (a.y + b.y);
            }
            for (const auto& c : f) { auto& m = normals[c.position]; m.x += n.x; m.y += n.y; m.z += n.z; }
        }
    for (auto& n : normals) {
        const float length = std::sqrt(n.x * n.x + n.y * n.y + n.z * n.z);
        n = length > 0 ? V3{n.x / length, n.y / length, n.z / length} : V3{0, 0, 1};
    }

    std::vector<fs::path> shapes;
    for (const auto& entry : fs::directory_iterator(dir)) {
        const auto name = entry.path().filename().string();
        if (entry.path().extension() == ".obj" && name.rfind("identity", 0) != 0 && name != "generic_neutral_mesh.obj")
            shapes.push_back(entry.path());
    }
    std::sort(shapes.begin(), shapes.end());
    std::vector<std::vector<V3>> targets;
    for (const auto& shape : shapes) {
        targets.push_back(positionsOf(shape));
        if (targets.back().size() != neutral.size()) { std::fprintf(stderr, "%s: vertex count differs\n", shape.c_str()); return 1; }
    }
    const auto count = static_cast<std::uint16_t>(shapes.size());
    const std::size_t vertexCount = neutral.size();

    std::vector<std::string> groupOf(vertexCount);
    for (const auto& g : groups)
        for (const auto& f : g.faces)
            for (const auto& c : f) groupOf[c.position] = g.name;
    const auto shapeIndex = [&](const std::string& name) {
        for (std::size_t s = 0; s < shapes.size(); ++s)
            if (shapes[s].stem() == name) return static_cast<int>(s);
        return -1;
    };
    const int jawOpen = shapeIndex("jawOpen");
    if (jawOpen < 0) { std::fprintf(stderr, "jawOpen.obj is missing\n"); return 1; }
    const auto delta = [&](std::size_t s, std::size_t v) { return targets[s][v] - neutral[v]; };

    // Jaw pivot and angle: the rigid motion of the lower teeth in jawOpen.
    std::vector<V3> before, after;
    for (std::size_t v = 0; v < vertexCount; ++v)
        if (groupOf[v] == "M_Teeth" && dot(delta(jawOpen, v), delta(jawOpen, v)) > 0.09f) {
            before.push_back(neutral[v]);
            after.push_back(targets[jawOpen][v]);
        }
    if (before.size() < 3) { std::fprintf(stderr, "no moving teeth to fit the jaw to\n"); return 1; }
    V3 meanA{0, 0, 0}, meanB{0, 0, 0};
    for (std::size_t i = 0; i < before.size(); ++i) { meanA = meanA + before[i]; meanB = meanB + after[i]; }
    meanA = meanA * (1.0f / before.size());
    meanB = meanB * (1.0f / after.size());
    std::vector<V3> a, b;
    for (std::size_t i = 0; i < before.size(); ++i) { a.push_back(before[i] - meanA); b.push_back(after[i] - meanB); }
    const float jawAngle = fitAngle(a, b, 0);
    const float c = std::cos(jawAngle), sn = std::sin(jawAngle);
    const V3 t = meanB - V3{meanA.x, c * meanA.y - sn * meanA.z, sn * meanA.y + c * meanA.z};
    const float det = (1 - c) * (1 - c) + sn * sn;
    const V3 jawPivot{0, ((1 - c) * t.y - sn * t.z) / det, (sn * t.y + (1 - c) * t.z) / det};

    // Eye centres: middle of each eyeball's bounds.
    V3 eyeCentre[2];
    for (int e = 0; e < 2; ++e) {
        V3 low{1e9f, 1e9f, 1e9f}, high{-1e9f, -1e9f, -1e9f};
        for (std::size_t v = 0; v < vertexCount; ++v)
            if (groupOf[v] == (e == 0 ? "M_ScleraLeft" : "M_ScleraRight")) {
                const V3 p = neutral[v];
                low = {std::min(low.x, p.x), std::min(low.y, p.y), std::min(low.z, p.z)};
                high = {std::max(high.x, p.x), std::max(high.y, p.y), std::max(high.z, p.z)};
            }
        eyeCentre[e] = (low + high) * 0.5f;
    }
    const auto eyeOf = [&](std::size_t v) {
        const auto& g = groupOf[v];
        return g == "M_ScleraLeft" || g == "M_IrisLeft" ? 0 : g == "M_ScleraRight" || g == "M_IrisRight" ? 1 : -1;
    };

    // Face joints: spread over the skin that moves, by farthest point sampling.
    std::vector<std::size_t> moving;
    for (std::size_t v = 0; v < vertexCount; ++v) {
        if (groupOf[v] != "M_Face") continue;
        for (std::size_t s = 0; s < count; ++s)
            if (dot(delta(s, v), delta(s, v)) > 0.01f) { moving.push_back(v); break; }
    }
    if (moving.size() < FaceJoints) { std::fprintf(stderr, "too few moving vertices\n"); return 1; }
    std::vector<V3> faceJoints{neutral[moving.front()]};
    std::vector<float> nearest(moving.size(), 1e9f);
    while (faceJoints.size() < FaceJoints) {
        std::size_t best = 0;
        for (std::size_t i = 0; i < moving.size(); ++i) {
            const V3 d = neutral[moving[i]] - faceJoints.back();
            nearest[i] = std::min(nearest[i], dot(d, d));
            if (nearest[i] > nearest[best]) best = i;
        }
        faceJoints.push_back(neutral[moving[best]]);
    }

    // Skin weights, at most four per vertex: jaw, two face joints, and the head takes the rest.
    std::vector<std::vector<Influence>> skin(vertexCount);
    std::vector<float> jawWeight(vertexCount, 0.0f);
    for (std::size_t v = 0; v < vertexCount; ++v) {
        if (eyeOf(v) >= 0) { skin[v] = {{static_cast<std::uint16_t>(EyeL + eyeOf(v)), 1.0f}}; continue; }
        const V3 full = turn(neutral[v], jawPivot, 0, jawAngle);
        const float length = dot(full, full);
        float jaw = length > 1e-4f ? std::clamp(dot(delta(jawOpen, v), full) / length, 0.0f, 1.0f) : 0.0f;
        if (jaw < 0.01f) jaw = 0;
        jawWeight[v] = jaw;
        float used = jaw;
        if (jaw > 0) skin[v].push_back({Jaw, jaw});
        if (groupOf[v] != "M_Teeth") {
            int first = -1, second = -1;
            float d1 = 1e9f, d2 = 1e9f;
            for (int j = 0; j < FaceJoints; ++j) {
                const V3 d = neutral[v] - faceJoints[j];
                const float sq = dot(d, d);
                if (sq < d1) { second = first; d2 = d1; first = j; d1 = sq; }
                else if (sq < d2) { second = j; d2 = sq; }
            }
            const float near = std::exp(-d1 / (1.5f * 1.5f));
            const float k1 = 1.0f / (d1 + 0.05f), k2 = 1.0f / (d2 + 0.05f);
            const float share = (1 - jaw) * near;
            for (const auto& [j, k] : {std::pair{first, k1}, std::pair{second, k2}}) {
                const float w = share * k / (k1 + k2);
                if (w > 0.005f) { skin[v].push_back({static_cast<std::uint16_t>(FirstFaceJoint + j), w}); used += w; }
            }
        }
        if (1 - used > 1e-5f || skin[v].empty()) skin[v].push_back({Head, 1 - used});
    }

    // Normal matrix for the face joint translations (regularised least squares), factorised once.
    std::vector<double> m(FaceJoints * FaceJoints, 0.0);
    for (int j = 0; j < FaceJoints; ++j) m[j * FaceJoints + j] = 0.05;
    // Lashes and the eye overlay shells follow the joints but do not steer the fit.
    std::vector<char> fitted(vertexCount);
    for (std::size_t v = 0; v < vertexCount; ++v)
        fitted[v] = groupOf[v] == "M_Face" || groupOf[v] == "M_BackHead" || groupOf[v] == "M_GumsTongue";
    for (std::size_t v = 0; v < vertexCount; ++v)
        for (const auto& i : skin[v])
            for (const auto& k : skin[v])
                if (fitted[v])
                    if (i.joint >= FirstFaceJoint && k.joint >= FirstFaceJoint)
                    m[(i.joint - FirstFaceJoint) * FaceJoints + k.joint - FirstFaceJoint] += double(i.weight) * k.weight;
    for (int i = 0; i < FaceJoints; ++i)
        for (int j = 0; j <= i; ++j) {
            double sum = m[i * FaceJoints + j];
            for (int k = 0; k < j; ++k) sum -= m[i * FaceJoints + k] * m[j * FaceJoints + k];
            m[i * FaceJoints + j] = i == j ? std::sqrt(sum) : sum / m[j * FaceJoints + j];
        }

    // Per control: fit the joints, then keep the remainder as the corrective shape.
    constexpr int jointCount = FirstFaceJoint + FaceJoints;
    std::vector<float> behaviour(static_cast<std::size_t>(jointCount) * 9 * count, 0.0f);
    std::vector<std::vector<V3>> corrective(count, std::vector<V3>(vertexCount));
    for (std::size_t s = 0; s < count; ++s) {
        for (std::size_t v = 0; v < vertexCount; ++v) corrective[s][v] = delta(s, v);
        if (static_cast<int>(s) == jawOpen) {
            // The jaw joint is turned 90 degrees about Z in its neutral pose, so world X is its local -Y.
            behaviour[(Jaw * 9 + 4) * count + s] = -jawAngle * Degrees;
            for (std::size_t v = 0; v < vertexCount; ++v)
                corrective[s][v] = corrective[s][v] - turn(neutral[v], jawPivot, 0, jawAngle) * jawWeight[v];
        }
        const auto name = shapes[s].stem().string();
        if (name.rfind("eyeLook", 0) == 0) {
            const int e = name.back() == 'L' ? 0 : 1;
            std::vector<std::size_t> ball;
            std::vector<V3> from, to;
            for (std::size_t v = 0; v < vertexCount; ++v)
                if (eyeOf(v) == e) { ball.push_back(v); from.push_back(neutral[v] - eyeCentre[e]); to.push_back(targets[s][v] - eyeCentre[e]); }
            const float pitch = fitAngle(from, to, 0), yaw = fitAngle(from, to, 1);
            const bool vertical = std::fabs(pitch) > std::fabs(yaw);
            const float angle = vertical ? pitch : yaw;
            behaviour[((EyeL + e) * 9 + (vertical ? 3 : 4)) * count + s] = angle * Degrees;
            for (auto v : ball) corrective[s][v] = corrective[s][v] - turn(neutral[v], eyeCentre[e], vertical ? 0 : 1, angle);
        }
        std::vector<double> x(FaceJoints * 3, 0.0);
        for (std::size_t v = 0; v < vertexCount; ++v)
            for (const auto& i : skin[v])
                if (fitted[v] && i.joint >= FirstFaceJoint) {
                    const int j = i.joint - FirstFaceJoint;
                    x[j * 3] += i.weight * corrective[s][v].x;
                    x[j * 3 + 1] += i.weight * corrective[s][v].y;
                    x[j * 3 + 2] += i.weight * corrective[s][v].z;
                }
        for (int axis = 0; axis < 3; ++axis) {
            for (int i = 0; i < FaceJoints; ++i) {
                for (int k = 0; k < i; ++k) x[i * 3 + axis] -= m[i * FaceJoints + k] * x[k * 3 + axis];
                x[i * 3 + axis] /= m[i * FaceJoints + i];
            }
            for (int i = FaceJoints - 1; i >= 0; --i) {
                for (int k = i + 1; k < FaceJoints; ++k) x[i * 3 + axis] -= m[k * FaceJoints + i] * x[k * 3 + axis];
                x[i * 3 + axis] /= m[i * FaceJoints + i];
            }
        }
        for (int j = 0; j < FaceJoints; ++j)
            for (int axis = 0; axis < 3; ++axis)
                if (std::fabs(x[j * 3 + axis]) > 1e-4)
                    behaviour[((FirstFaceJoint + j) * 9 + axis) * count + s] = static_cast<float>(x[j * 3 + axis]);
        for (std::size_t v = 0; v < vertexCount; ++v)
            for (const auto& i : skin[v])
                if (i.joint >= FirstFaceJoint) {
                    const int j = i.joint - FirstFaceJoint;
                    corrective[s][v] = corrective[s][v]
                        - V3{float(x[j * 3]), float(x[j * 3 + 1]), float(x[j * 3 + 2])} * i.weight;
                }
        // Engines apply blend shapes before skinning, so express the remainder in the unposed space.
        if (static_cast<int>(s) == jawOpen) {
            const float cs = std::cos(jawAngle), si = std::sin(jawAngle);
            for (std::size_t v = 0; v < vertexCount; ++v) {
                const float w = jawWeight[v], d = 1 - w + w * cs, o = w * si, n = d * d + o * o;
                const V3 r = corrective[s][v];
                corrective[s][v] = {r.x, (d * r.y + o * r.z) / n, (d * r.z - o * r.y) / n};
            }
        }
        for (std::size_t v = 0; v < vertexCount; ++v) {
            const int e = eyeOf(v);
            if (e < 0) continue;
            const int pitch = (EyeL + e) * 9 + 3;
            const bool vertical = behaviour[pitch * count + s] != 0;
            const float angle = behaviour[(vertical ? pitch : pitch + 1) * count + s] / Degrees;
            if (angle != 0)
                corrective[s][v] = corrective[s][v] + turn(corrective[s][v], {0, 0, 0}, vertical ? 0 : 1, -angle);
        }
    }

    auto stream = rl4::makeScoped<rl4::FileStream>(argv[2], rl4::FileStream::AccessMode::Write,
                                                   rl4::FileStream::OpenMode::Binary);
    auto w = rl4::makeScoped<dna::BinaryStreamWriter>(stream.get());
    w->setName("ict_face");
    w->setLODCount(1);
    w->setTranslationUnit(dna::TranslationUnit::cm);

    w->setRotationUnit(dna::RotationUnit::degrees);

    // Joint hierarchy. The head is at the origin's height of the neck; every other joint hangs from it.
    const V3 headPosition{0, -6.0f, 0};
    std::vector<V3> world{{0, 0, 0}, headPosition, jawPivot, eyeCentre[0], eyeCentre[1]};
    world.insert(world.end(), faceJoints.begin(), faceJoints.end());
    std::vector<std::uint16_t> parents, joints;
    std::vector<dna::Vector3> translations, rotations;
    for (std::uint16_t j = 0; j < jointCount; ++j) {
        const std::uint16_t parent = j <= Head ? static_cast<std::uint16_t>(Root) : static_cast<std::uint16_t>(Head);
        parents.push_back(parent);
        joints.push_back(j);
        const V3 local = world[j] - world[parent];
        translations.push_back({local.x, local.y, local.z});
        rotations.push_back({0, 0, j == Jaw ? 90.0f : 0.0f});
        const char* fixed[] = {"root", "head", "jaw", "eye_L", "eye_R"};
        const auto name = j < FirstFaceJoint ? std::string(fixed[j]) : "face_" + std::to_string(j - FirstFaceJoint);
        w->setJointName(j, name.c_str());
    }
    w->setJointIndices(0, joints.data(), jointCount);
    w->setLODJointMapping(0, 0);
    w->setJointHierarchy(parents.data(), jointCount);
    w->setNeutralJointTranslations(translations.data(), jointCount);
    w->setNeutralJointRotations(rotations.data(), jointCount);
    w->setJointRowCount(jointCount * 9);
    w->setJointColumnCount(count);

    std::vector<std::uint16_t> indices(count);
    for (std::uint16_t i = 0; i < count; ++i) {
        const auto name = shapes[i].stem().string();
        indices[i] = i;
        w->setRawControlName(i, name.c_str());
        w->setBlendShapeChannelName(i, name.c_str());
    }
    w->setBlendShapeChannelLODs(&count, 1);
    w->setBlendShapeChannelInputIndices(indices.data(), count);
    w->setBlendShapeChannelOutputIndices(indices.data(), count);

    // One joint group: every control against every joint attribute that any control moves.
    std::vector<std::uint16_t> outputs;
    std::vector<float> values;
    for (std::uint16_t row = 0; row < jointCount * 9; ++row) {
        const auto* first = behaviour.data() + static_cast<std::size_t>(row) * count;
        if (std::all_of(first, first + count, [](float v) { return v == 0.0f; })) continue;
        outputs.push_back(row);
        values.insert(values.end(), first, first + count);
    }
    const auto outputCount = static_cast<std::uint16_t>(outputs.size());
    w->setJointGroupLODs(0, &outputCount, 1);
    w->setJointGroupInputIndices(0, indices.data(), count);
    w->setJointGroupOutputIndices(0, outputs.data(), outputCount);
    w->setJointGroupValues(0, values.data(), static_cast<std::uint32_t>(values.size()));
    w->setJointGroupJointIndices(0, joints.data(), jointCount);

    std::vector<std::uint16_t> meshes;
    for (std::uint16_t m = 0; m < groups.size(); ++m) {
        meshes.push_back(m);
        w->setMeshName(m, groups[m].name.c_str());

        // Each mesh keeps only the positions it uses.
        std::map<std::uint32_t, std::uint32_t> local;
        std::map<std::pair<std::uint32_t, std::uint32_t>, std::uint32_t> layoutOf;
        std::vector<dna::Position> positions;
        std::vector<dna::Normal> meshNormals;
        std::vector<dna::TextureCoordinate> meshUvs;
        std::vector<dna::VertexLayout> layouts;
        std::vector<std::vector<std::uint32_t>> faces;
        std::vector<std::uint32_t> source;
        for (const auto& f : groups[m].faces) {
            std::vector<std::uint32_t> face;
            for (const auto& c : f) {
                auto p = local.find(c.position);
                if (p == local.end()) {
                    p = local.emplace(c.position, static_cast<std::uint32_t>(positions.size())).first;
                    const V3 v = neutral[c.position], n = normals[c.position];
                    positions.push_back({v.x, v.y, v.z});
                    meshNormals.push_back({n.x, n.y, n.z});
                    source.push_back(c.position);
                }
                const auto key = std::make_pair(c.position, c.uv);
                auto l = layoutOf.find(key);
                if (l == layoutOf.end()) {
                    l = layoutOf.emplace(key, static_cast<std::uint32_t>(layouts.size())).first;
                    layouts.push_back({p->second, static_cast<std::uint32_t>(meshUvs.size()), p->second});
                    meshUvs.push_back({uvs[c.uv].first, uvs[c.uv].second});
                }
                face.push_back(l->second);
            }
            faces.push_back(std::move(face));
        }
        w->setVertexPositions(m, positions.data(), static_cast<std::uint32_t>(positions.size()));
        w->setVertexNormals(m, meshNormals.data(), static_cast<std::uint32_t>(meshNormals.size()));
        w->setVertexTextureCoordinates(m, meshUvs.data(), static_cast<std::uint32_t>(meshUvs.size()));
        w->setVertexLayouts(m, layouts.data(), static_cast<std::uint32_t>(layouts.size()));
        for (std::uint32_t f = 0; f < faces.size(); ++f)
            w->setFaceVertexLayoutIndices(m, f, faces[f].data(), static_cast<std::uint32_t>(faces[f].size()));
        w->setMaximumInfluencePerVertex(m, 4);
        for (std::uint32_t v = 0; v < positions.size(); ++v) {
            std::vector<float> weights;
            std::vector<std::uint16_t> bones;
            for (const auto& i : skin[source[v]]) { weights.push_back(i.weight); bones.push_back(i.joint); }
            w->setSkinWeightsValues(m, v, weights.data(), static_cast<std::uint16_t>(weights.size()));
            w->setSkinWeightsJointIndices(m, v, bones.data(), static_cast<std::uint16_t>(bones.size()));
        }

        std::uint16_t written = 0;
        for (std::uint16_t s = 0; s < count; ++s) {
            std::vector<dna::Delta> deltas;
            std::vector<std::uint32_t> moved;
            for (std::uint32_t v = 0; v < source.size(); ++v) {
                const V3 d = corrective[s][source[v]];
                if (std::fabs(d.x) + std::fabs(d.y) + std::fabs(d.z) > 1e-3f) { deltas.push_back({d.x, d.y, d.z}); moved.push_back(v); }
            }
            if (moved.empty()) continue;
            w->setBlendShapeChannelIndex(m, written, s);
            w->setBlendShapeTargetDeltas(m, written, deltas.data(), static_cast<std::uint32_t>(deltas.size()));
            w->setBlendShapeTargetVertexIndices(m, written, moved.data(), static_cast<std::uint32_t>(moved.size()));
            ++written;
        }
    }
    w->write();
    if (!rl4::Status::isOk()) return 1;
    std::printf("%zu meshes, %u expressions, %zu source vertices\n", groups.size(), count, neutral.size());
    std::printf("%d joints, %u driven attributes, jaw opens %.1f degrees about (y %.2f, z %.2f)\n",
                jointCount, outputCount, jawAngle * Degrees, jawPivot.y, jawPivot.z);
    return 0;
}
