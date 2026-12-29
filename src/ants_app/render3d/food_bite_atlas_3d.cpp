#include "ants_app/render3d/food_bite_atlas_3d.hpp"

#include <algorithm>
#include <cmath>
#include <queue>

namespace ants::app::render3d {

const CrumbColor* food_tint(std::string_view name) {
    static constexpr struct {
        std::string_view name;
        CrumbColor tint;
    } foods[] = {
        {"fdburgr1", {.86f, .46f, .18f}}, {"fdpizz1", {1.f, .65f, .23f}},   {"fdtwink1", {1.f, .76f, .34f}},
        {"fdcrakr1", {.92f, .72f, .41f}}, {"fdcraks1", {.93f, .53f, .15f}}, {"fdsteak1", {.57f, .15f, .09f}},
        {"fdpretz1", {.85f, .56f, .26f}}, {"fdjelo1", {.82f, .035f, .06f}}, {"fdeggs1", {1.f, .87f, .55f}},
        {"fdgumw1", {.95f, .32f, .09f}},  {"fdcola1", {.34f, .09f, .022f}}, {"fdchick1", {.97f, .68f, .41f}},
        {"fdcornd1", {.98f, .52f, .19f}}, {"fdsuckr1", {.96f, .24f, .21f}}, {"fdchoc1", {.32f, .10f, .035f}},
        {"fdpmeat1", {.86f, .36f, .25f}}, {"fdfish1", {.39f, .14f, .046f}}};
    for (const auto& food : foods)
        if (food.name == name) return &food.tint;
    return nullptr;
}

// Project the edible triangles once. A stick can span most of a GLB, and
// counting empty corners as lost food makes the first several bites invisible.
FoodProfile food_profile(const BakedGltfCpu& mesh, CrumbColor tint) {
    FoodProfile p{};
    p.tint = tint;
    // Three height samples per mask texel. Store only the vertical envelope
    // of edible triangles, excluding handles, packaging and bones.
    p.spans.resize(96 * 96);
    p.x = p.z = 1e9f;
    float right = -1e9f, bottom = -1e9f;
    // Static nodes are baked already. Animated food keeps its node-local
    // coordinates, so project its rest row in the same space as setBite.
    std::vector<RigidVertex> rest;
    if (!mesh.pose_rgba32f.empty()) {
        rest = mesh.vertices;
        for (auto& v : rest) {
            const float* m = mesh.pose_rgba32f.data() + 12u * v.node_idx;
            const float x = v.px, y = v.py, z = v.pz;
            v.px = m[0]*x + m[1]*y + m[2]*z + m[3];
            v.py = m[4]*x + m[5]*y + m[6]*z + m[7];
            v.pz = m[8]*x + m[9]*y + m[10]*z + m[11];
        }
    }
    const auto& vertices = rest.empty() ? mesh.vertices : rest;
    for (const auto& v : vertices) {
        if (v.flags & kRigidFlagInedible) continue;
        p.x = std::min(p.x, v.px);
        p.z = std::min(p.z, v.pz);
        right = std::max(right, v.px);
        bottom = std::max(bottom, v.pz);
        p.height = std::max(p.height, v.py);
    }
    p.width = std::max(.001f, right - p.x);
    p.depth = std::max(.001f, bottom - p.z);
    for (size_t i = 2; i < mesh.indices.size(); i += 3) {
        const auto& a = vertices[mesh.indices[i - 2]];
        if (a.flags & kRigidFlagInedible) continue;
        const auto& b = vertices[mesh.indices[i - 1]];
        const auto& c = vertices[mesh.indices[i]];
        const float bx = b.px - a.px, bz = b.pz - a.pz, cx = c.px - a.px, cz = c.pz - a.pz;
        const float det = bx * cz - bz * cx;
        if (std::abs(det) < 1e-12f) continue;
        auto cell = [](float v) { return std::clamp(static_cast<int>(v * 96.f), 0, 95); };
        const int x0 = cell((std::min({a.px, b.px, c.px}) - p.x) / p.width);
        const int x1 = cell((std::max({a.px, b.px, c.px}) - p.x) / p.width);
        const int z0 = cell((std::min({a.pz, b.pz, c.pz}) - p.z) / p.depth);
        const int z1 = cell((std::max({a.pz, b.pz, c.pz}) - p.z) / p.depth);
        for (int z = z0; z <= z1; ++z)
            for (int x = x0; x <= x1; ++x) {
                const float dx = p.x + (static_cast<float>(x) + .5f) * p.width / 96.f - a.px;
                const float dz = p.z + (static_cast<float>(z) + .5f) * p.depth / 96.f - a.pz;
                const float u = (dx * cz - dz * cx) / det, v = (dz * bx - dx * bz) / det;
                if (u < 0 || v < 0 || u + v > 1) continue;
                const float height = a.py + u * (b.py - a.py) + v * (c.py - a.py);
                auto& span = p.spans[static_cast<size_t>(96 * z + x)];
                span.low = std::min(span.low, height);
                span.high = std::max(span.high, height);
                p.footprint[static_cast<size_t>(32 * (z / 3) + x / 3)] = 1;
            }
    }
    return p;
}

namespace {
float tx(size_t i) { return static_cast<float>(i % 32u) - 15.5f; }
float tz(size_t i) { return static_cast<float>(i / 32u) - 15.5f; }
uint32_t key_of(const sim::FoodObject& f) { return (uint32_t{f.row} << 16) | f.col; }
} // namespace

// Rank the surviving core outwards. A texel may join only through an
// already retained four-neighbour closer to the centre. Every prefix is
// connected, and intersecting with the old mask prevents regrowth.
void erode_food(BiteTile& mask, const BiteTile& footprint, float fraction, float angle, bool directed) {
    if (fraction >= 1.f) return;
    const float dx = std::cos(angle), dz = std::sin(angle);
    std::array<float, 1024> cost{};
    int area = 0;
    for (size_t i = 0; i < mask.size(); ++i) {
        const float x = tx(i), z = tz(i);
        const float r = std::sqrt(x * x + z * z);
        const float a = std::atan2(z, x);
        const float facing = std::max(0.f, (x * dx + z * dz) / r);
        const float scoop = directed ? 2.25f * facing * facing * facing * facing * facing * facing : 0.f;
        cost[i] = r * (1.f + scoop + .048f * std::sin(7.f * a + angle) + .024f * std::cos(13.f * a));
        area += footprint[i];
    }
    int left = std::max(1, static_cast<int>(std::lround(static_cast<float>(area) * fraction)));
    using Candidate = std::pair<float, size_t>;
    std::priority_queue<Candidate, std::vector<Candidate>, std::greater<Candidate>> frontier;
    BiteTile seen{}, keep{};
    auto visit = [&](size_t i) {
        if (seen[i] || mask[i] < 128) return;
        seen[i] = 1;
        frontier.emplace(cost[i], i);
    };
    for (size_t i : {495u, 496u, 527u, 528u})
        visit(i);
    float edge = 0.f;
    while (left > 0 && !frontier.empty()) {
        const auto [score, i] = frontier.top();
        frontier.pop();
        keep[i] = 1;
        left -= footprint[i];
        edge = std::max(edge, score);
        if (i % 32u > 0 && tx(i) < 0) visit(i - 1);
        if (i % 32u < 31 && tx(i) > 0) visit(i + 1);
        if (i >= 32 && tz(i) < 0) visit(i - 32);
        if (i < 992 && tz(i) > 0) visit(i + 32);
    }
    for (size_t i = 0; i < mask.size(); ++i) {
        const float value = 127.5f + (edge - cost[i]) * 64.f;
        const auto next =
            static_cast<uint8_t>(keep[i] ? std::clamp(value, 140.f, 255.f) : std::clamp(value, 0.f, 115.f));
        mask[i] = std::min(mask[i], next);
    }
}

bool FoodBiteAtlas3D::init() {
    slots_.resize(64);
    constexpr const char* vs = R"GLSL(
layout(location=0) in vec3 a_pos;
layout(location=1) in vec3 a_tint;
layout(location=2) in vec2 a_height;
uniform mat4 u_viewProj;
out vec3 v_position;
out vec3 v_tint;
out float v_height;
flat out float v_layered;
void main() {
    v_position = a_pos;
    v_tint = a_tint;
    v_height = a_height.x;
    v_layered = a_height.y;
    gl_Position = u_viewProj * vec4(a_pos,1.0);
}
)GLSL";
    constexpr const char* fs = R"GLSL(
in vec3 v_position;
in vec3 v_tint;
in float v_height;
flat in float v_layered;
out vec4 fragColor;
float hash(vec3 p) {
    p = fract(p * vec3(.1031,.1030,.0973));
    p += dot(p,p.yxz+33.33);
    return fract((p.x+p.y)*p.z);
}
void main() {
    vec3 n = normalize(cross(dFdx(v_position), dFdy(v_position)));
    float key = max(0.0,dot(n,normalize(vec3(-0.58,0.6,0.55))));
    float ao = mix(.54,1.0,smoothstep(.0,.75,v_height));
    float grain = hash(floor(v_position*68.0));
    float pit = smoothstep(.79,.98,hash(floor(v_position*31.0)));
    float detail = mix(1.0,.92+.19*grain-.32*pit,1.0-smoothstep(.025,.095,length(fwidth(v_position))));
    vec3 base = sqrt(v_tint);
    if (v_layered > .5) {
        float h = v_height + .014*sin(11.0*v_position.x) + .012*grain;
        base = mix(base,vec3(.44,.23,.13),smoothstep(.19,.22,h)-smoothstep(.38,.40,h));
        base = mix(base,vec3(1.,.71,.15),smoothstep(.38,.40,h)-smoothstep(.44,.46,h));
        base = mix(base,vec3(.87,.25,.11),smoothstep(.44,.46,h)-smoothstep(.50,.53,h));
        base = mix(base,vec3(.64,.76,.23),smoothstep(.50,.53,h)-smoothstep(.56,.59,h));
    }
    vec3 crumb = base * (.82+.22*key) * ao * detail;
    fragColor = vec4(crumb,1.0);
}
)GLSL";
    if (!wall_program_.compile("food_wall", vs, fs)) return false;
    gl::gen_vertex_arrays(1, &vao_);
    gl::gen_buffers(1, &vbo_);
    gl::bind_vertex_array(vao_);
    gl::bind_buffer(gl::kArrayBuffer, vbo_);
    for (unsigned i = 0; i < 3; ++i) {
        gl::enable_vertex_attrib_array(i);
        gl::vertex_attrib_pointer(i, i == 2 ? 2 : 3, gl::kFloat, gl::kFalse, sizeof(WallVertex),
                                  reinterpret_cast<const void*>(i * 3u * sizeof(float)));
    }
    gl::bind_vertex_array(0u);
    gl::gen_textures(1, &texture_);
    gl::bind_texture(gl::kTexture2D, texture_);
    gl::tex_image_2d(gl::kTexture2D, 0, gl::kR8, 256, 256, 0, gl::kRed, gl::kUnsignedByte, nullptr);
    for (auto param : {gl::kTextureMinFilter, gl::kTextureMagFilter})
        gl::tex_parameter_i(gl::kTexture2D, param, gl::kLinear);
    static_assert(sizeof(Parameters) == 32);
    if (!texture_ || !params_.create(64 * sizeof(Parameters))) return false;
    // Showcases can use the shared shader before the first gameplay frame.
    finish();
    return true;
}

