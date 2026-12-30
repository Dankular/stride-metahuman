// Prints a DNA file's header: descriptor and definition tables only. Geometry and rig behaviour are never read.
//   dnaheader <file.dna>
#include <riglogic/RigLogic.h>
#include <cstdint>
#include <cstdio>
#include <string>

int main(int argc, char** argv) {
    if (argc != 2) { std::fprintf(stderr, "usage: dnaheader <file.dna>\n"); return 2; }
    auto stream = rl4::makeScoped<rl4::FileStream>(argv[1], rl4::FileStream::AccessMode::Read,
                                                   rl4::FileStream::OpenMode::Binary);
    auto r = rl4::makeScoped<dna::BinaryStreamReader>(stream.get(), dna::DataLayer::Definition);
    r->read();
    if (!rl4::Status::isOk()) { std::fprintf(stderr, "%s: %s\n", argv[1], rl4::Status::get().message); return 1; }

    const auto text = [](dna::StringView s) { return std::string(s.data(), s.size()); };
    const auto sequence = static_cast<int>(r->getRotationSequence());
    const auto sign = r->getRotationSign();
    const char* sequences[] = {"xyz", "xzy", "yxz", "yzx", "zxy", "zyx"};
    std::printf("name              %s\n", text(r->getName()).c_str());
    std::printf("units             %s, %s\n",
                r->getTranslationUnit() == dna::TranslationUnit::cm ? "cm" : "m",
                r->getRotationUnit() == dna::RotationUnit::degrees ? "degrees" : "radians");
    std::printf("rotation          sequence %s, signs %d %d %d\n",
                sequence >= 0 && sequence < 6 ? sequences[sequence] : "?",
                static_cast<int>(sign.x), static_cast<int>(sign.y), static_cast<int>(sign.z));
    std::printf("winding (raw)     %d\n", static_cast<int>(r->getFaceWindingOrder()));
    std::printf("LODs              %u\n", r->getLODCount());
    std::printf("GUI / raw controls %u / %u\n", r->getGUIControlCount(), r->getRawControlCount());
    std::printf("joints            %u\n", r->getJointCount());
    std::printf("blend shapes      %u\n", r->getBlendShapeChannelCount());
    std::printf("animated maps     %u\n", r->getAnimatedMapCount());
    std::printf("meshes            %u\n", r->getMeshCount());
    for (std::uint16_t m = 0; m < r->getMeshCount(); ++m)
        std::printf("  %s\n", text(r->getMeshName(m)).c_str());
    // DnaModel needs parents listed before children.
    std::uint16_t late = 0;
    for (std::uint16_t j = 0; j < r->getJointCount(); ++j)
        if (r->getJointParentIndex(j) > j) ++late;
    std::printf("joints listed before their parent: %u\n", late);
    return 0;
}
