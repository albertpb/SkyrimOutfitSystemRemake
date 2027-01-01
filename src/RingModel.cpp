#include "RingModel.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#include <string>
#include <unordered_map>
#include <unordered_set>

namespace
{
    using namespace RingModel;

    constexpr std::uint16_t kAmuletSlot = 35;
    constexpr std::uint16_t kRingSlot = 36;

    struct Transform
    {
        std::array<float, 9> rotation{ 1.0F, 0.0F, 0.0F, 0.0F, 1.0F, 0.0F, 0.0F, 0.0F, 1.0F };
        std::array<float, 3> translation{};
        float scale{ 1.0F };
    };

    struct FingerInfo
    {
        std::string_view key;
        std::string_view bone;  // where a ring sits; all the names have the same length
        // The ring itself in the space of that bone, measured on rings made for each finger. The bones of both hands
        // point the same way, along z and with y towards the back of the hand, but the left ones mirror x.
        std::array<float, 3> center;
        float radius;
        // Where the bone is in the pose that bodies are modelled in; the same for both sexes and all weights.
        Transform rest;
    };

    constexpr std::array<FingerInfo, kFingerCount> kFingers{ {
        { "leftThumb", "NPC L Finger01 [LF01]", { -0.13F, -0.03F, 1.47F }, 1.17F,
            { { -0.966953F, -0.078333F, 0.242622F, 0.066848F, 0.840442F, 0.537763F, -0.246035F, 0.536210F, -0.807431F }, { -27.4076F, 8.2072F, 69.2221F }, 1.0F } },
        { "leftIndex", "NPC L Finger10 [LF10]", { 0.0F, -0.15F, 1.10F }, 1.27F,
            { { -0.065931F, -0.986742F, 0.148304F, -0.894079F, 0.124410F, 0.430285F, -0.443031F, -0.104226F, -0.890427F }, { -30.9688F, 7.8071F, 66.7402F }, 1.0F } },
        { "leftMiddle", "NPC L Finger20 [LF20]", { -0.05F, -0.02F, 1.70F }, 1.17F,
            { { 0.011165F, -0.981491F, 0.191182F, -0.916184F, 0.066557F, 0.395191F, -0.400602F, -0.179571F, -0.898484F }, { -31.3330F, 5.8007F, 65.9660F }, 1.0F } },
        { "leftRing", "NPC L Finger30 [LF30]", { 0.0F, 0.0F, 1.35F }, 1.12F,
            { { 0.171096F, -0.956689F, 0.235525F, -0.931538F, -0.079223F, 0.354909F, -0.320879F, -0.280124F, -0.904747F }, { -31.0415F, 4.0406F, 65.2645F }, 1.0F } },
        { "leftPinky", "NPC L Finger40 [LF40]", { -0.04F, -0.05F, 0.85F }, 1.05F,
            { { 0.265350F, -0.950003F, 0.164571F, -0.925112F, -0.202789F, 0.321005F, -0.271583F, -0.237426F, -0.932669F }, { -30.2596F, 2.3814F, 64.7583F }, 1.0F } },
        { "rightThumb", "NPC R Finger01 [RF01]", { 0.13F, -0.03F, 1.47F }, 1.17F,
            { { -0.966953F, 0.078334F, -0.242623F, -0.066933F, 0.840256F, 0.538042F, 0.246012F, 0.536501F, -0.807245F }, { 27.4076F, 8.2130F, 69.2266F }, 1.0F } },
        { "rightIndex", "NPC R Finger10 [RF10]", { 0.0F, -0.15F, 1.10F }, 1.27F,
            { { -0.065931F, 0.986742F, -0.148305F, 0.893926F, 0.124446F, 0.430593F, 0.443340F, -0.104184F, -0.890278F }, { 30.9689F, 7.8138F, 66.7446F }, 1.0F } },
        { "rightMiddle", "NPC R Finger20 [RF20]", { 0.05F, -0.02F, 1.70F }, 1.17F,
            { { 0.011165F, 0.981491F, -0.191183F, 0.916046F, 0.066618F, 0.395502F, 0.400918F, -0.179548F, -0.898347F }, { 31.3330F, 5.8076F, 65.9698F }, 1.0F } },
        { "rightRing", "NPC R Finger30 [RF30]", { 0.0F, 0.0F, 1.35F }, 1.12F,
            { { 0.171096F, 0.956689F, -0.235526F, 0.931427F, -0.079126F, 0.355221F, 0.321200F, -0.280152F, -0.904624F }, { 31.0416F, 4.0477F, 65.2677F }, 1.0F } },
        { "rightPinky", "NPC R Finger40 [RF40]", { 0.04F, -0.05F, 0.85F }, 1.05F,
            { { 0.265350F, 0.950003F, -0.164572F, 0.925018F, -0.202707F, 0.321327F, 0.271902F, -0.237496F, -0.932558F }, { 30.2597F, 2.3887F, 64.7609F }, 1.0F } }
    } };

