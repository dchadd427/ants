#pragma once

#include "ants_app/render3d/gltf_asset.hpp"
#include "ants_sim/sim_engine.hpp"

#include <array>
#include <unordered_map>

namespace ants::app::render3d {

using BiteTile = std::array<uint8_t, 32 * 32>;
using CrumbColor = std::array<float, 3>;

struct FoodProfile {
    float x{}, z{}, width{}, depth{}, height{};
    BiteTile footprint{};
    CrumbColor tint{};
    bool layered{};
    struct Span {
        float low{1e9f}, high{-1e9f};
    };
    std::vector<Span> spans;
};

struct FoodCrumbs {
    float x{}, y{}, z{}, angle{}, start{};
    CrumbColor color{};
};

const CrumbColor* food_tint(std::string_view stage_one);
FoodProfile food_profile(const BakedGltfCpu& mesh, CrumbColor tint);
void erode_food(BiteTile& mask, const BiteTile& footprint, float fraction, float angle, bool directed);

class FoodBiteAtlas3D {
public:
    static constexpr unsigned binding = 3;
    static constexpr int unit = 9;
    uint64_t vram_bytes() const {
        return texture_ ? 65536u + params_.size() + wall_bytes_ : 0u;
    }
    bool init();
    void shutdown();
    void reset();
    void begin(const sim::Grid& grid, float now);
    const sim::FoodObject* lookup(const sim::Grid& grid, int32_t col, int32_t row) const;
    bool available(const sim::FoodObject& food) const;
    float track(const sim::FoodObject& food, const sim::Grid& grid, const sim::WorldState& world,
                const FoodProfile& profile, float x, float y, float z, float scale);
    bool finish();
    void draw_walls(const float* matrix, uint32_t& calls);
    const std::vector<FoodCrumbs>& crumbs() const { return visible_; }

private:
    struct WallVertex {
        float x, y, z;
        CrumbColor tint;
        float height, layered;
    };
    struct Slot {
        std::vector<WallVertex> walls;
        BiteTile mask;
        std::vector<FoodCrumbs> bursts;
        bool visible{}, was_visible{};
        uint16_t units{}, remaining{}, tile{};
        bool seen{};
    };
    struct Parameters {
        float x, z, inv_width, inv_depth;
        CrumbColor tint;
        float pad;
    };
    struct Observation {
        size_t index{};
        uint16_t previous{}, remaining{};
    };
    std::unordered_map<uint32_t, Observation> anchors_;
    std::vector<Slot> slots_;
    std::unordered_map<uint32_t, size_t> active_;
    std::vector<FoodCrumbs> visible_;
    void build_walls(Slot& slot, const FoodProfile& p, float x, float y, float z, float scale);
    gl::GLuint texture_{}, vao_{}, vbo_{};
    gl::GLsizei count_{};
    size_t wall_bytes_{};
    GlShaderProgram wall_program_;
    GlUniformBuffer params_;
    float time_{};
    bool changed_{};
};

void collect_food_crumbs(const std::vector<FoodCrumbs>& bursts, float time, struct VfxFrameData& out);

} // namespace ants::app::render3d
