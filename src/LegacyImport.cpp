#include "LegacyImport.h"

#include "OutfitRuntime.h"

#include <algorithm>
#include <charconv>
#include <format>
#include <limits>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>

namespace
{
    using nlohmann::json;

    constexpr std::size_t kMaxNameBytes = 64;
    constexpr auto kVariant = "Default";

    // The state numbers of the original mod (its StateType).
    constexpr std::pair<std::uint32_t, const char*> kStates[]{
        { 0, "world" }, { 1, "town" }, { 2, "dungeons" }, { 9, "cities" }, { 12, "combat" },
        { 3, "worldSnow" }, { 4, "townSnow" }, { 5, "dungeonsSnow" }, { 10, "citiesSnow" },
        { 6, "worldRain" }, { 7, "townRain" }, { 8, "dungeonsRain" }, { 11, "citiesRain" }
    };

    // The original leaves out every field that has its default value.
    const json& Field(const json& object, const char* key)
    {
        static const json missing;
        if (!object.is_object()) return missing;
        const auto match = object.find(key);
        return match != object.end() ? *match : missing;
    }

    std::string Text(const json& value) { return value.is_string() ? value.get<std::string>() : std::string{}; }

    std::optional<std::uint32_t> Number(std::string_view text, int base)
    {
        std::uint32_t value = 0;
        const auto parsed = std::from_chars(text.data(), text.data() + text.size(), value, base);
        return !text.empty() && parsed.ec == std::errc{} && parsed.ptr == text.data() + text.size() ? std::optional(value) : std::nullopt;
    }

    std::string Lower(std::string text)
    {
        for (auto& character : text) if (character >= 'A' && character <= 'Z') character += 'a' - 'A';
        return text;
    }

    // Shortens without cutting a UTF-8 character in half.
    std::string Shorten(std::string text, std::size_t bytes)
    {
        if (text.size() <= bytes) return text;
        while (bytes && (static_cast<unsigned char>(text[bytes]) & 0xC0) == 0x80) --bytes;
        text.resize(bytes);
        return text;
    }

    std::string OutfitName(const std::string& original, int attempt)
    {
        const auto suffix = attempt == 0 ? std::string{} : attempt == 1 ? std::string(" (imported)") : std::format(" (imported {})", attempt);
        auto name = original.empty() ? std::string("Imported outfit") : original;
        std::ranges::replace_if(name, [](unsigned char character) { return character < 0x20; }, ' ');
        return Shorten(std::move(name), kMaxNameBytes - suffix.size()) + suffix;
    }

    using ItemKeys = std::set<std::pair<std::string, std::uint32_t>>;

    // Empty when the outfit has been changed in a way the original cannot have.
    std::optional<ItemKeys> PlainItems(const json& outfit)
    {
        const auto& variants = Field(outfit, "variants");
        if (!variants.is_array() || variants.size() != 1 || Text(Field(variants[0], "name")) != kVariant) return std::nullopt;
        ItemKeys keys;
        for (const auto& item : Field(variants[0], "items")) {
            const auto id = Number(Text(Field(item, "localId")), 16);
            if (!id || Field(item, "hidden") == true) return std::nullopt;
            keys.emplace(Lower(Text(Field(item, "plugin"))), *id);
        }
        return keys;
    }

    json NewOutfit(const std::string& name, const json& armors)
    {
        json items = json::array();
        if (armors.is_array()) for (const auto& armor : armors) {
            const auto plugin = Text(Field(armor, "modName"));
            const auto& id = Field(armor, "localFormId");
            if (plugin.empty() || !id.is_number_unsigned()) continue;
            const auto localId = std::format("{:03X}", id.get<std::uint32_t>() & 0xFFFFFF);
            // The name is only seen while the plugin is not loaded; the original does not store one.
            items.push_back({ { "plugin", plugin }, { "localId", localId }, { "name", "Item " + localId } });
        }
        return { { "name", name }, { "variants", json::array({ { { "name", kVariant }, { "items", std::move(items) } } }) } };
    }

    const json* FindByName(const json& outfits, const std::string& name)
    {
        for (const auto& outfit : outfits) if (Text(Field(outfit, "name")) == name) return &outfit;
        return nullptr;
    }
}