    // Reads and writes within the file; anything outside it only clears ok.
    class Bytes
    {
    public:
        explicit Bytes(std::vector<std::uint8_t>& bytes) : data(bytes) {}

        template <class T>
        T Get(std::size_t at)
        {
            T value{};
            if (Has(at, sizeof(T))) std::memcpy(&value, data.data() + at, sizeof(T));
            return value;
        }

        template <class T>
        void Set(std::size_t at, T value)
        {
            if (Has(at, sizeof(T))) std::memcpy(data.data() + at, &value, sizeof(T));
        }

        std::string_view Text(std::size_t at, std::size_t length)
        {
            return Has(at, length) ? std::string_view(reinterpret_cast<const char*>(data.data()) + at, length) : std::string_view{};
        }

        bool Has(std::size_t at, std::size_t length)
        {
            if (at > data.size() || length > data.size() - at) ok = false;
            return ok;
        }

        std::vector<std::uint8_t>& data;
        bool ok{ true };
    };

    struct Header
    {
        struct Text
        {
            std::size_t offset;
            std::uint32_t length;
        };

        std::vector<std::string> types;
        std::vector<std::uint16_t> blockTypes;
        std::vector<std::size_t> blocks;
        std::vector<Text> strings;

        bool IsBlock(std::int32_t index) const { return index >= 0 && static_cast<std::size_t>(index) < blocks.size(); }
    };

    bool ReadHeader(Bytes& file, Header& header)
    {
        const auto lineEnd = std::find(file.data.begin(), file.data.end(), static_cast<std::uint8_t>('\n'));
        if (lineEnd == file.data.end()) return false;
        auto at = static_cast<std::size_t>(lineEnd - file.data.begin()) + 1;
        const auto version = file.Get<std::uint32_t>(at);
        const auto littleEndian = file.Get<std::uint8_t>(at + 4);
        const auto blockCount = file.Get<std::uint32_t>(at + 9);
        const auto stream = file.Get<std::uint32_t>(at + 13);
        // Skyrim, in its first edition's format or the current one.
        if (!file.ok || version != 0x14020007 || littleEndian != 1 || (stream != 83 && stream != 100)) return false;
        at += 17;
        for (int text = 0; text < 3; ++text) at += 1 + file.Get<std::uint8_t>(at);  // author and export notes

        const auto typeCount = file.Get<std::uint16_t>(at);
        at += 2;
        for (std::uint32_t index = 0; index < typeCount && file.ok; ++index) {
            const auto length = file.Get<std::uint32_t>(at);
            header.types.emplace_back(file.Text(at + 4, length));
            at += 4 + static_cast<std::size_t>(length);
        }
        // Each block takes a type and a size here, so a count that does not fit is refused before using it.
        if (!file.ok || !file.Has(at, static_cast<std::size_t>(blockCount) * 6)) return false;
        for (std::uint32_t index = 0; index < blockCount; ++index, at += 2) {
            const auto type = static_cast<std::uint16_t>(file.Get<std::uint16_t>(at) & 0x7FFF);
            if (type >= header.types.size()) return false;
            header.blockTypes.push_back(type);
        }
        std::size_t total = 0;
        for (std::uint32_t index = 0; index < blockCount; ++index, at += 4) {
            header.blocks.push_back(total);
            total += file.Get<std::uint32_t>(at);
        }
        const auto stringCount = file.Get<std::uint32_t>(at);
        at += 8;
        for (std::uint32_t index = 0; index < stringCount && file.ok; ++index) {
            const auto length = file.Get<std::uint32_t>(at);
            header.strings.push_back({ at + 4, length });
            at += 4 + static_cast<std::size_t>(length);
            file.Has(at, 0);
        }
        at += 4 + static_cast<std::size_t>(file.Get<std::uint32_t>(at)) * 4;  // groups
        if (!file.ok || !file.Has(at, total)) return false;
        for (auto& block : header.blocks) block += at;
        return true;
    }