void FoodBiteAtlas3D::shutdown() {
    reset();
    wall_program_.destroy();
    if (vao_) gl::delete_vertex_arrays(1, &vao_);
    if (vbo_) gl::delete_buffers(1, &vbo_);
    vao_ = vbo_ = 0;
    wall_bytes_ = 0;
    if (texture_) gl::delete_textures(1, &texture_);
    texture_ = 0;
    params_.destroy();
}

void FoodBiteAtlas3D::reset() {
    count_ = 0;
    anchors_.clear();
    active_.clear();
    visible_.clear();
    for (auto& slot : slots_)
        slot.units = 0;
    time_ = -1.f;
    changed_ = true;
}

void FoodBiteAtlas3D::begin(const sim::Grid& grid, float now) {
    if (now + .05f < time_) reset();
    visible_.clear();
    for (auto& pair : active_) {
        auto& slot = slots_[pair.second];
        slot.seen = false;
        slot.was_visible = slot.visible;
        slot.visible = false;
    }
    const auto& foods = grid.food_objects();
    for (size_t i = 0; i < foods.size(); ++i) {
        const auto& food = foods[i];
        const auto key = key_of(food);
        auto& obs = anchors_[key];
        // Keep the first object at a shared anchor, just like Grid.
        if (obs.index < i && key_of(foods[obs.index]) == key) continue;
        obs.index = i;
        obs.previous = obs.remaining;
        obs.remaining = food.remaining;
        if (!food.remaining || food.remaining >= food.units) continue;
        const auto it = active_.find(key_of(food));
        if (it != active_.end()) slots_[it->second].seen = true;
    }
    for (auto it = active_.begin(); it != active_.end();) {
        auto& slot = slots_[it->second];
        if (slot.seen) {
            ++it;
            continue;
        }
        slot.units = 0;
        changed_ = true;
        it = active_.erase(it);
    }
    time_ = now;
}

