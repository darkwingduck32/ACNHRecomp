#include "game_world.h"

#include <algorithm>
#include <bitset>
#include <charconv>
#include <cmath>
#include <stdexcept>

namespace native_scene {
namespace {

[[noreturn]] void invalid_recipe() {
    throw std::invalid_argument("invalid streamed world model recipe");
}

class RecipeReader {
public:
    explicit RecipeReader(std::string_view source) : remaining_(source) {}

    bool consume(std::string_view token) {
        space();
        if (!remaining_.starts_with(token)) return false;
        remaining_.remove_prefix(token.size());
        return true;
    }

    void expect(std::string_view token) {
        if (!consume(token)) invalid_recipe();
    }

    std::string_view text() {
        expect("\"");
        const auto end = remaining_.find('"');
        if (end == std::string_view::npos) invalid_recipe();
        const auto value = remaining_.substr(0, end);
        remaining_.remove_prefix(end + 1);
        return value;
    }

    std::string identifier(bool texture = false) {
        constexpr std::string_view name = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_";
        constexpr std::string_view texture_name = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_.^-";
        const auto value = text();
        if (value.empty() || value.size() > (texture ? 160u : 95u) ||
            value.find_first_not_of(texture ? texture_name : name) != std::string_view::npos)
            invalid_recipe();
        return std::string(value);
    }

    template<class T> T number() {
        space();
        if (remaining_.empty()) invalid_recipe();
        T value{};
        const auto result = std::from_chars(remaining_.data(), remaining_.data() + remaining_.size(), value);
        if (result.ec != std::errc{} || !std::isfinite(double(value))) invalid_recipe();
        remaining_.remove_prefix(result.ptr - remaining_.data());
        return value;
    }

    bool boolean() {
        if (consume("true")) return true;
        expect("false");
        return false;
    }

    std::optional<WorldTextureSource> texture() {
        if (consume("null")) return {};
        expect("[");
        auto archive = identifier();
        expect(",");
        auto name = identifier(true);
        expect("]");
        return WorldTextureSource{std::move(archive), std::move(name)};
    }

    void finish() {
        space();
        if (!remaining_.empty()) invalid_recipe();
    }

private:
    void space() {
        const auto start = remaining_.find_first_not_of(" \t\r\n");
        remaining_.remove_prefix(start == std::string_view::npos ? remaining_.size() : start);
    }
    std::string_view remaining_;
};

std::vector<GameSkinBinding> read_bindings(RecipeReader& value) {
    std::vector<GameSkinBinding> result;
    value.expect("[");
    if (value.consume("]")) return result;
    do {
        if (result.size() >= 256) invalid_recipe();
        value.expect("[");
        GameSkinBinding binding{value.number<uint32_t>(), {}};
        if (binding.bone > 255) invalid_recipe();
        value.expect(",");
        value.expect("[");
        for (size_t i = 0; i < binding.inverse.size(); ++i) {
            if (i) value.expect(",");
            binding.inverse[i] = value.number<float>();
        }
        value.expect("]");
        value.expect("]");
        result.push_back(binding);
    } while (value.consume(","));
    value.expect("]");
    return result;
}

std::array<uint8_t, 3> read_tint(RecipeReader& value) {
    std::array<uint8_t, 3> color{};
    value.expect("[");
    for (size_t i = 0; i < color.size(); ++i) {
        if (i) value.expect(",");
        const auto channel = value.number<uint32_t>();
        if (channel > 255) invalid_recipe();
        color[i] = static_cast<uint8_t>(channel);
    }
    value.expect("]");
    return color;
}

WorldFaces read_faces(RecipeReader& value) {
    if (value.consume("null")) return WorldFaces::front;
    const auto face = value.text();
    if (face == "front") return WorldFaces::front;
    if (face == "back") return WorldFaces::back;
    if (face == "both") return WorldFaces::both;
    invalid_recipe();
}

}  // namespace

WorldMeshRecipe read_world_recipe(std::string_view json) {
    RecipeReader value(json);
    enum Field { archive, model, shape, joints, cutoff, blend, foreground, color, opacity, gradient, channel, tint,
                 bindings, blend_faces, front_faces_only };
    constexpr std::array<std::string_view, 15> fields{"archive", "model", "shape", "joints", "cutoff", "blend",
        "foreground", "color", "opacity", "gradient", "channel", "tint", "bindings", "blend_faces", "front_faces_only"};
    std::bitset<fields.size()> present;
    WorldMeshRecipe recipe;
    uint32_t joint_count{};
    value.expect("{");
    do {
        const auto key = value.text();
        const auto field = std::ranges::find(fields, key) - fields.begin();
        if (field == fields.size() || present[field]) invalid_recipe();
        present.set(field);
        value.expect(":");
        switch (field) {
            case archive: recipe.archive = value.identifier(); break;
            case model: recipe.model = value.identifier(); break;
            case shape: recipe.shape = value.identifier(); break;
            case joints: joint_count = value.number<uint32_t>(); break;
            case cutoff: if (!value.consume("null")) recipe.cutoff = value.number<float>(); break;
            case blend: recipe.blend = value.boolean(); break;
            case foreground: recipe.foreground = value.boolean(); break;
            case color: recipe.material.color = value.texture(); break;
            case opacity: recipe.material.opacity = value.texture(); break;
            case gradient: recipe.material.gradient = value.texture(); break;
            case channel:
                if (!value.consume("null")) {
                    const auto component = value.text();
                    if (component.size() != 1 || std::string_view("RGBA").find(component) == std::string_view::npos)
                        invalid_recipe();
                    recipe.material.channel = component.front();
                }
                break;
            case tint: if (!value.consume("null")) recipe.material.tint = read_tint(value); break;
            case bindings: recipe.bindings = read_bindings(value); break;
            case blend_faces: recipe.faces = read_faces(value); break;
            case front_faces_only: recipe.front_faces_only = value.boolean(); break;
        }
    } while (value.consume(","));
    value.expect("}");
    value.finish();
    const auto& material = recipe.material;
    if (!present[archive] || !present[model] || !present[shape] || !present[joints] || !present[cutoff] ||
        !present[blend] || joint_count != recipe.bindings.size() ||
        (material.opacity && !material.color && !material.tint) ||
        (material.gradient && (!material.color || recipe.blend || joint_count)) ||
        (material.channel && !material.color) ||
        (material.tint && (material.color || !material.opacity || !recipe.blend)) ||
        (recipe.cutoff && (*recipe.cutoff < 0 || *recipe.cutoff > 1 || !material.opacity)) ||
        (recipe.faces != WorldFaces::front && !recipe.blend) ||
        (recipe.front_faces_only && (!recipe.cutoff || recipe.blend)))
        invalid_recipe();
    return recipe;
}

std::optional<Scene> GameWorldAssets::waterfall(const GameAssetArchive& falls, std::string_view model,
                                                std::string_view shape) {
    return falls.waterfall(model, shape, archive("FldUnit"));
}

std::optional<Scene> GameWorldAssets::riverbed(const GameAssetArchive& rivers, std::string_view model,
                                               std::string_view shape) {
    return rivers.riverbed(model, shape, archive("FldUnit"));
}

}  // namespace native_scene