    // One bone of one skinned shape.
    struct BoneUse
    {
        std::uint32_t name;     // index in the header's strings
        std::size_t transform;  // from the shape to the bone, with the sphere around its vertices after it
        std::size_t instance;   // the block that joins both
        std::size_t skinData;
    };

    constexpr std::size_t kTransformSize = 13 * sizeof(float);  // rotation, translation, scale

    using Vector = std::array<float, 3>;

    Vector Rotate(const Transform& transform, const Vector& vector)
    {
        Vector result{};
        for (std::size_t row = 0; row < 3; ++row) {
            for (std::size_t column = 0; column < 3; ++column) result[row] += transform.rotation[row * 3 + column] * vector[column];
        }
        return result;
    }

    Vector Apply(const Transform& transform, const Vector& point)
    {
        auto result = Rotate(transform, point);
        for (std::size_t axis = 0; axis < 3; ++axis) result[axis] = result[axis] * transform.scale + transform.translation[axis];
        return result;
    }

    // The transform that applies second and then first.
    Transform Compose(const Transform& first, const Transform& second)
    {
        Transform result;
        for (std::size_t row = 0; row < 3; ++row) {
            for (std::size_t column = 0; column < 3; ++column) {
                auto& value = result.rotation[row * 3 + column];
                value = 0.0F;
                for (std::size_t index = 0; index < 3; ++index) value += first.rotation[row * 3 + index] * second.rotation[index * 3 + column];
            }
        }
        result.translation = Apply(first, second.translation);
        result.scale = first.scale * second.scale;
        return result;
    }

    Transform Inverse(const Transform& transform)
    {
        Transform result;
        for (std::size_t row = 0; row < 3; ++row) {
            for (std::size_t column = 0; column < 3; ++column) result.rotation[row * 3 + column] = transform.rotation[column * 3 + row];
        }
        result.scale = 1.0F / transform.scale;
        const auto moved = Rotate(result, transform.translation);
        for (std::size_t axis = 0; axis < 3; ++axis) result.translation[axis] = -moved[axis] * result.scale;
        return result;
    }

    Vector ReadVector(Bytes& file, std::size_t at)
    {
        return { file.Get<float>(at), file.Get<float>(at + 4), file.Get<float>(at + 8) };
    }

    void WriteVector(Bytes& file, std::size_t at, const Vector& vector)
    {
        for (std::size_t axis = 0; axis < 3; ++axis) file.Set(at + axis * sizeof(float), vector[axis]);
    }

    Transform ReadTransform(Bytes& file, std::size_t at)
    {
        Transform transform;
        for (std::size_t index = 0; index < 9; ++index) transform.rotation[index] = file.Get<float>(at + index * sizeof(float));
        transform.translation = ReadVector(file, at + 9 * sizeof(float));
        transform.scale = file.Get<float>(at + 12 * sizeof(float));
        return transform;
    }