std::optional<std::uint32_t> LegacyImport::ClosestCharacter(std::uint32_t formId, const std::vector<std::uint32_t>& candidates)
{
    constexpr std::uint32_t kFar = (std::numeric_limits<std::uint32_t>::max)();
    constexpr std::uint32_t kMaxDistance = 32;
    // Another candidate has to be this many times farther away, or the choice would be a guess.
    constexpr std::uint32_t kClearly = 4;
    const auto isLight = [](std::uint32_t id) { return (id >> 24) == 0xFE; };
    const auto loadIndex = [&](std::uint32_t id) { return isLight(id) ? (id >> 12) & 0xFFF : id >> 24; };
    const auto localId = [&](std::uint32_t id) { return isLight(id) ? id & 0xFFF : id & 0xFFFFFF; };

    std::uint32_t closest = 0;
    std::uint32_t distance = kFar;
    std::uint32_t nextDistance = kFar;
    for (const auto id : candidates) {
        if (isLight(id) != isLight(formId) || localId(id) != localId(formId)) continue;
        const auto current = (std::max)(loadIndex(id), loadIndex(formId)) - (std::min)(loadIndex(id), loadIndex(formId));
        if (current < distance) {
            nextDistance = std::exchange(distance, current);
            closest = id;
        } else {
            nextDistance = (std::min)(nextDistance, current);
        }
    }
    if (distance > kMaxDistance || nextDistance < distance * kClearly) return std::nullopt;
    return closest;
}

std::optional<LegacyImport::Result> LegacyImport::Merge(const json& legacy, const json& current, const FindCharacter& findCharacter)
{
    if (!legacy.is_object() || (!legacy.contains("outfits") && !legacy.contains("actorOutfitAssignments"))) return std::nullopt;
    Result result{ .data = current };
    auto& outfits = result.data["outfits"];
    auto& characters = result.data["managedNpcs"];
    if (!outfits.is_array()) outfits = json::array();
    if (!characters.is_array()) characters = json::array();

    // The original does not tell upper from lower case in outfit names.
    std::unordered_map<std::string, std::string> importedNames;
    if (const auto& source = Field(legacy, "outfits"); source.is_array()) for (const auto& legacyOutfit : source) {
        if (!legacyOutfit.is_object()) continue;
        const auto original = Text(Field(legacyOutfit, "name"));
        for (int attempt = 0;; ++attempt) {
            auto name = OutfitName(original, attempt);
            auto outfit = NewOutfit(name, Field(legacyOutfit, "armors"));
            if (const auto* existing = FindByName(outfits, name)) {
                if (PlainItems(*existing) != PlainItems(outfit)) continue;
                ++result.existingOutfits;
            } else if (outfits.size() >= OutfitRuntime::kMaxOutfits) {
                ++result.skippedOutfits;
                break;
            } else {
                outfits.push_back(std::move(outfit));
                ++result.outfits;
            }
            importedNames[Lower(original)] = std::move(name);
            break;
        }
    }

    std::set<std::string> managed;
    for (const auto& character : characters) managed.insert(Text(Field(character, "formId")));
    if (const auto& source = Field(legacy, "actorOutfitAssignments"); source.is_object()) for (const auto& [key, assignment] : source.items()) {
        std::map<std::string, std::string> contexts;
        const auto assign = [&](const char* context, const json& name) {
            if (const auto match = importedNames.find(Lower(Text(name))); match != importedNames.end()) contexts[context] = match->second;
        };
        // Without automatic switching the original shows the current outfit everywhere, whatever else is assigned.
        if (Field(assignment, "stateBasedAutoSwitchEnabled") == true) {
            const auto& states = Field(assignment, "stateBasedOutfits");
            for (const auto& [state, context] : kStates) assign(context, Field(states, std::to_string(state).c_str()));
        }
        if (!contexts.contains("world")) assign("world", Field(assignment, "currentOutfitName"));
        if (contexts.empty()) continue;

        const auto formId = Number(key, 10);
        auto character = formId ? findCharacter(*formId) : std::nullopt;
        if (!character || characters.size() >= OutfitRuntime::kMaxManagedNpcs) {
            ++result.skippedCharacters;
            continue;
        }
        if (!managed.insert(Text(Field(*character, "formId"))).second) {
            ++result.existingCharacters;
            continue;
        }
        (*character)["enabled"] = true;
        for (const auto context : OutfitRuntime::kAssignmentKeys) {
            const auto match = contexts.find(context);
            (*character)[context] = { { "outfit", match != contexts.end() ? match->second : "" }, { "variant", match != contexts.end() ? kVariant : "" } };
        }
        if (Text(Field(*character, "formId")) != std::format("{:08X}", *formId)) ++result.movedCharacters;
        characters.push_back(std::move(*character));
        ++result.characters;
    }
    return result;
}
