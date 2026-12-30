// Builds a DNA file from ICT-FaceKit's FaceXModel folder (MIT licence, USC Institute for Creative Technologies).
// One DNA mesh per material group, one raw control and blend shape channel per expression OBJ.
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

    auto stream = rl4::makeScoped<rl4::FileStream>(argv[2], rl4::FileStream::AccessMode::Write,
                                                   rl4::FileStream::OpenMode::Binary);
    auto w = rl4::makeScoped<dna::BinaryStreamWriter>(stream.get());
    w->setName("ict_face");
    w->setLODCount(1);
    w->setTranslationUnit(dna::TranslationUnit::cm);

    // Three still joints: enough for the engine side to line up the skeleton.
    const std::uint16_t parents[] = {0, 0, 1}, joints[] = {0, 1, 2};
    const dna::Vector3 translations[] = {{0, 0, 0}, {0, 2.0f, -1.0f}, {0, -3.0f, 4.0f}};
    const dna::Vector3 rotations[] = {{0, 0, 0}, {0, 0, 0}, {0, 0, 0}};
    w->setJointName(0, "root"); w->setJointName(1, "head"); w->setJointName(2, "jaw");
    w->setJointIndices(0, joints, 3);
    w->setLODJointMapping(0, 0);
    w->setJointHierarchy(parents, 3);
    w->setNeutralJointTranslations(translations, 3);
    w->setNeutralJointRotations(rotations, 3);
    w->setJointRowCount(27);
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
        w->setMaximumInfluencePerVertex(m, 1);
        const float full = 1.0f;
        const std::uint16_t head = 1;
        for (std::uint32_t v = 0; v < positions.size(); ++v) {
            w->setSkinWeightsValues(m, v, &full, 1);
            w->setSkinWeightsJointIndices(m, v, &head, 1);
        }

        std::uint16_t written = 0;
        for (std::uint16_t s = 0; s < count; ++s) {
            std::vector<dna::Delta> deltas;
            std::vector<std::uint32_t> moved;
            for (std::uint32_t v = 0; v < source.size(); ++v) {
                const V3 a = neutral[source[v]], b = targets[s][source[v]];
                const V3 d{b.x - a.x, b.y - a.y, b.z - a.z};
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
    return 0;
}