    void WriteTransform(Bytes& file, std::size_t at, const Transform& transform)
    {
        for (std::size_t index = 0; index < 9; ++index) file.Set(at + index * sizeof(float), transform.rotation[index]);
        WriteVector(file, at + 9 * sizeof(float), transform.translation);
        file.Set(at + 12 * sizeof(float), transform.scale);
    }

    float UnpackDirection(std::uint8_t value) { return static_cast<float>(value) / 255.0F * 2.0F - 1.0F; }

    std::uint8_t PackDirection(float value)
    {
        return static_cast<std::uint8_t>(std::lround((std::clamp(value, -1.0F, 1.0F) + 1.0F) * 0.5F * 255.0F));
    }

    // The vertices of the current format: where each part is, in units of four bytes, comes in the description.
    struct VertexLayout
    {
        std::size_t size;
        std::size_t normal;   // 0 when there is none
        std::size_t tangent;  // 0 when there is none
    };

    std::optional<VertexLayout> ReadLayout(std::uint64_t description)
    {
        const auto part = [&](int index) { return static_cast<std::size_t>(description >> (index * 4) & 0xF) * 4; };
        const auto flags = description >> 44;
        VertexLayout layout{ part(0), (flags & 0x8) != 0 ? part(4) : 0, (flags & 0x10) != 0 ? part(5) : 0 };
        // The position takes three floats, and a fourth one holds the x of the bitangent.
        const bool valid = (flags & 0x1) != 0 && layout.size >= 16 && (layout.normal == 0 || (layout.normal >= 16 && layout.normal + 4 <= layout.size)) &&
                           (layout.tangent == 0 || (layout.tangent >= 16 && layout.tangent + 4 <= layout.size));
        return valid ? std::optional(layout) : std::nullopt;
    }

    void MoveVertices(Bytes& file, std::size_t at, std::size_t size, const VertexLayout& layout, const Transform& move)
    {
        for (const auto end = at + size; at < end; at += layout.size) {
            WriteVector(file, at, Apply(move, ReadVector(file, at)));
            const auto direction = [&](std::size_t from) {
                return Vector{ UnpackDirection(file.Get<std::uint8_t>(from)), UnpackDirection(file.Get<std::uint8_t>(from + 1)), UnpackDirection(file.Get<std::uint8_t>(from + 2)) };
            };
            const auto turn = [&](std::size_t from) {
                const auto turned = Rotate(move, direction(from));
                for (std::size_t axis = 0; axis < 3; ++axis) file.Set(from + axis, PackDirection(turned[axis]));
            };
            if (layout.normal) turn(at + layout.normal);
            if (layout.tangent) turn(at + layout.tangent);
            if (!layout.normal || !layout.tangent) continue;
            // The bitangent is spread over the free places of the other three.
            const auto y = at + layout.normal + 3;
            const auto z = at + layout.tangent + 3;
            const auto turned = Rotate(move, { file.Get<float>(at + 12), UnpackDirection(file.Get<std::uint8_t>(y)), UnpackDirection(file.Get<std::uint8_t>(z)) });
            file.Set(at + 12, turned[0]);
            file.Set(y, PackDirection(turned[1]));
            file.Set(z, PackDirection(turned[2]));
        }
    }

    // The places in the file of a skinned shape's geometry.
    struct Geometry
    {
        struct Vertices
        {
            std::size_t offset;
            std::size_t size;
            VertexLayout layout;
        };

        std::vector<Vertices> vertices;
        std::vector<std::size_t> spheres;  // that enclose each shape
    };