const sim::FoodObject* FoodBiteAtlas3D::lookup(const sim::Grid& grid, int32_t col, int32_t row) const {
    const auto key = (static_cast<uint32_t>(row) << 16) | static_cast<uint32_t>(col);
    const auto it = anchors_.find(key);
    if (it == anchors_.end() || it->second.index >= grid.food_objects().size()) return nullptr;
    const auto& food = grid.food_objects()[it->second.index];
    return key_of(food) == key ? &food : nullptr;
}

bool FoodBiteAtlas3D::available(const sim::FoodObject& food) const {
    // Preserve the LVL stage on overflow rather than showing a full meal.
    return active_.size() < slots_.size() || active_.count(key_of(food)) ||
           std::any_of(
               slots_.begin(), slots_.end(), [](const auto& slot) { return !slot.visible && !slot.was_visible; });
}

float FoodBiteAtlas3D::track(const sim::FoodObject& food, const sim::Grid& grid, const sim::WorldState& world,
                             const FoodProfile& p, float x, float y, float z, float scale) {
    const uint32_t key = key_of(food);
    auto it = active_.find(key);
    if (it == active_.end()) {
        size_t n = 0;
        while (n < slots_.size() && slots_[n].units)
            ++n;
        if (n == slots_.size()) {
            // Reclaim an off-camera tile. Re-entry reconstructs from remaining.
            const auto victim = std::find_if(active_.begin(), active_.end(), [&](const auto& pair) {
                const auto& s = slots_[pair.second];
                return !s.visible && !s.was_visible;
            });
            if (victim == active_.end()) return 0.f;
            n = victim->second;
            active_.erase(victim);
            slots_[n].units = 0;
        }
        it = active_.emplace(key, n).first;
    }
    const size_t index = it->second;
    auto& slot = slots_[index];
    slot.visible = true;
    const bool fresh =
        slot.units != food.units || slot.tile != food.stage_tiles.front() || slot.remaining < food.remaining;
    if (fresh) {
        slot.units = food.units;
        slot.tile = food.stage_tiles.front();
        slot.remaining = food.units;
        slot.bursts.clear();
        slot.mask.fill(255);
        const Parameters data{p.x, p.z, 1.f / p.width, 1.f / p.depth, p.tint, 0.f};
        params_.upload(&data, sizeof(data), index * sizeof(data));
    }
    if (slot.remaining != food.remaining) {
        const float w = p.width * scale, d = p.depth * scale;
        const float mx = x + p.x * scale + .5f * w, mz = z + p.z * scale + .5f * d;
        std::vector<float> contacts;
        for (const auto& ant : world.ants) {
            if (ant.state != sim::UnitState::HarvestingFood && ant.action != 5u) continue;
            bool adjacent = false;
            for (int j = -1; j <= 1 && !adjacent; ++j)
                for (int i = -1; i <= 1; ++i) {
                    const sim::TileCoord pos{ant.tile_x + i, ant.tile_y + j};
                    if (!grid.in_bounds(pos)) continue;
                    const auto& cell = grid.get_cell(pos);
                    if ((pos.x == food.col && pos.y == food.row) ||
                        (cell.anchor_x == food.col && cell.anchor_y == food.row)) {
                        adjacent = true;
                        break;
                    }
                }
            if (adjacent)
                contacts.push_back(std::atan2((static_cast<float>(ant.tile_y) + .5f - mz) / d,
                                              (static_cast<float>(ant.tile_x) + .5f - mx) / w));
        }
        const bool live = anchors_.at(key).previous == slot.remaining;
        slot.bursts.clear();
        if (!live) contacts.clear();
        const float seed = static_cast<float>(key % 997u) * .133f;
        if (contacts.empty()) contacts.push_back(seed);
        // A crowd can include ants winding up for the next harvest.
        contacts.resize(std::min(contacts.size(), static_cast<size_t>(slot.remaining - food.remaining)));
        const float delta =
            static_cast<float>(slot.remaining - food.remaining) / static_cast<float>(contacts.size());
        for (size_t j = 0; j < contacts.size(); ++j) {
            const float angle = contacts[j];
            const float count =
                static_cast<float>(food.remaining) + delta * static_cast<float>(contacts.size() - 1 - j);
            erode_food(slot.mask, p.footprint, count / static_cast<float>(food.units), angle, live);
            if (live) {
                const float dx = std::cos(angle), dz = std::sin(angle);
                float best = -1e9f;
                size_t site = 495;
                for (size_t i = 0; i < slot.mask.size(); ++i) {
                    if (!p.footprint[i] || slot.mask[i] < 128) continue;
                    const float score = tx(i) * dx + tz(i) * dz - 2.f * std::abs(tx(i) * dz - tz(i) * dx);
                    if (score > best) {
                        best = score;
                        site = i;
                    }
                }
                const auto& surface = p.spans[(3 * (site / 32) + 1) * 96 + 3 * (site % 32) + 1];
                const float top = surface.high < surface.low ? p.height : surface.high;
                slot.bursts.push_back({mx + tx(site) * w / 32.f, y + top * scale, mz + tz(site) * d / 32.f,
                                       std::atan2(dz * d, dx * w), time_, p.tint});
            }
        }
        build_walls(slot, p, x, y, z, scale);
        slot.remaining = food.remaining;
        changed_ = true;
        gl::active_texture(gl::kTexture0 + unit);
        gl::bind_texture(gl::kTexture2D, texture_);
        gl::tex_sub_image_2d(gl::kTexture2D, 0, static_cast<int>(index % 8) * 32, static_cast<int>(index / 8) * 32,
                             32, 32, gl::kRed, gl::kUnsignedByte, slot.mask.data());
        gl::active_texture(gl::kTexture0);
    }
    visible_.insert(visible_.end(), slot.bursts.begin(), slot.bursts.end());
    // Reserve negative phases below any physically meaningful roll angle.
    return -100.f - static_cast<float>(index);
}

// Trace the same bilinear 0.5 isocontour as the fragment shader. Discard
// alone exposes the underside of a closed GLB, leaving air between layers.
void FoodBiteAtlas3D::build_walls(Slot& slot, const FoodProfile& p, float x, float y, float z, float scale) {
    slot.walls.clear();
    auto value = [&](int a, int b) {
        const int i = std::clamp(a, 0, 31), j = std::clamp(b, 0, 31);
        return static_cast<float>(slot.mask[static_cast<size_t>(j * 32 + i)]) - 127.5f;
    };
    auto sample = [&](float u, float v) {
        const int i = static_cast<int>(std::floor(u)), j = static_cast<int>(std::floor(v));
        const float a = u - static_cast<float>(i), b = v - static_cast<float>(j);
        return (1 - a) * ((1 - b) * value(i, j) + b * value(i, j + 1)) +
               a * ((1 - b) * value(i + 1, j) + b * value(i + 1, j + 1));
    };
    struct Point {
        float u, v;
    };
    auto vertex = [&](Point pt, bool top) {
        const float u = (pt.u + .5f) / 32.f, v = (pt.v + .5f) / 32.f;
        const float sx = u * 96.f - .5f, sz = v * 96.f - .5f;
        const int ix = static_cast<int>(std::floor(sx)), iz = static_cast<int>(std::floor(sz));
        float weight = 0.f, height = 0.f;
        for (int i = ix; i <= ix + 1; ++i)
            for (int j = iz; j <= iz + 1; ++j) {
                if (i < 0 || i >= 96 || j < 0 || j >= 96) continue;
                const auto& span = p.spans[static_cast<size_t>(96 * j + i)];
                if (span.low > span.high) continue;
                const float w =
                    (1.f - std::abs(sx - static_cast<float>(i))) * (1.f - std::abs(sz - static_cast<float>(j)));
                height += w * (top ? span.high : span.low);
                weight += w;
            }
        return WallVertex{x + (p.x + u * p.width) * scale,           y + height * scale / std::max(.001f, weight),
                          z + (p.z + v * p.depth) * scale,           p.tint,
                          weight > .001f ? (top ? 1.f : 0.f) : -1.f, p.layered ? 1.f : 0.f};
    };
    auto segment = [&](Point a, Point b) {
        auto lo = vertex(a, false), hi = vertex(a, true), end = vertex(b, false), cap = vertex(b, true);
        if (lo.height < 0 || end.height < 0) return;
        slot.walls.insert(slot.walls.end(), {lo, hi, end, end, hi, cap});
    };
    constexpr float step = .25f;
    for (int j = -2; j < 126; ++j)
        for (int i = -2; i < 126; ++i) {
            const float u = static_cast<float>(i) * step, v = static_cast<float>(j) * step;
            const Point corners[] = {{u, v}, {u + step, v}, {u + step, v + step}, {u, v + step}};
            const float values[] = {sample(u, v), sample(u + step, v), sample(u + step, v + step),
                                    sample(u, v + step)};
            Point edge[4]{};
            int n = 0;
            for (int k = 0; k < 4; ++k) {
                const int l = (k + 1) % 4;
                if ((values[k] < 0) == (values[l] < 0)) continue;
                const float t = values[k] / (values[k] - values[l]);
                edge[n++] = {u + (corners[k].u - u) * (1 - t) + (corners[l].u - u) * t,
                             v + (corners[k].v - v) * (1 - t) + (corners[l].v - v) * t};
            }
            if (n >= 2) segment(edge[0], edge[1]);
            if (n == 4) segment(edge[2], edge[3]);
        }
}