    // Empty for the formats whose vertices this does not know, such as the first edition's.
    std::optional<Geometry> FindGeometry(Bytes& file, const Header& header, std::size_t skinInstance)
    {
        // Whatever is missing here only means that the vertices stay as they are.
        Bytes reader(file.data);
        const auto add = [&](Geometry& geometry, std::size_t offset, std::size_t size, std::uint64_t description) {
            if (size == 0) return true;
            const auto layout = ReadLayout(description);
            if (!layout || size % layout->size != 0 || !reader.Has(offset, size)) return false;
            geometry.vertices.push_back({ offset, size, *layout });
            return true;
        };

        Geometry geometry;
        const auto partition = reader.Get<std::int32_t>(header.blocks[skinInstance] + 4);
        if (!header.IsBlock(partition) || header.types[header.blockTypes[partition]] != "NiSkinPartition") return std::nullopt;
        const auto data = header.blocks[partition];
        if (!add(geometry, data + 20, reader.Get<std::uint32_t>(data + 4), reader.Get<std::uint64_t>(data + 12))) return std::nullopt;

        for (std::size_t block = 0; block < header.blocks.size(); ++block) {
            if (!header.types[header.blockTypes[block]].ends_with("TriShape")) continue;
            auto at = header.blocks[block];
            // Name, extra data, controller, flags, transform and collision.
            at += 8 + static_cast<std::size_t>(reader.Get<std::uint32_t>(at + 4)) * 4 + 8 + kTransformSize + 4;
            if (!reader.ok) return std::nullopt;
            if (reader.Get<std::int32_t>(at + 16) != static_cast<std::int32_t>(skinInstance)) continue;
            if (header.types[header.blockTypes[block]] != "BSTriShape") return std::nullopt;
            geometry.spheres.push_back(at);
            at += 28;  // the sphere, the skin and two properties
            if (!add(geometry, at + 16, reader.Get<std::uint32_t>(at + 12), reader.Get<std::uint64_t>(at))) return std::nullopt;
        }
        if (!reader.ok || geometry.vertices.empty() || geometry.spheres.empty()) return std::nullopt;
        return geometry;
    }
}

std::optional<RingModel::Finger> RingModel::FingerFromKey(std::string_view key)
{
    for (std::uint32_t index = 0; index < kFingerCount; ++index) {
        if (kFingers[index].key == key) return static_cast<Finger>(index);
    }
    return std::nullopt;
}

std::string_view RingModel::FingerKey(Finger finger)
{
    return kFingers[static_cast<std::size_t>(finger)].key;
}