void FoodBiteAtlas3D::draw_walls(const float* matrix, uint32_t& calls) {
    if (!count_) return;
    wall_program_.use();
    wall_program_.set_mat4("u_viewProj", matrix);
    gl::disable(gl::kCullFace);
    gl::bind_vertex_array(vao_);
    gl::draw_arrays(gl::kTriangles, 0, count_);
    gl::bind_vertex_array(0u);
    ++calls;
}

bool FoodBiteAtlas3D::finish() {
    for (const auto& entry : active_) {
        const auto& slot = slots_[entry.second];
        if (slot.visible != slot.was_visible) changed_ = true;
    }
    if (changed_) {
        std::vector<WallVertex> walls;
        for (const auto& entry : active_) {
            const auto& slot = slots_[entry.second];
            if (slot.visible) walls.insert(walls.end(), slot.walls.begin(), slot.walls.end());
        }
        count_ = static_cast<gl::GLsizei>(walls.size());
        if (count_) {
            wall_bytes_ = walls.size() * sizeof(WallVertex);
            gl::bind_buffer(gl::kArrayBuffer, vbo_);
            gl::buffer_data(gl::kArrayBuffer, static_cast<gl::GLsizeiptr>(walls.size() * sizeof(WallVertex)),
                            walls.data(), gl::kDynamicDraw);
        }
    }
    if (!changed_ && active_.empty()) return false;
    params_.bind_base(binding);
    gl::active_texture(gl::kTexture0 + unit);
    gl::bind_texture(gl::kTexture2D, texture_);
    gl::active_texture(gl::kTexture0);
    const bool dirty = changed_;
    changed_ = false;
    return dirty;
}

} // namespace ants::app::render3d