RingModel::Result RingModel::Adapt(std::vector<std::uint8_t>& nif, std::optional<Finger> finger, std::uint16_t slot)
{
    auto adapted = nif;
    Bytes file(adapted);
    Header header;
    if (!ReadHeader(file, header)) return Result::kUnsupported;

    bool skinned = false;
    bool movable = finger.has_value();
    const auto ownSlot = finger ? kRingSlot : kAmuletSlot;
    std::optional<std::size_t> source;
    std::vector<BoneUse> uses;
    for (std::size_t block = 0; block < header.blocks.size(); ++block) {
        const auto& type = header.types[header.blockTypes[block]];
        const bool dismember = type == "BSDismemberSkinInstance";
        if (!dismember && type != "NiSkinInstance") continue;
        skinned = true;
        auto at = header.blocks[block];
        const auto skinData = file.Get<std::int32_t>(at);
        const auto boneCount = file.Get<std::uint32_t>(at + 12);
        at += 16;
        if (!header.IsBlock(skinData) || !file.Has(at, static_cast<std::size_t>(boneCount) * 4)) return Result::kUnsupported;

        auto boneData = header.blocks[skinData] + kTransformSize;
        const auto dataCount = file.Get<std::uint32_t>(boneData);
        const bool hasWeights = file.Get<std::uint8_t>(boneData + 4) != 0;
        boneData += 5;
        if (!file.ok || dataCount != boneCount) return Result::kUnsupported;
        for (std::uint32_t index = 0; index < boneCount; ++index, at += 4) {
            const auto bone = file.Get<std::int32_t>(at);
            if (!header.IsBlock(bone)) return Result::kUnsupported;
            const auto name = file.Get<std::uint32_t>(header.blocks[bone]);
            if (!file.ok || name >= header.strings.size()) return Result::kUnsupported;
            const auto text = file.Text(header.strings[name].offset, header.strings[name].length);
            const auto known = std::ranges::find(kFingers, text, &FingerInfo::bone);
            if (known == kFingers.end()) {
                movable = false;
            } else {
                const auto found = static_cast<std::size_t>(known - kFingers.begin());
                if (source && *source != found) movable = false;
                source = found;
            }
            uses.push_back({ name, boneData, block, header.blocks[skinData] });
            // Transform, bounding sphere, and the vertices with their weights.
            const auto vertices = file.Get<std::uint16_t>(boneData + kTransformSize + 16);
            boneData += kTransformSize + 18 + (hasWeights ? static_cast<std::size_t>(vertices) * 6 : 0);
            if (!file.ok) return Result::kUnsupported;
        }

        // The game hides the parts of a model that belong to a slot other than the one it is worn in.
        if (!dismember) continue;
        const auto partitions = file.Get<std::uint32_t>(at);
        at += 4;
        if (!file.ok || !file.Has(at, static_cast<std::size_t>(partitions) * 4)) return Result::kUnsupported;
        for (std::uint32_t index = 0; index < partitions; ++index, at += 4) {
            if (file.Get<std::uint16_t>(at + 2) == ownSlot) file.Set(at + 2, slot);
        }
    }
    if ((finger && !skinned) || !file.ok) return Result::kUnsupported;

    movable = movable && source;
    if (movable && *source != static_cast<std::size_t>(*finger)) {
        const auto& from = kFingers[*source];
        const auto& to = kFingers[static_cast<std::size_t>(*finger)];
        const auto scale = to.radius / from.radius;
        Transform fit;  // from the space of one bone to that of the other
        fit.scale = scale;
        for (std::size_t axis = 0; axis < 3; ++axis) fit.translation[axis] = to.center[axis] - from.center[axis] * scale;

        std::unordered_map<std::size_t, Transform> moves;  // of the vertices, by skin data, which shapes can share
        std::unordered_set<std::size_t> moved;
        for (const auto& use : uses) {
            const auto& name = header.strings[use.name];
            std::memcpy(adapted.data() + name.offset, to.bone.data(), to.bone.size());
        }
        for (const auto& use : uses) {
            // The game places the vertices through the bone, but a preview can draw them where the file has them. So
            // the ring is taken to where that finger is in the file's pose, as if it had been made for it.
            const bool single = std::ranges::count(uses, use.instance, &BoneUse::instance) == 1;
            const bool first = moved.insert(use.transform).second;
            if (first) {
                const auto fitted = Compose(fit, ReadTransform(file, use.transform));
                WriteTransform(file, use.transform, fitted);
                const auto sphere = use.transform + kTransformSize;
                WriteVector(file, sphere, Apply(fit, ReadVector(file, sphere)));
                file.Set(sphere + 12, file.Get<float>(sphere + 12) * scale);
                const bool shared = std::ranges::any_of(uses, [&](const BoneUse& other) {
                    return other.transform == use.transform && !FindGeometry(file, header, other.instance);
                });
                if (single && !shared) {
                    moves.emplace(use.skinData, Compose(to.rest, fitted));
                    WriteTransform(file, use.transform, Inverse(to.rest));
                    WriteTransform(file, use.skinData, {});
                }
            }
            const auto move = moves.find(use.skinData);
            if (move == moves.end()) continue;
            const auto geometry = FindGeometry(file, header, use.instance);
            if (!geometry) continue;
            for (const auto& vertices : geometry->vertices) {
                if (moved.insert(vertices.offset).second) MoveVertices(file, vertices.offset, vertices.size, vertices.layout, move->second);
            }
            for (const auto sphere : geometry->spheres) {
                if (!moved.insert(sphere).second) continue;
                WriteVector(file, sphere, Apply(move->second, ReadVector(file, sphere)));
                file.Set(sphere + 12, file.Get<float>(sphere + 12) * move->second.scale);
            }
        }
        if (!file.ok) return Result::kUnsupported;
    }
    nif = std::move(adapted);
    return movable ? Result::kMoved : Result::kKept;
}
