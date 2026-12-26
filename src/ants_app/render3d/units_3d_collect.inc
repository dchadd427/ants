void UnitsRenderer3D::collect(const SceneList& scene,
                              float zoom,
                              float min_tx, float max_tx,
                              float min_tz, float max_tz,
                              float time_sec,
                              std::vector<WaterRipple>& ripples_out,
                              std::vector<InstanceData3D>& carried_lunchboxes_out,
                              const ants::sim::Grid* grid,
                              int32_t quality,
                              bool is_mobile_web,
                              const TerrainRenderer3D* hyper_terrain,
                              bool tight_main_cull) {
    ++collect_epoch_;
    const uint32_t cur_map_w = (grid != nullptr) ? grid->width() : 0u;
    const uint32_t cur_map_h = (grid != nullptr) ? grid->height() : 0u;
    const bool map_changed =
        (last_map_w_ != 0u && cur_map_w != 0u && (cur_map_w != last_map_w_ || cur_map_h != last_map_h_));
    if (cur_map_w != 0u && cur_map_h != 0u) {
        last_map_w_ = cur_map_w;
        last_map_h_ = cur_map_h;
    }
    const bool clock_rewound = (has_collect_time_ && time_sec + 0.05f < last_collect_time_);
    if (map_changed || clock_rewound) {
        flights_.clear();
        linger_deaths_.clear();
        cliff_impacts_.clear();
        has_collect_time_ = false;
    }
    const float frame_dt = has_collect_time_
        ? std::clamp(time_sec - last_collect_time_, 0.0f, 0.15f)
        : 0.0f;
    const bool live_frame = (frame_dt > 1e-4f);
    last_collect_time_ = time_sec;
    has_collect_time_ = true;

    constexpr float kLingerLaydownSec = 1.05f;
    constexpr float kLingerLunchboxHideSec = 0.78f;
    constexpr float kLingerBodyFadeEndSec = 1.32f;
    constexpr float kLingerSkelStartSec = 1.10f;
    constexpr float kLingerSkelRiseEndSec = 1.32f;
    constexpr float kLingerSkelHoldEndSec = 2.30f;
    constexpr float kLingerSkelEndSec = 3.15f;
    constexpr float kSplatSec = 0.30f;
    constexpr float kCliffImpactDurSec = 0.72f;

    if (live_frame) {
        for (auto it = linger_deaths_.begin(); it != linger_deaths_.end(); ) {
            it->second.elapsed += frame_dt;
            if (it->second.elapsed >= kLingerSkelEndSec) {
                it = linger_deaths_.erase(it);
            } else {
                ++it;
            }
        }
        for (auto it = cliff_impacts_.begin(); it != cliff_impacts_.end(); ) {
            it->elapsed += frame_dt;
            if (it->elapsed >= kCliffImpactDurSec) {
                it = cliff_impacts_.erase(it);
            } else {
                ++it;
            }
        }
    }

    auto emit_cliff_impact = [&](uint32_t ant_id, float ix, float iy, float iz, float idrop_h) {
        if (cliff_impacts_.size() >= 24u) {
            cliff_impacts_.erase(cliff_impacts_.begin());
        }
        cliff_impacts_.push_back(CliffImpactVfx{ant_id, ix, iy, iz, idrop_h, 0.0f});
    };

    auto emit_carried_lunchbox = [&](uint32_t ant_id,
                                     ants::sim::AntType ant_type,
                                     size_t cls_idx,
                                     uint32_t cls_lod,
                                     float render_wx,
                                     float y_base,
                                     float render_wz,
                                     float floor_y,
                                     float yaw,
                                     float ant_scale,
                                     float pose_row,
                                     float clip_max_row,
                                     float clip_u,
                                     bool is_carry_walk,
                                     bool apply_tilt,
                                     float tilt_pitch,
                                     float tilt_roll,
                                     float box_fade) {
        // Issue #378: never draw a second standalone `lunchbox.glb` when the ant's own embedded
        // animated `"Lunchbox"` mesh node is already visible at this pose row (all 6 hyperreal classes).
        const auto& emb = lunchbox_embedded_vis_[cls_idx][cls_lod];
        if (!emb.empty()) {
            const int max_r = static_cast<int>(emb.size()) - 1;
            const float pr = std::clamp(pose_row, 0.0f, static_cast<float>(max_r));
            const int rA = static_cast<int>(std::floor(pr));
            const int rCap = std::clamp(static_cast<int>(std::floor(clip_max_row + 0.5f)), rA, max_r);
            const int rB = std::min(rA + 1, rCap);
            if (emb[static_cast<size_t>(rA)] != 0u || emb[static_cast<size_t>(rB)] != 0u) {
                return;
            }
        }
        // Attach lunchbox top handle grip (`y = 0.698` in lunchbox.glb) directly inside the
        // animated `lunchbox_socket` node (under `forearm_left`) using exact GPU pose-row interpolation!
        constexpr float kLunchboxHandleGripY = 0.698f;
        // +114 deg cancels lunchbox.glb's -24 deg bake -> +90 deg so handle runs front-to-back & clasp faces outward.
        constexpr float kLunchboxSideYawOffset = 1.98967535f;
        const float box_scale = 0.455f * ant_scale * box_fade;

        const auto& sock_rows = lunchbox_sockets_[cls_idx][cls_lod];
        float mp_x = (ant_type == ants::sim::AntType::Combat) ? 0.46f : 0.26f;
        float mp_y = 0.41f;
        float mp_z = (ant_type == ants::sim::AntType::Combat) ? 0.40f : 0.16f;
        if (!sock_rows.empty()) {
            const int max_r = static_cast<int>(sock_rows.size()) - 1;
            const float pr = std::clamp(pose_row, 0.0f, static_cast<float>(max_r));
            const int rA = static_cast<int>(std::floor(pr));
            const int rCap = std::clamp(static_cast<int>(std::floor(clip_max_row + 0.5f)), rA, max_r);
            const int rB = std::min(rA + 1, rCap);
            const float frac = pr - std::floor(pr);
            const auto& pA = sock_rows[static_cast<size_t>(rA)];
            const auto& pB = sock_rows[static_cast<size_t>(rB)];
            mp_x = lerpf(pA[0], pB[0], frac);
            mp_y = lerpf(pA[1], pB[1], frac);
            mp_z = lerpf(pA[2], pB[2], frac);
        }

        if (apply_tilt) {
            const float bcr = std::cos(tilt_roll);
            const float bsr = std::sin(tilt_roll);
            const float tx_r = mp_x * bcr - mp_y * bsr;
            const float ty_r = mp_x * bsr + mp_y * bcr;
            mp_x = tx_r;
            mp_y = ty_r;
            const float bcp = std::cos(tilt_pitch);
            const float bsp = std::sin(tilt_pitch);
            const float ty_p = mp_y * bcp + mp_z * bsp;
            const float tz_p = -mp_y * bsp + mp_z * bcp;
            mp_y = ty_p;
            mp_z = tz_p;
        }
        const float cs = std::cos(yaw);
        const float sn = std::sin(yaw);
        const float sock_wx = render_wx + (mp_x * cs + mp_z * sn) * ant_scale;
        const float sock_wy = y_base + mp_y * ant_scale;
        const float sock_wz = render_wz + (-mp_x * sn + mp_z * cs) * ant_scale;

        // Natural side-pendulum swing tilt aligned strictly to the ant's travel axis (compensating lunchbox.glb's
        // -24 deg bake) with exact top-handle pivot math so the handle stays locked inside the swinging hand!
        constexpr float kTwoPi = 6.283185307f;
        float swing_fwd = 0.0f;
        float swing_out = 0.06f;
        if (is_carry_walk) {
            const float ph = kTwoPi * clip_u;
            swing_fwd = 0.50f * std::sin(ph - 0.28f);  // ~ +/-29 deg fore-and-aft pendulum swing at the side
            swing_out = 0.09f + 0.035f * std::cos(2.0f * ph);
        } else {
            swing_fwd = 0.065f * std::sin(time_sec * 2.6f + static_cast<float>(ant_id) * 1.13f);
        }
        // Decompose ant-local (swing_fwd along +Z, swing_out along +X) into lunchbox.glb local (roll, pitch)
        // accounting for lunchbox.glb's -24 deg bake (cos(-24)=0.913545, sin(-24)=-0.406737).
        const float roll_rad = -0.913545f * swing_fwd - 0.406737f * swing_out;
        const float pitch_rad = -0.406737f * swing_fwd + 0.913545f * swing_out;
        const float box_yaw = yaw + kLunchboxSideYawOffset;

        // Exact top-handle grip `(0, kLunchboxHandleGripY, 0)` after shader's roll -> pitch -> yaw -> scale.
        const float cr = std::cos(roll_rad);
        const float sr = std::sin(roll_rad);
        const float cp = std::cos(pitch_rad);
        const float sp = std::sin(pitch_rad);
        const float hx = -kLunchboxHandleGripY * sr;
        const float hy1 = kLunchboxHandleGripY * cr;
        const float hy = hy1 * cp;
        const float hz = -hy1 * sp;
        const float cby = std::cos(box_yaw);
        const float sby = std::sin(box_yaw);
        const float rot_hx = (hx * cby + hz * sby) * box_scale;
        const float rot_hy = hy * box_scale;
        const float rot_hz = (-hx * sby + hz * cby) * box_scale;

        InstanceData3D box{};
        box.x = sock_wx - rot_hx;
        box.y = std::max(floor_y + 0.015f, sock_wy - rot_hy);
        box.z = sock_wz - rot_hz;
        box.yaw = box_yaw;
        box.pose_row = 0.0f;
        box.clip_max_row = 0.0f;
        box.scale = box_scale;
        box.extra = pitch_rad;
        box.team_id = 0.0f;
        box.allow_underwater = 0.0f;
        box.flags = 2.0f;  // fog_exempt (>= 0.5) + per-instance pitch/roll tilt (> 1.5) in PBR & shadow passes
        box.phase = roll_rad;
        carried_lunchboxes_out.push_back(box);
    };
#if defined(__EMSCRIPTEN__)
    active_lod_ = web_lod_for(zoom, quality, is_mobile_web);
#else
    (void)quality;
    (void)is_mobile_web;
    active_lod_ = (zoom >= kLodSwitchZoom) ? 0u : 1u;
#endif
    for (auto& b : buckets_) b.clear();
    ambient_bug_bucket_.clear();
    ant_skeleton_bucket_.clear();
    combat_skeleton_bucket_.clear();
    flat_instances_.clear();
    draw_groups_.clear();
    shadow_pose_hash_ = 14695981039346656037ull;

    constexpr float kCullMargin = 9.0f;

    // Collect active anthill mounds so ants climb ON TOP of the 3D volcano slope & enter/hatch via the top crater
    std::vector<AnthillSurface> anthills;
    anthills.reserve(4u);
    for (const SceneStructure& s : scene.structures) {
        if (s.kind != SceneStructureKind::Anthill) continue;
        anthills.push_back(make_anthill_surface(s.anchor_col, s.anchor_row, s.team_or_kind));
    }

    for (const SceneAnt& ant : scene.ants) {
        // Fog of War & OthersView are already strictly gated by SceneList (single source of truth).
        // Never hide dud-bomb Burn ants (a.frozen is set for 2D burn overlay suppression, but 3D plays BlownUp!).
        const bool is_burn_overlay = (ant.state == ants::sim::UnitState::Burn || ant.burn_elapsed_ms >= 0);
        if (ant.frozen && !is_burn_overlay) continue;

        if (!ant.is_powering_up()) {
            last_normal_type_[ant.id] = ant.type;
        }

        float base_tx = static_cast<float>(ant.draw_x) / 32.0f;
        const float base_tz = static_cast<float>(ant.draw_y) / 32.0f;
        if (hyper_terrain) base_tx += hyper_terrain->deck_offset(base_tx, base_tz);
        const float target_yaw = kFacingYawRad[ant.facing & 7u];
        // Issue #298: Calibrated dynamic head tilt toward 53-deg overhead camera on S/SE/SW facings
        // (Fire Ant has -15.5 deg helmet brim -> S +6.0 deg, SE/SW +5.0 deg; other 5 classes -> S +14.0 deg, SE/SW +11.5 deg).
        const uint8_t fdir = ant.facing & 7u;
        const bool is_fire_ant = (ant.type == ants::sim::AntType::Fire);
        constexpr float kDegToRad = 3.14159265f / 180.0f;
        const float target_head_pitch = (fdir == 4u)
            ? ((is_fire_ant ? 6.0f : 14.0f) * kDegToRad)
            : ((fdir == 3u || fdir == 5u) ? ((is_fire_ant ? 5.0f : 11.5f) * kDegToRad) : 0.0f);

        // Per-ant distance-synchronized walk phase + presentation-only XZ/yaw smoothing between
        // discrete sim/sprite steps (zero moonwalking and zero tick-stepping jitter, never alters sim state).
        WalkTrack& wt = walks_[ant.id];
        const size_t raw_cls = static_cast<size_t>(ant.type) < kAntClassCount ? static_cast<size_t>(ant.type) : 0u;
        const float stride_tiles = kStrideTilesPerCycle[raw_cls];
        bool pos_settled = true;
        bool yaw_settled = true;
        float slope_dt = 0.0f;
        if (wt.last_seen == 0u || time_sec + 0.05f < wt.last_time) {
            wt.prev_tx = base_tx;
            wt.prev_tz = base_tz;
            wt.smooth_tx = base_tx;
            wt.smooth_tz = base_tz;
            wt.smooth_yaw = target_yaw;
            wt.smooth_head_pitch = target_head_pitch;
            wt.smooth_slope_pitch = 0.0f;
            wt.smooth_slope_roll = 0.0f;
            wt.last_time = time_sec;
            wt.time_since_step = 0.0f;
            wt.est_speed = ant.is_on_mud ? 1.04f : 2.50f;
            wt.accum_dist = 0.0;
            wt.total_cycles = static_cast<double>(std::fmod(static_cast<float>(ant.id) * 0.61803399f, 1.0f));
        } else {
            const float dt = std::clamp(time_sec - wt.last_time, 0.0f, 0.15f);
            slope_dt = dt;
            const float delta_dist = std::hypot(base_tx - wt.prev_tx, base_tz - wt.prev_tz);
            const bool is_walk_state = (ant.state == ants::sim::UnitState::Walking);
            if (delta_dist > 1.5f) {
                // Teleport guard (e.g., knockback/respawn): snap without spinning legs.
                wt.time_since_step = 0.0f;
                wt.smooth_tx = base_tx;
                wt.smooth_tz = base_tz;
                wt.smooth_yaw = target_yaw;
                wt.smooth_head_pitch = target_head_pitch;
            } else {
                if (delta_dist > 1e-4f && is_walk_state) {
                    wt.accum_dist += static_cast<double>(delta_dist);
                    const float step_dt = std::max(0.016f, wt.time_since_step + dt);
                    const float inst_speed = std::clamp(delta_dist / step_dt, 0.55f, 4.5f);
                    wt.est_speed = lerpf(wt.est_speed, inst_speed, 0.35f);
                    wt.time_since_step = 0.0f;
                    wt.last_move_time = time_sec;
                } else if (is_walk_state) {
                    wt.time_since_step = std::min(wt.time_since_step + dt, 0.12f);
                    const float target_spd = ant.is_on_mud ? 1.04f : 2.50f;
                    wt.est_speed = lerpf(wt.est_speed, target_spd, std::min(1.0f, dt * 4.0f));
                } else {
                    wt.time_since_step = 0.0f;
                }

                if (dt <= 1e-5f) {
                    wt.smooth_tx = base_tx;
                    wt.smooth_tz = base_tz;
                    wt.smooth_yaw = target_yaw;
                    wt.smooth_head_pitch = target_head_pitch;
                } else {
                    constexpr float kPosSmoothRate = 22.0f;
                    const float pos_err = std::hypot(base_tx - wt.smooth_tx, base_tz - wt.smooth_tz);
                    if (pos_err < 1e-3f) {
                        wt.smooth_tx = base_tx;
                        wt.smooth_tz = base_tz;
                    } else {
                        const float pos_alpha = 1.0f - std::exp(-kPosSmoothRate * dt);
                        wt.smooth_tx = lerpf(wt.smooth_tx, base_tx, pos_alpha);
                        wt.smooth_tz = lerpf(wt.smooth_tz, base_tz, pos_alpha);
                        pos_settled = false;
                    }

                    constexpr float kYawSmoothRate = 22.0f;
                    constexpr float kPiYaw = 3.14159265f;
                    constexpr float kTwoPiYaw = 6.28318531f;
                    float yaw_diff = target_yaw - wt.smooth_yaw;
                    while (yaw_diff > kPiYaw) yaw_diff -= kTwoPiYaw;
                    while (yaw_diff < -kPiYaw) yaw_diff += kTwoPiYaw;
                    if (std::fabs(yaw_diff) < 1e-3f) {
                        wt.smooth_yaw = target_yaw;
                    } else {
                        const float yaw_alpha = 1.0f - std::exp(-kYawSmoothRate * dt);
                        wt.smooth_yaw += yaw_diff * yaw_alpha;
                        yaw_settled = false;
                    }
                    const float pitch_alpha = 1.0f - std::exp(-dt / 0.10f);
                    wt.smooth_head_pitch += (target_head_pitch - wt.smooth_head_pitch) * pitch_alpha;
                }
            }
            const double smooth_dist = wt.accum_dist +
                (is_walk_state ? static_cast<double>(std::min(wt.time_since_step, 0.085f) * wt.est_speed) : 0.0);
            const double smooth_cycles = smooth_dist / static_cast<double>(stride_tiles);
            if (smooth_cycles > wt.total_cycles) {
                wt.total_cycles = smooth_cycles;
            } else if (!is_walk_state) {
                wt.accum_dist = wt.total_cycles * static_cast<double>(stride_tiles);
            }
            wt.prev_tx = base_tx;
            wt.prev_tz = base_tz;
            wt.last_time = time_sec;
        }
        wt.last_seen = collect_epoch_;
        const bool walk_grace = (time_sec >= wt.last_move_time) && ((time_sec - wt.last_move_time) < 0.11f);
        const float walk_phase = static_cast<float>(wt.total_cycles - std::floor(wt.total_cycles));
        float tx = wt.smooth_tx;
        float tz = wt.smooth_tz;

        // Presentation-only ballistic XZ + parabolic gravity arc for BlownBack / Hit / Cliff-Fall flights.
        const float base_ground_y = (hyper_terrain != nullptr)
            ? hyper_terrain->sample_hyper_height(base_tx, base_tz + kGroundAnchorZOffset)
            : 0.0f;
        FlightTrack& ft = flights_[ant.id];
        const bool is_flight_state = (ant.state == ants::sim::UnitState::Knockback ||
                                      ant.state == ants::sim::UnitState::Flinch);
        if (ft.last_seen == 0u) {
            ft.prev_tx = base_tx;
            ft.prev_tz = base_tz;
            ft.prev_y = base_ground_y;
        }
        bool flight_in_air = false;
        bool flight_cliff_fall = false;
        bool flight_flip = false;  // sheer-cliff somersault; ramp-sized drops only get a gentle lean
        float flight_drop_eff = 0.0f;
        constexpr float kFlipDropTiles = 1.75f;
        float flight_u = 0.0f;
        float flight_y = base_ground_y;
        auto compute_flight_duration = [](bool is_kb, bool is_cliff, int16_t drop_elev, float drop_h) noexcept -> float {
            const float base_dur = is_kb ? 0.40f : 0.22f;
            if (drop_elev >= 200) {
                const float extra = std::clamp(static_cast<float>(drop_elev - 150) * 0.0011f, 0.22f, 0.88f);
                return base_dur + extra;
            }
            if (is_cliff) {
                // Issue #369: fall time grows smoothly with sqrt(drop) (free-fall), so a modest ramp hop is brisk and a sheer cliff hangs.
                return base_dur + std::clamp(0.14f + 0.30f * std::sqrt(std::max(0.0f, drop_h)), 0.25f, 0.76f);
            }
            return base_dur;
        };
        auto touch_down = [&]() {
            emit_cliff_impact(ant.id, ft.target_tx, ft.target_y, ft.target_tz, ft.drop_eff);
            ft.impact_time = time_sec;
            tx = wt.smooth_tx = ft.target_tx;
            tz = wt.smooth_tz = ft.target_tz;
        };
        if (is_flight_state) {
            const float jump = std::hypot(base_tx - ft.prev_tx, base_tz - ft.prev_tz);
            const bool trigger_flight =
                !ft.active && (jump > 0.55f || (ant.flight_drop_elev >= 200 && jump > 0.25f));
            if (trigger_flight) {
                ft.impact_time = -10.0f;
                ft.active = true;
                ft.start_tx = ft.prev_tx;
                ft.start_tz = ft.prev_tz;
                ft.start_y = ft.prev_y;
                ft.target_tx = base_tx;
                ft.target_tz = base_tz;
                ft.target_y = base_ground_y;
                ft.drop_h = std::max(0.0f, ft.start_y - ft.target_y);
                ft.drop_eff = std::max(ft.drop_h, static_cast<float>(ant.flight_drop_elev) * 0.001f);
                ft.is_knockback = (ant.state == ants::sim::UnitState::Knockback);
                ft.is_cliff_fall = (ft.drop_h > 0.65f || ant.flight_drop_elev >= 200);
                ft.start_time = time_sec;
                ft.duration = compute_flight_duration(ft.is_knockback, ft.is_cliff_fall, ant.flight_drop_elev, ft.drop_h);
            } else if (ft.active) {
                ft.target_tx = base_tx;
                ft.target_tz = base_tz;
                ft.target_y = base_ground_y;
                ft.drop_h = std::max(0.0f, ft.start_y - ft.target_y);
                ft.drop_eff = std::max(ft.drop_eff, std::max(ft.drop_h, static_cast<float>(ant.flight_drop_elev) * 0.001f));
                if (!ft.is_cliff_fall && (ft.drop_h > 0.65f || ant.flight_drop_elev >= 200)) {
                    ft.is_cliff_fall = true;
                    ft.duration = std::max(ft.duration,
                        compute_flight_duration(ft.is_knockback, true, ant.flight_drop_elev, ft.drop_h));
                }
            }
            if (ft.active) {
                const float elapsed = time_sec - ft.start_time;
                if (elapsed >= ft.duration || elapsed < 0.0f) {
                    if (ft.is_cliff_fall && elapsed >= ft.duration) {
                        touch_down();
                    }
                    ft.active = false;
                } else {
                    flight_in_air = true;
                    flight_cliff_fall = ft.is_cliff_fall;
                    flight_drop_eff = ft.drop_eff;
                    flight_flip = ft.is_cliff_fall && ft.drop_eff >= kFlipDropTiles;
                    flight_u = std::clamp(elapsed / std::max(0.05f, ft.duration), 0.0f, 1.0f);
                    tx = lerpf(ft.start_tx, ft.target_tx, flight_u);
                    tz = lerpf(ft.start_tz, ft.target_tz, flight_u);
                    // Issue #369: peak height scales smoothly with the drop (a ramp hop stays low, a sheer cliff arcs high).
                    const float arc_peak = ft.is_cliff_fall
                        ? std::clamp(0.22f + ft.drop_eff * 0.20f, 0.30f, 1.10f)
                        : (ft.is_knockback ? 0.45f : 0.18f);
                    // True parabolic gravity arc: launches up & out over cliff lip, hangs over abyss,
                    // then accelerates sharply downward under gravity (u*u) to slam onto target_y at u = 1.0.
                    flight_y = ft.start_y + (ft.target_y - ft.start_y) * (flight_u * flight_u) +
                               4.0f * arc_peak * flight_u * (1.0f - flight_u);
                    wt.smooth_tx = tx;
                    wt.smooth_tz = tz;
                }
            }
        } else {
            if (ft.active && ft.is_cliff_fall) {
                touch_down();
            }
            ft.active = false;
        }
        ft.prev_tx = base_tx;
        ft.prev_tz = base_tz;
        ft.prev_y = base_ground_y;
        ft.last_seen = collect_epoch_;
        wt.anchor = {tx, flight_in_air ? flight_y : base_ground_y, tz};

        const bool is_drowning = ant.is_drowning || ant.state == ants::sim::UnitState::Drowning;
        const float impact_age = time_sec - ft.impact_time;
        const bool splatting = impact_age >= 0.0f && impact_age < kSplatSec;
        // Canyon knock-offs end as Drowning in the sim. Keep ordinary swimming deaths untouched.
        const bool canyon_fatal = is_drowning && grid && grid->canyon() &&
            (impact_age < kLingerSkelEndSec || linger_deaths_.count(ant.id) != 0u);
        const bool is_land_death = canyon_fatal ||
            ((ant.state == ants::sim::UnitState::Dead || (ant.loco_clip >= 102u && ant.loco_clip <= 105u)) &&
             !is_drowning);
        if (!is_land_death) {
            linger_deaths_.erase(ant.id);
        }

        if (tx < min_tx - kCullMargin || tx > max_tx + kCullMargin ||
            tz < min_tz - kCullMargin || tz > max_tz + kCullMargin) {
            continue;
        }

        // Two-stage land death, also used after a fatal canyon drop.
        // - Live gameplay (dt > 0 or already tracked in linger_deaths_): presentation-only unhurried
        //   choreography that persists cleanly after world.ants removes the ant at kDeathMs:
        //     Stage 1 (0.00..1.32 s): full Death1..Death4 lay-down over 1.05 s, hides carried lunchbox
        //       at 0.78 s, smoothly shrinks/cross-fades out across 1.05..1.32 s.
        //     Stage 2 (1.10..3.15 s): body-matched 3D PBR Ant Skeleton materializes at (x, hill_y + ground_y, z)
        //       in the exact fallen yaw, rests on the dirt (1.10..2.30 s), then gently sinks into the ground (2.30..3.15 s).
        // - Frozen single-frame harness (dt == 0 and no prior live entry): preserves exact death_u staging
        //   (0.35 / 0.40 / 0.96) plus elevated ground_y for deterministic unit-test coverage.
        float death_u = 0.0f;
        if (is_land_death) {
            const uint32_t death_variant = (ant.loco_clip >= 102u && ant.loco_clip <= 105u)
                ? static_cast<uint32_t>(ant.loco_clip - 102u)
                : (ant.id & 3u);
            const float sk_wz = tz + kGroundAnchorZOffset;
            float sk_hill_y = 0.0f;
            for (const AnthillSurface& hill : anthills) {
                const float dome_y = anthill_surface_y(hill, tx, sk_wz);
                if (dome_y > sk_hill_y) sk_hill_y = dome_y;
            }
            const float sk_ground_y = (hyper_terrain != nullptr)
                ? hyper_terrain->sample_hyper_height(tx, sk_wz)
                : 0.0f;

            auto ldit = linger_deaths_.find(ant.id);
            if (ldit != linger_deaths_.end() || live_frame || splatting) {
                if (ldit == linger_deaths_.end()) {
                    LingerDeath ld{};
                    ld.id = ant.id;
                    ld.player_id = ant.player_id;
                    ld.type = ant.type;
                    ld.variant = death_variant & 3u;
                    ld.tx = tx;
                    ld.tz = tz;
                    ld.yaw = wt.smooth_yaw;
                    ld.hill_y = sk_hill_y;
                    ld.ground_y = sk_ground_y;
                    ld.is_holding = ant.is_holding;
                    if (splatting) ld.splat_age = impact_age;
                    ld.elapsed = splatting ? 0.0f : std::clamp(static_cast<float>(ant.clip_elapsed_ms) * 0.001f, 0.0f, 0.15f);
                    ld.last_sim_epoch = collect_epoch_;
                    linger_deaths_.emplace(ant.id, ld);
                } else {
                    LingerDeath& ld = ldit->second;
                    ld.last_sim_epoch = collect_epoch_;
                    if (ld.elapsed < 0.20f) {
                        ld.tx = tx;
                        ld.tz = tz;
                        ld.yaw = wt.smooth_yaw;
                        ld.hill_y = sk_hill_y;
                        ld.ground_y = sk_ground_y;
                    }
                }
                wt.anchor = {tx, sk_hill_y + sk_ground_y, tz};
                continue;
            }

            const float dur_ms = static_cast<float>(ants::sim::effect_spec::kDeathMs[death_variant & 3u]);
            death_u = static_cast<float>(ant.clip_elapsed_ms) / std::max(1.0f, dur_ms);

            if (death_u >= 0.96f) {
                continue;
            }
            const bool is_combat_skel = (ant.type == ants::sim::AntType::Combat);
            const GlModelAsset& sk_model = is_combat_skel ? combat_skeleton_model_ : ant_skeleton_model_;
            if (death_u >= 0.35f && sk_model.valid()) {
                static constexpr const char* kSkelClips[4] = {"death1", "death2", "death3", "death4"};
                const BakedClip* sclip = sk_model.find_clip(kSkelClips[death_variant & 3u]);
                const float skel_s = clamp01((death_u - 0.35f) / 0.61f);
                float s_pose_row = 0.0f;
                float s_max_row = 0.0f;
                if (sclip != nullptr && sclip->frame_count > 1u) {
                    s_pose_row = static_cast<float>(sclip->start_row) +
                                 skel_s * static_cast<float>(sclip->frame_count - 1u);
                    s_max_row = static_cast<float>(sclip->start_row + sclip->frame_count - 1u);
                }
                const size_t sk_cls_idx = static_cast<size_t>(ant.type) < kAntClassCount
                    ? static_cast<size_t>(ant.type) : 0u;
                InstanceData3D sk{};
                sk.x = tx;
                sk.y = sk_hill_y + sk_ground_y;
                sk.z = sk_wz;
                sk.yaw = wt.smooth_yaw;  // inherits the fallen ant's exact facing!
                sk.pose_row = s_pose_row;
                sk.clip_max_row = s_max_row;
                sk.scale = kAntScale * kAntClassScaleMul[sk_cls_idx];
                sk.extra = 0.0f;
                sk.team_id = 0.0f;
                sk.allow_underwater = 0.0f;  // crisp ground-absorption discard at world y < -0.035
                sk.flags = 1.0f;             // fog_exempt: ant already strictly gated by health::ant_drawn
                sk.phase = std::fmod(static_cast<float>(ant.id) * 0.37f, 1.0f);
                if (is_combat_skel) {
                    combat_skeleton_bucket_.push_back(sk);
                } else {
                    ant_skeleton_bucket_.push_back(sk);
                }
                const uint64_t sqx = static_cast<uint64_t>(static_cast<int32_t>(std::floor(sk.x * 64.0f)));
                const uint64_t sqy = static_cast<uint64_t>(static_cast<int32_t>(std::floor(sk.y * 64.0f)));
                const uint64_t sqz = static_cast<uint64_t>(static_cast<int32_t>(std::floor(sk.z * 64.0f)));
                const uint64_t sqp = static_cast<uint64_t>(static_cast<int32_t>(std::floor(sk.pose_row * 4.0f)));
                shadow_pose_hash_ ^= (static_cast<uint64_t>(ant.id) * UINT64_C(0x517CC1B727220A95)) ^
                                     (sqx * UINT64_C(0x9E3779B97F4A7C15)) ^ (sqy * UINT64_C(0xD6E8FEB86659FD93)) ^
                                     (sqz * UINT64_C(0xBF58476D1CE4E5B9)) ^
                                     (sqp * UINT64_C(0x2545F4914F6CDD1D)) ^ UINT64_C(0xCAFEBABE00000001);
                shadow_pose_hash_ *= UINT64_C(1099511628211);
            }
            if (death_u >= 0.40f) {
                continue;
            }
        }

        // `getpow` (CHD 55): morph swaps rendered ant class cleanly at 50% (385 ms) inside glowing morph aura,
        // with subtle heroic vertical lift (+0.14 world Y at peak) and elastic emergence overshoot on u in [0.50, 0.78].
        ants::sim::AntType render_type = ant.type;
        float morph_scale_mul = 1.0f;
        float morph_yaw_add = 0.0f;
        float morph_y_lift = 0.0f;
        if (ant.is_powering_up()) {
            constexpr float kPi = 3.14159265f;
            const auto prev_it = last_normal_type_.find(ant.id);
            const ants::sim::AntType prev_type =
                (prev_it != last_normal_type_.end()) ? prev_it->second : ants::sim::AntType::Worker;
            render_type = resolve_getpow_render_class(prev_type, ant.type, ant.clip_elapsed_ms);
            const float u = std::clamp(static_cast<float>(ant.clip_elapsed_ms) / static_cast<float>(kGetPowDurationMs), 0.0f, 1.0f);
            const float sin_u = (u > 0.0f && u < 1.0f) ? std::sin(kPi * u) : 0.0f;
            morph_y_lift = 0.14f * sin_u;
            const float pinch = sin_u * std::exp(-std::pow((u - 0.50f) / 0.10f, 2.0f));
            float emerge_pop = 0.0f;
            if (u > 0.50f && u < 0.78f) {
                const float pop_u = (u - 0.50f) / 0.28f;
                const float pop_s = std::sin(kPi * pop_u);
                emerge_pop = 0.16f * pop_s * pop_s;
            }
            morph_scale_mul = 1.0f - 0.20f * pinch + emerge_pop;
            morph_yaw_add = u * (2.0f * kPi);
        }

        const size_t cls_idx = static_cast<size_t>(render_type) < kAntClassCount
            ? static_cast<size_t>(render_type) : 0u;
        // Guard against inverted-polycount LOD1 packs: only use LOD1 when it is actually lighter than LOD0.
        const uint32_t cls_lod =
            (active_lod_ == 1u && models_[cls_idx][1u].valid() &&
             models_[cls_idx][1u].opaque_index_count() < models_[cls_idx][0u].opaque_index_count())
                ? 1u : 0u;
        const GlModelAsset& model = models_[cls_idx][cls_lod];
        if (!model.valid()) continue;

        bool loops = true;
        const char* fallback_key = "idle";
        const char* clip_key = select_clip_name(ant, walk_grace, loops, fallback_key);
        const bool flailing = flight_in_air && flight_cliff_fall;
        const bool recovering = splatting && !flight_in_air && !is_drowning && !ant.is_swimming &&
            !is_burn_overlay && !ant.is_powering_up() && model.find_clip("splat") != nullptr;
        if (flailing) {
            clip_key = "fall";
            fallback_key = "blownup";
        } else if (recovering) {
            clip_key = "splat";
        }
        const BakedClip* clip = model.find_clip(clip_key);
        if (clip == nullptr && fallback_key != nullptr) {
            clip = model.find_clip(fallback_key);
        }
        if (clip == nullptr) {
            clip = model.find_clip("idle");
            loops = true;
        }

        const bool is_walk_clip = (std::strcmp(clip_key, "walk") == 0 || std::strcmp(clip_key, "carrywalk") == 0);
        const bool is_bridge_work =
            (ant.state == ants::sim::UnitState::BuildingBridge ||
             ant.state == ants::sim::UnitState::DemolishingBridge);
        float pose_row = 0.0f;
        float clip_max_row = 0.0f;
        float clip_u = 0.0f;
        float analytical_blink = 0.0f;
        if (clip != nullptr && clip->frame_count > 1u && clip->duration > 1e-4f) {
            if (flailing) {
                clip_u = std::fmod(flight_u * ft.duration / clip->duration, 1.0f);
            } else if (recovering) {
                clip_u = impact_age / kSplatSec;
            } else if (is_walk_clip) {
                clip_u = walk_phase;
            } else if (is_bridge_work) {
                // Sync shovel build/remove cycle directly to sim clip_elapsed_ms (matching gravel/water audio & VFX).
                const auto mc = ants::sim::movement::clip_by_chd(ant.loco_clip, ant.loco_mirrored);
                const float sim_dur = (mc.valid() && mc.total_duration_ms() > 0u)
                    ? (static_cast<float>(mc.total_duration_ms()) * 0.001f)
                    : clip->duration;
                const float denom = std::max(0.05f, sim_dur);
                const float elapsed_sec = static_cast<float>(ant.clip_elapsed_ms) * 0.001f;
                const float local_t = std::fmod(std::max(0.0f, elapsed_sec), denom);
                clip_u = std::clamp(local_t / denom, 0.0f, 1.0f);
            } else if (clip->key_lower == "idlewater") {
                clip_u = swimmer_idle_water_clip_u(ant.id, time_sec);
            } else if (loops) {
                const float phase = std::fmod(static_cast<float>(ant.id) * 0.61803399f, 1.0f);
                const float local_t = std::fmod(std::max(0.0f, time_sec + phase * clip->duration), clip->duration);
                clip_u = std::clamp(local_t / clip->duration, 0.0f, 1.0f);
            } else if (is_land_death) {
                // Stage 1: complete existing Death1..Death4 lay-down cleanly by u = 0.36
                clip_u = clamp01(death_u / 0.36f);
            } else if (is_burn_overlay) {
                const auto burn_mc = ants::sim::movement::action_clip(
                    ants::sim::movement::ActionClip::Burn, static_cast<uint8_t>(cls_idx), 0u, false);
                const float total_sec = (burn_mc.valid() && burn_mc.total_duration_ms() > 0u)
                    ? (static_cast<float>(burn_mc.total_duration_ms()) * 0.001f)
                    : clip->duration;
                const float elapsed_sec = static_cast<float>(std::max<int32_t>(0, ant.burn_elapsed_ms)) * 0.001f;
                clip_u = std::clamp(elapsed_sec / std::max(0.05f, total_sec), 0.0f, 1.0f);
            } else if (ant.state == ants::sim::UnitState::EnteringBase) {
                // Frame-normalized progress handles Fire's 1.24s afh0 AND wounded-ant stretched heal frames cleanly!
                const auto mc = ants::sim::movement::clip_by_chd(ant.loco_clip, ant.loco_mirrored);
                if (mc.valid() && mc.count > 1u) {
                    const float sub_frac = (ant.frame_dur_ms > 0u)
                        ? std::clamp(static_cast<float>(ant.sub_frame_ms) / static_cast<float>(ant.frame_dur_ms), 0.0f, 1.0f)
                        : 0.0f;
                    clip_u = std::clamp((static_cast<float>(ant.loco_frame) + sub_frac) / static_cast<float>(mc.count), 0.0f, 1.0f);
                } else {
                    clip_u = std::clamp((static_cast<float>(ant.clip_elapsed_ms) * 0.001f) / clip->duration, 0.0f, 1.0f);
                }
            } else {
                const auto mc = ants::sim::movement::clip_by_chd(ant.loco_clip, ant.loco_mirrored);
                const float sim_dur = (mc.valid() && mc.total_duration_ms() > 0u)
                    ? (static_cast<float>(mc.total_duration_ms()) * 0.001f)
                    : clip->duration;
                const float approx_sec = static_cast<float>(ant.clip_elapsed_ms) * 0.001f;
                clip_u = std::clamp(approx_sec / std::max(0.05f, sim_dur), 0.0f, 1.0f);
            }
            float sample_u = clip_u;
            if (ant.state == ants::sim::UnitState::EnteringBase &&
                ant.action != ants::sim::AntUnit::kActionHatch) {
                // A delivery has two halves. Only switch clips while fully hidden.
                sample_u = 2.0f * std::min(clip_u, 1.0f - clip_u);
                if (clip_u > 0.5f) {
                    if (const auto* hatch = model.find_clip("hatch"); hatch && hatch->frame_count > 0u) {
                        clip = hatch;
                        sample_u = 1.0f - sample_u;
                    }
                }
            }
            pose_row = static_cast<float>(clip->start_row) + sample_u * static_cast<float>(clip->frame_count - 1u);
            clip_max_row = static_cast<float>(clip->start_row + clip->frame_count - 1u);
        }

        // Per-ant procedural blink (human-like irregular 2.6-8.2 s intervals, ~15% quick double blinks, seeded by the
        // entity id so ants never blink in unison). Replays the model's Blink-clip eyelids in the vertex shader on top
        // of any awake pose (Idle / Walk / Carry / Attack / Harvest / Swim), so body motion never pops.
        if (model.has_eyelid_blink() && !recovering && !is_land_death && !is_burn_overlay && !is_drowning &&
            !ant.is_powering_up()) {
            const bool awake_state =
                (ant.state == ants::sim::UnitState::Idle ||
                 ant.state == ants::sim::UnitState::GuardIdle ||
                 ant.state == ants::sim::UnitState::Walking ||
                 ant.state == ants::sim::UnitState::Swimming ||
                 ant.state == ants::sim::UnitState::Attacking ||
                 ant.state == ants::sim::UnitState::HarvestingFood);
            if (awake_state) {
                analytical_blink = ant_blink::weight(static_cast<uint32_t>(ant.id), time_sec);
            }
        }

        using S = ants::sim::UnitState;
        float yaw = wt.smooth_yaw + morph_yaw_add;
        const bool clip_is_swim = (clip != nullptr && clip->key_lower == "swim");
        const bool clip_is_idlewater = (clip != nullptr && clip->key_lower == "idlewater");
        const bool is_diving = (ant.state == S::DivingInWater);
        const bool is_exiting = (ant.state == S::ExitingWater);
        const bool is_water_work =
            (ant.state == S::BuildingBridge || ant.state == S::DemolishingBridge) &&
            (ant.is_swimming || (clip != nullptr &&
                (clip->key_lower == "shovelwater" || clip->key_lower == "bridgedemolishwater")));
        const bool in_water_pose = clip_is_swim || clip_is_idlewater || is_diving || is_exiting || is_water_work;
        const bool submerged = clip_is_swim || clip_is_idlewater || is_water_work ||
                               ((ant.is_swimming || ant.state == S::Swimming) && !is_diving && !is_exiting);
        const bool water_wake = in_water_pose || ant.state == S::Drowning;
        float ant_scale = kAntScale * kAntClassScaleMul[cls_idx] * morph_scale_mul;
        if (is_land_death && death_u > 0.33f) {
            const float shrink = 1.0f - smooth01((death_u - 0.33f) / 0.07f);
            if (shrink <= 0.01f) {
                continue;
            }
            ant_scale *= shrink;
        }
        const SwimmerShoreClearance shore =
            (in_water_pose || submerged) ? compute_shoreline_clearance(grid, tx, tz) : SwimmerShoreClearance{};
        float water_y_offset = 0.0f;
        float com_back_frac = 0.0f;
        float shore_w = submerged ? 1.0f : 0.0f;
        float z_anchor_offset = submerged ? shore.parallax_z : kGroundAnchorZOffset;
        float idle_peek = 0.0f;
        if (clip_is_swim) {
            water_y_offset = kSwimmerSwimDepthFrac * ant_scale;
            com_back_frac = 0.42f;
            shore_w = 1.0f;
            z_anchor_offset = shore.parallax_z;
        } else if (clip_is_idlewater) {
            idle_peek = eval_swimmer_idle_peek(clip_u);
            const float buoyant_bob = eval_swimmer_buoyant_bob(ant.id, time_sec, idle_peek);
            water_y_offset =
                (lerpf(kSwimmerIdleHoverDepthFrac, kSwimmerIdlePeekDepthFrac, idle_peek) + buoyant_bob) * ant_scale;
            com_back_frac = lerpf(0.415f, 0.045f, idle_peek);
            shore_w = 1.0f;
            z_anchor_offset = lerpf(shore.parallax_z, 0.0f, idle_peek);
        } else if (is_diving) {
            const float plunge = smooth01((clip_u - 0.52f) / 0.43f);
            water_y_offset = lerpf(0.0f, kSwimmerSwimDepthFrac * ant_scale, plunge);
            const float arch_back = 0.25f * std::sin(clamp01((clip_u - 0.20f) / 0.48f) * 3.14159265f);
            com_back_frac = lerpf(arch_back, 0.42f, plunge);
            shore_w = plunge;
            z_anchor_offset = lerpf(kGroundAnchorZOffset, shore.parallax_z, plunge);
        } else if (is_exiting) {
            const float rise = smooth01(clip_u / 0.45f);
            water_y_offset = lerpf(kSwimmerExitStartDepthFrac * ant_scale, 0.0f, rise);
            shore_w = 1.0f - rise;
            z_anchor_offset = lerpf(shore.parallax_z, kGroundAnchorZOffset, smooth01(clip_u / 0.55f));
        } else if (is_water_work) {
            water_y_offset = kSwimmerWorkDepthFrac * ant_scale;
            shore_w = 0.75f;
            z_anchor_offset = 0.0f;
        } else if (submerged) {
            water_y_offset = kSwimmerSwimDepthFrac * ant_scale;
            shore_w = 1.0f;
            z_anchor_offset = shore.parallax_z;
        }
        // Cancel `strip_root_xz` forward lurch and nudge away from adjacent solid land banks.
        const float water_cx = tx + shore.nudge_x * shore_w;
        const float water_cz = tz + shore.nudge_z * shore_w;
        float render_wx = water_cx - std::sin(yaw) * (com_back_frac * ant_scale);
        float render_wz = water_cz + z_anchor_offset - std::cos(yaw) * (com_back_frac * ant_scale);
        float hill_y = 0.0f;
        const AnthillSurface* support = nullptr;
        float burrow_depth = 0.0f;

        if (!submerged && !anthills.empty()) {
            const bool is_entering = (ant.state == ants::sim::UnitState::EnteringBase);
            const bool is_infiltrating = (ant.state == ants::sim::UnitState::Infiltrating);
            for (const AnthillSurface& hill : anthills) {
                const float dx_ent = tx - (hill.anchor_c + 0.5f);
                const float dz_ent = tz - (hill.anchor_r + 0.5f);
                const float dist_ent = std::hypot(dx_ent, dz_ent);
                const float dx_cap = tx - (hill.anchor_c + 2.5f);
                const float dz_cap = tz - (hill.anchor_r + 1.5f);
                const float dist_cap = std::hypot(dx_cap, dz_cap);

                if (is_entering && dist_ent < 1.60f) {
                    const auto pose = eval_anthill_burrow_pose(hill, tx, tz, kGroundAnchorZOffset, clip_u,
                        ant.action == ants::sim::AntUnit::kActionHatch);
                    render_wx = pose.wx;
                    render_wz = pose.wz;
                    hill_y = pose.hill_y;
                    burrow_depth = pose.burrow_depth;
                    support = &hill;
                    // Restore the negative local Z stripped from the root as the
                    // body pitches into the shaft. Combat has a longer pivot.
                    const float plunge = ant.action == ants::sim::AntUnit::kActionHatch
                        ? 1.0f - clip_u : 2.0f * std::min(clip_u, 1.0f - clip_u);
                    const float travel = render_type == ants::sim::AntType::Combat ? 0.53f : 0.389f;
                    const float offset = travel * ant_scale * smooth01(plunge / 0.53f);
                    render_wx -= std::sin(yaw) * offset;
                    render_wz -= std::cos(yaw) * offset;
                    ant_scale *= pose.scale_mul;
                    break;
                }
                if (is_infiltrating && dist_cap < 2.25f) {
                    // Authentic 1998 Thief Raid (`atcr501`, 3.51s) synced 1:1 to `Steal` clip & hinged bottlecap:
                    // Phase 1 (0.00..1.66s): lookout + two straining pry-yanks right outside the bottlecap rim
                    // Phase 2 (1.66..2.22s): cap pops open -> EXPLOSIVE FLY-BACK arc away from the hole (steala.wav)
                    // Phase 3 (2.22..2.38s): crouched landing recoil & coiled spring-up far back from hole
                    // Phase 4 (2.38..2.80s): FAST headfirst Superman torpedo dive straight down into dark pit (stealb.wav)
                    // Phase 5 (2.80..3.22s): completely underground rummaging inside enemy anthill
                    // Phase 6 (3.22..3.51s): snappy pop-out hop straight out of pit before cap slams shut (stealc.wav)
                    const float stand_wx = hill.cap_wx + 0.44f;
                    const float stand_wz = hill.cap_wz + 0.26f;
                    yaw = std::atan2(hill.cap_wx - stand_wx, hill.cap_wz - stand_wz);
                    const float back_x = -std::sin(yaw);
                    const float back_z = -std::cos(yaw);
                    // Dead-center of dark circular pit mouth (slightly SE of exact center to stay well clear of NW hinge).
                    const float pit_wx = hill.cap_wx + back_x * 0.08f;
                    const float pit_wz = hill.cap_wz + back_z * 0.08f;
                    const float flyback_wx = stand_wx + back_x * 0.86f;
                    const float flyback_wz = stand_wz + back_z * 0.86f;
                    const float stand_y = std::max(anthill_surface_y(hill, stand_wx, stand_wz), 0.12f) + 0.02f;
                    const float flyback_y = anthill_surface_y(hill, flyback_wx, flyback_wz);
                    const float hole_y = std::max(anthill_surface_y(hill, pit_wx, pit_wz), 0.16f);
                    const float t_sec = clip_u * 3.51f;

                    // Piecewise-linear pitch matching `Steal` root_eulers so we compensate `strip_root_xz`
                    // foot-pivot displacement and keep Thief's COM & head aimed dead-center into the dark pit!
                    auto sample_steal_pitch = [](float t) noexcept -> float {
                        static constexpr float kT[12] = {
                            1.44f, 1.66f, 1.78f, 1.94f, 2.08f, 2.22f,
                            2.38f, 2.50f, 2.62f, 2.72f, 2.80f, 3.22f
                        };
                        static constexpr float kRx[12] = {
                            +0.20f, -0.34f, -0.68f, -0.96f, -0.64f, -0.14f,
                            +0.34f, +1.48f, +2.38f, +2.86f, +3.02f, +3.02f
                        };
                        if (t <= kT[0]) return 0.0f;
                        for (int i = 0; i < 11; ++i) {
                            if (t <= kT[i + 1]) {
                                const float frac = (t - kT[i]) / std::max(1e-4f, kT[i + 1] - kT[i]);
                                return lerpf(kRx[i], kRx[i + 1], frac);
                            }
                        }
                        return 0.0f;
                    };

                    if (t_sec < 1.66f) {
                        // Subtle pull-back brace during Yank #1 (1.06..1.36s) and Straining Yank #2 (1.46..1.66s).
                        float pull_back = 0.0f;
                        if (t_sec >= 1.06f && t_sec < 1.36f) {
                            pull_back = 0.08f * std::sin(((t_sec - 1.06f) / 0.30f) * 3.14159265f);
                        } else if (t_sec >= 1.46f) {
                            pull_back = 0.14f * smooth01((t_sec - 1.46f) / 0.20f);
                        }
                        render_wx = stand_wx + back_x * pull_back;
                        render_wz = stand_wz + back_z * pull_back;
                        hill_y = std::max(anthill_surface_y(hill, render_wx, render_wz), 0.08f) + 0.02f;
                    } else if (t_sec < 2.22f) {
                        // Explosive fly-back off the snapping bottlecap! COM glides smoothly back while clip flips in air.
                        const float u = clamp01((t_sec - 1.66f) / 0.56f);
                        const float fly_t = 1.0f - (1.0f - u) * (1.0f - u);
                        const float com_wx = lerpf(stand_wx + back_x * 0.14f, flyback_wx, fly_t);
                        const float com_wz = lerpf(stand_wz + back_z * 0.14f, flyback_wz, fly_t);
                        const float com_comp = 0.43f * std::sin(sample_steal_pitch(t_sec)) * ant_scale;
                        render_wx = com_wx + back_x * com_comp;
                        render_wz = com_wz + back_z * com_comp;
                        const float slope_clear = 0.06f * std::sin(u * 3.14159265f);
                        hill_y = lerpf(stand_y, flyback_y, fly_t) + slope_clear;
                    } else if (t_sec < 2.38f) {
                        // Crisp crouched landing beat & spring-up coil before rocketing into the dive!
                        const float u = smooth01((t_sec - 2.22f) / 0.16f);
                        const float com_wx = lerpf(flyback_wx, flyback_wx - back_x * 0.10f, u);
                        const float com_wz = lerpf(flyback_wz, flyback_wz - back_z * 0.10f, u);
                        const float com_comp = 0.43f * std::sin(sample_steal_pitch(t_sec)) * ant_scale;
                        render_wx = com_wx + back_x * com_comp;
                        render_wz = com_wz + back_z * com_comp;
                        hill_y = anthill_surface_y(hill, com_wx, com_wz);
                    } else if (t_sec < 2.80f) {
                        // FAST headfirst Superman torpedo dive straight down into the open dark bottlecap pit!
                        // Keeps Thief near full size (no toy shrinking) while dropping deep into the opaque pit
                        // so head -> torso -> kicking legs vanish naturally into the dark opening just like 1998!
                        const float u = clamp01((t_sec - 2.38f) / 0.42f);
                        const float dive_t = smooth01(u / 0.78f);
                        const float com_wx = lerpf(flyback_wx - back_x * 0.10f, pit_wx, dive_t);
                        const float com_wz = lerpf(flyback_wz - back_z * 0.10f, pit_wz, dive_t);
                        burrow_depth = smooth01((t_sec - 2.56f) / 0.24f);
                        ant_scale *= lerpf(1.0f, 0.78f, burrow_depth * burrow_depth);
                        const float com_comp = 0.43f * std::sin(sample_steal_pitch(t_sec)) * ant_scale;
                        render_wx = com_wx + back_x * com_comp;
                        render_wz = com_wz + back_z * com_comp;
                        const float dive_arc = 0.12f * std::sin(clamp01(u / 0.60f) * 3.14159265f);
                        hill_y = lerpf(flyback_y, hole_y, dive_t) + dive_arc - 1.18f * burrow_depth;
                    } else if (t_sec < 3.22f) {
                        render_wx = pit_wx;
                        render_wz = pit_wz;
                        burrow_depth = 1.0f;
                        ant_scale *= 0.78f;
                        hill_y = hole_y - 1.18f;
                    } else {
                        // Snappy pop-out hop straight up out of dark pit right before bottlecap slams shut!
                        const float u = smooth01((t_sec - 3.22f) / 0.29f);
                        render_wx = lerpf(pit_wx, stand_wx, u);
                        render_wz = lerpf(pit_wz, stand_wz, u);
                        burrow_depth = 1.0f - smooth01((t_sec - 3.22f) / 0.14f);
                        ant_scale *= lerpf(1.0f, 0.78f, burrow_depth * burrow_depth);
                        hill_y = lerpf(hole_y, stand_y, u) - 0.96f * burrow_depth;
                    }
                    break;
                }
                // 360-degree smooth volcano climb/descent for own-team ants approaching or leaving the entrance crater!
                if ((ant.player_id & 3u) == hill.team_id && dist_ent < 1.40f) {
                    const auto arrival = eval_anthill_burrow_pose(hill, tx, tz, kGroundAnchorZOffset, 0.0f, false);
                    render_wx = arrival.wx;
                    render_wz = arrival.wz;
                    support = &hill;
                    hill_y = std::max(hill_y, arrival.hill_y);
                    break;
                }
                // Any other ant (including raiding Thief walking up to/away from the bottlecap) rides on the mound surface!
                const float dome_y = anthill_surface_y(hill, render_wx, render_wz);
                if (dome_y > hill_y) hill_y = dome_y;
            }
        }

        // Completely underground inside the anthill nest / healing chamber: skip drawing so nothing pokes through walls!
        if (burrow_depth > 0.94f) {
            continue;
        }

        if (hyper_terrain != nullptr && hyper_terrain->hyperrealism_active() && (in_water_pose || submerged)) {
            water_y_offset += kHyperWaterY;
        }
        const float ground_y = (hyper_terrain != nullptr && !in_water_pose && !submerged)
            ? hyper_terrain->sample_hyper_height(support ? support->origin_x : render_wx,
                                                 support ? support->origin_z : render_wz)
            : 0.0f;
        const float effective_ground_y = (flight_in_air && !in_water_pose && !submerged)
            ? flight_y
            : ground_y;
        const float y_base = -model.bbox_min()[1] * ant_scale +
                             ((in_water_pose || submerged) ? water_y_offset : (hill_y + effective_ground_y)) +
                             morph_y_lift;

        // Smooth natural terrain slope alignment (full-body pitch & roll in kPbrInstancedVs / kShadowInstancedVs),
        // or dramatic head-over-heels tumbling rotation during sheer cliff falls.
        float target_slope_pitch = 0.0f;
        float target_slope_roll = 0.0f;
        const bool apply_slope_tilt =
            (hyper_terrain != nullptr && hyper_terrain->has_sim_elevation() &&
             !flight_in_air && !is_land_death && !in_water_pose && !submerged &&
             burrow_depth < 0.05f && hill_y < 0.02f);
        if (apply_slope_tilt) {
            float dh_dx = 0.0f;
            float dh_dz = 0.0f;
            hyper_terrain->sample_slope_gradient(render_wx, render_wz, dh_dx, dh_dz);
            const float sy = std::sin(yaw);
            const float cy = std::cos(yaw);
            const float slope_fwd = dh_dx * sy + dh_dz * cy;
            const float slope_right = dh_dx * cy - dh_dz * sy;
            target_slope_pitch = std::clamp(std::atan(slope_fwd), -0.42f, 0.42f);
            target_slope_roll = std::clamp(std::atan(slope_right), -0.42f, 0.42f);
        }
        const float slope_alpha = (slope_dt > 1e-5f) ? (1.0f - std::exp(-slope_dt / 0.10f)) : 1.0f;
        wt.smooth_slope_pitch += (target_slope_pitch - wt.smooth_slope_pitch) * slope_alpha;
        wt.smooth_slope_roll += (target_slope_roll - wt.smooth_slope_roll) * slope_alpha;
        bool use_body_tilt = apply_slope_tilt &&
            (std::fabs(wt.smooth_slope_pitch) > 0.008f || std::fabs(wt.smooth_slope_roll) > 0.008f);
        float body_tilt_pitch = wt.smooth_slope_pitch;
        float body_tilt_roll = wt.smooth_slope_roll;
        if (flight_in_air && flight_cliff_fall) {
            // Issue #369: every term below returns to exactly 0 (or a full 2*pi turn) at touchdown (u = 1) so the ant
            // lands cleanly upright with no pop. Ramp-sized drops get a gentle back-lean + shoulder roll; only a sheer
            // cliff (>= kFlipDropTiles) earns the head-over-heels somersault.
            constexpr float kFallPi = 3.14159265f;
            const float spin_dir = ((ant.id & 1u) != 0u) ? 1.0f : -1.0f;
            const float su = std::sin(kFallPi * flight_u);
            if (flight_flip) {
                const float ease = smooth01(flight_u);
                yaw += spin_dir * 1.2f * su;
                body_tilt_pitch = -2.0f * kFallPi * ease;
                body_tilt_roll = 0.45f * spin_dir * su * std::sin(4.0f * kFallPi * flight_u);
            } else {
                const float tl = smooth01((flight_drop_eff - 0.25f) / 1.5f);
                yaw += spin_dir * (0.20f + 0.35f * tl) * su;
                body_tilt_pitch = -(0.28f + 0.42f * tl) * su;
                body_tilt_roll = (0.10f + 0.22f * tl) * spin_dir * su * std::sin(2.0f * kFallPi * flight_u);
            }
            use_body_tilt = true;
        }

        // Ctrl+1..4 emotes (Issue #422): procedural yaw / hop / lean / squash on top of the idle pose. The sim ends an emote the tick the ant stops being idle,
        // so nothing here can delay an order; the render clock is restarted whenever the kind changes or the sim restarts the emote.
        float emote_hop = 0.0f;
        float emote_scale_mul = 1.0f;
        const bool emote_ok = ant.emote_kind != 0 && !flight_in_air && !is_land_death && !is_burn_overlay && !recovering && !is_diving && !is_exiting && !ant.is_powering_up();
        if (emote_ok) {
            const float sim_age = static_cast<float>(ant.emote_elapsed_ticks) * 0.05f;
            if (wt.emote_kind != ant.emote_kind || time_sec - wt.emote_start < sim_age - 0.12f || time_sec - wt.emote_start > sim_age + 0.25f) {
                wt.emote_kind = ant.emote_kind;
                wt.emote_start = time_sec - sim_age;
            }
            const EmotePose ep = eval_emote_pose(static_cast<ants::sim::EmoteKind>(ant.emote_kind), ant.type, time_sec - wt.emote_start);
            yaw += ep.yaw;
            body_tilt_pitch += ep.pitch;
            body_tilt_roll += ep.roll;
            use_body_tilt = true;
            emote_hop = ep.hop * ant_scale;
            emote_scale_mul = ep.scale_mul;
            if (ep.clip_key != nullptr && !in_water_pose && !submerged && !ant.is_holding) {
                if (const BakedClip* eclip = model.find_clip(ep.clip_key); eclip != nullptr && eclip->frame_count > 1u) {
                    const float su = std::clamp(ep.clip_u, 0.0f, 1.0f);
                    pose_row = static_cast<float>(eclip->start_row) + su * static_cast<float>(eclip->frame_count - 1u);
                    clip_max_row = static_cast<float>(eclip->start_row + eclip->frame_count - 1u);
                }
            }
        } else {
            wt.emote_kind = 0;
        }

        const float wake_phase = std::fmod(static_cast<float>(ant.id) * 0.37f, 1.0f);
        InstanceData3D inst{};
        inst.x = render_wx;
        inst.y = y_base + emote_hop;
        inst.z = render_wz;
        // Undo model pivot compensation. Keep the tactical anchor at the feet, midair flight arc, or water surface.
        wt.anchor = (in_water_pose || submerged) ? Anchor{water_cx, 0.0f, water_cz}
            : Anchor{inst.x, hill_y + effective_ground_y + morph_y_lift, inst.z - z_anchor_offset};
        inst.yaw = yaw;
        inst.pose_row = pose_row;
        inst.clip_max_row = clip_max_row;
        inst.scale = ant_scale * emote_scale_mul;
        inst.team_id = static_cast<float>(ant.player_id & 3u);
        inst.allow_underwater = (in_water_pose || submerged) ? 1.0f : 0.0f;
        // Issue #369: the S/SE/SW head tilt (#298) must survive slope tilt. Level ants carry it in `extra`; slope ants
        // already spend `extra` on body pitch and `phase` on roll, so their head pitch rides in the fraction of the
        // tilt flag (2.0 + pitch, pitch in [0, 0.5] rad) which the shaders decode. This keeps the head seated on the
        // neck and removes the pop that happened when the ant crossed the slope threshold.
        const float head_pitch_out = (!is_land_death && !submerged && burrow_depth < 0.05f && !flailing && !recovering)
            ? std::clamp(wt.smooth_head_pitch, 0.0f, 0.5f) : 0.0f;
        if (use_body_tilt) {
            inst.extra = body_tilt_pitch;
            inst.flags = 2.0f + head_pitch_out;  // > 1.5 activates full-body pitch/roll while >= 0.5 preserves fog_exempt
            inst.phase = body_tilt_roll;
        } else {
            inst.extra = head_pitch_out;
            inst.flags = 1.0f;  // fog_exempt: ant already strictly gated by health::ant_drawn
            inst.phase = analytical_blink;  // [0..1] analytical local +X eyelid blink closure in vertex shader
        }
        buckets_[cls_idx].push_back(inst);

        // Hash rendered 3D pose for shadow synchronization: idle settled ants omit pose_row so subtle
        // idle breathing never busts the shadow cache, while moving/turning/acting ants lock 1:1.
        const bool ant_is_static_idle =
            (ant.state == S::Idle || ant.state == S::GuardIdle) && ant.emote_kind == 0 &&
            !walk_grace && !ant.is_powering_up() && !is_burn_overlay &&
            !is_land_death && !ft.active && !recovering && !submerged && pos_settled && yaw_settled;
        const uint64_t qx = static_cast<uint64_t>(static_cast<int32_t>(std::floor(render_wx * 64.0f)));
        const uint64_t qy = static_cast<uint64_t>(static_cast<int32_t>(std::floor(y_base * 64.0f)));
        const uint64_t qz = static_cast<uint64_t>(static_cast<int32_t>(std::floor(render_wz * 64.0f)));
        const uint64_t qyaw = static_cast<uint64_t>(static_cast<int32_t>(std::floor(yaw * 32.0f)));
        const uint64_t qscale = static_cast<uint64_t>(static_cast<int32_t>(std::floor(ant_scale * 32.0f)));
        const uint64_t qpose = ant_is_static_idle
            ? uint64_t{0}
            : static_cast<uint64_t>(static_cast<int32_t>(std::floor(pose_row * 4.0f)));
        const uint64_t qtilt = use_body_tilt
            ? ((static_cast<uint64_t>(static_cast<int32_t>(std::floor(body_tilt_pitch * 32.0f))) * UINT64_C(0x9E3779B97F4A7C15)) ^
               (static_cast<uint64_t>(static_cast<int32_t>(std::floor(body_tilt_roll * 32.0f))) * UINT64_C(0xBF58476D1CE4E5B9)))
            : uint64_t{0};
        const uint64_t qst = static_cast<uint64_t>(static_cast<uint8_t>(ant.state));
        shadow_pose_hash_ ^= (static_cast<uint64_t>(ant.id) * UINT64_C(0x517CC1B727220A95)) ^
                             (qx * UINT64_C(0x9E3779B97F4A7C15)) ^ (qy * UINT64_C(0xD6E8FEB86659FD93)) ^
                             (qz * UINT64_C(0xBF58476D1CE4E5B9)) ^ (qyaw * UINT64_C(0x94D049BB133111EB)) ^
                             (qpose * UINT64_C(0x2545F4914F6CDD1D)) ^ (qscale * UINT64_C(0xA0761D6478BD642F)) ^
                             qtilt ^ (qst << 48u);
        shadow_pose_hash_ *= UINT64_C(1099511628211);

        if (water_wake && ripples_out.size() < 32u) {
            const float strength = (ant.state == S::Drowning) ? 1.05f : (0.88f + 0.22f * idle_peek);
            ripples_out.push_back(WaterRipple{water_cx, water_cz, wake_phase, strength});
        }

        // Hide lunchbox smoothly before the ant pitches head-first into the dark crater throat
        // or once the fallen ant begins morphing into the 3D Ant Skeleton (u >= 0.30).
        const bool hide_death_lunchbox = is_land_death && death_u >= 0.30f;
        if (ant.is_holding && !submerged && !is_diving && !is_exiting && !is_burn_overlay &&
            !hide_death_lunchbox && burrow_depth < 0.18f) {
            const float box_fade = 1.0f - smooth01(burrow_depth / 0.18f);
            const bool is_carry_walk = (std::strcmp(clip_key, "carrywalk") == 0);
            emit_carried_lunchbox(
                ant.id, ant.type, cls_idx, cls_lod,
                render_wx, y_base, render_wz, hill_y + effective_ground_y,
                yaw, ant_scale, pose_row, clip_max_row, clip_u,
                is_carry_walk, use_body_tilt, body_tilt_pitch, body_tilt_roll, box_fade);
        }
    }

    // Presentation-only unhurried lingering 3D land deaths (Stage 1 body lay-down 0.00..1.32 s +
    // Stage 2 body-matched PBR skeleton resting on ground 1.10..2.30 s and sinking cleanly 2.30..3.15 s).
    static constexpr const char* kDeathClipKeys[4] = {"death1", "death2", "death3", "death4"};
    for (const auto& kv : linger_deaths_) {
        const LingerDeath& ld = kv.second;
        if (ld.tx < min_tx - kCullMargin || ld.tx > max_tx + kCullMargin ||
            ld.tz < min_tz - kCullMargin || ld.tz > max_tz + kCullMargin) {
            continue;
        }
        const size_t cls_idx = static_cast<size_t>(ld.type) < kAntClassCount
            ? static_cast<size_t>(ld.type) : 0u;
        const uint32_t cls_lod =
            (active_lod_ == 1u && models_[cls_idx][1u].valid() &&
             models_[cls_idx][1u].opaque_index_count() < models_[cls_idx][0u].opaque_index_count())
                ? 1u : 0u;
        const float fog_flag = (ld.last_sim_epoch == collect_epoch_ || !scene.fog_enabled) ? 1.0f : 0.0f;
        const float ld_wz = ld.tz + kGroundAnchorZOffset;
        const float base_scale = kAntScale * kAntClassScaleMul[cls_idx];

        // Stage 1: Full Death1..Death4 lay-down over 1.05 s, shrinking smoothly across 1.05..1.32 s.
        if (ld.elapsed < kLingerBodyFadeEndSec) {
            const GlModelAsset& model = models_[cls_idx][cls_lod];
            const float shrink = (ld.elapsed > kLingerLaydownSec)
                ? (1.0f - smooth01((ld.elapsed - kLingerLaydownSec) / (kLingerBodyFadeEndSec - kLingerLaydownSec)))
                : 1.0f;
            if (model.valid() && shrink > 0.01f) {
                const BakedClip* clip = model.find_clip(kDeathClipKeys[ld.variant & 3u]);
                if (clip == nullptr) clip = model.find_clip("blownup");
                if (clip == nullptr) clip = model.find_clip("idle");
                // Fit the impact into the lay-down stage without shifting the skeleton or sink timing.
                const BakedClip* splat = ld.splat_age >= 0.0f ? model.find_clip("splat") : nullptr;
                const float delay = splat ? kSplatSec - ld.splat_age : 0.0f;
                float clip_u = clamp01((ld.elapsed - delay) / (kLingerLaydownSec - delay));
                if (ld.elapsed < delay) {
                    clip = splat;
                    clip_u = (ld.elapsed + ld.splat_age) / kSplatSec;
                }
                float pose_row = 0.0f;
                float clip_max_row = 0.0f;
                if (clip != nullptr && clip->frame_count > 1u) {
                    pose_row = static_cast<float>(clip->start_row) +
                               clip_u * static_cast<float>(clip->frame_count - 1u);
                    clip_max_row = static_cast<float>(clip->start_row + clip->frame_count - 1u);
                }
                const float ant_scale = base_scale * shrink;
                const float y_base = -model.bbox_min()[1] * ant_scale + ld.hill_y + ld.ground_y;
                InstanceData3D inst{};
                inst.x = ld.tx;
                inst.y = y_base;
                inst.z = ld_wz;
                inst.yaw = ld.yaw;
                inst.pose_row = pose_row;
                inst.clip_max_row = clip_max_row;
                inst.scale = ant_scale;
                inst.extra = 0.0f;
                inst.team_id = static_cast<float>(ld.player_id & 3u);
                inst.allow_underwater = 0.0f;
                inst.flags = fog_flag;
                inst.phase = 0.0f;
                buckets_[cls_idx].push_back(inst);

                const uint64_t qx = static_cast<uint64_t>(static_cast<int32_t>(std::floor(inst.x * 64.0f)));
                const uint64_t qy = static_cast<uint64_t>(static_cast<int32_t>(std::floor(inst.y * 64.0f)));
                const uint64_t qz = static_cast<uint64_t>(static_cast<int32_t>(std::floor(inst.z * 64.0f)));
                const uint64_t qyaw = static_cast<uint64_t>(static_cast<int32_t>(std::floor(inst.yaw * 32.0f)));
                const uint64_t qscale = static_cast<uint64_t>(static_cast<int32_t>(std::floor(inst.scale * 32.0f)));
                const uint64_t qpose = static_cast<uint64_t>(static_cast<int32_t>(std::floor(inst.pose_row * 4.0f)));
                shadow_pose_hash_ ^= (static_cast<uint64_t>(ld.id) * UINT64_C(0x517CC1B727220A95)) ^
                                     (qx * UINT64_C(0x9E3779B97F4A7C15)) ^ (qy * UINT64_C(0xD6E8FEB86659FD93)) ^
                                     (qz * UINT64_C(0xBF58476D1CE4E5B9)) ^ (qyaw * UINT64_C(0x94D049BB133111EB)) ^
                                     (qpose * UINT64_C(0x2545F4914F6CDD1D)) ^ (qscale * UINT64_C(0xA0761D6478BD642F)) ^
                                     UINT64_C(0xDEAD000100000001);
                shadow_pose_hash_ *= UINT64_C(1099511628211);

                if (ld.is_holding && ld.elapsed < kLingerLunchboxHideSec) {
                    emit_carried_lunchbox(
                        ld.id, ld.type, cls_idx, cls_lod,
                        ld.tx, y_base, ld_wz, ld.hill_y + ld.ground_y,
                        ld.yaw, ant_scale, pose_row, clip_max_row, clip_u,
                        false, false, 0.0f, 0.0f, 1.0f);
                }
            }
        }

        // Stage 2: Body-matched 3D PBR Ant Skeleton materializes (1.10..1.32 s), rests clearly
        // on elevated or flat dirt (1.32..2.30 s), then sinks straight into the dirt (2.30..3.15 s).
        if (ld.elapsed >= kLingerSkelStartSec && ld.elapsed < kLingerSkelEndSec) {
            const bool is_combat_skel = (ld.type == ants::sim::AntType::Combat);
            const GlModelAsset& sk_model = is_combat_skel ? combat_skeleton_model_ : ant_skeleton_model_;
            if (sk_model.valid()) {
                const BakedClip* sclip = sk_model.find_clip(kDeathClipKeys[ld.variant & 3u]);
                // Piecewise-linear mapping aligned 1:1 with death_skull_3d.cpp baked phases:
                // [0.00..0.14] materialize, [0.14..0.44] full resting hold, [0.44..1.00] straight-down sink.
                float skel_s = 0.0f;
                if (ld.elapsed < kLingerSkelRiseEndSec) {
                    skel_s = ((ld.elapsed - kLingerSkelStartSec) /
                              (kLingerSkelRiseEndSec - kLingerSkelStartSec)) * 0.14f;
                } else if (ld.elapsed < kLingerSkelHoldEndSec) {
                    skel_s = 0.14f + ((ld.elapsed - kLingerSkelRiseEndSec) /
                                      (kLingerSkelHoldEndSec - kLingerSkelRiseEndSec)) * 0.30f;
                } else {
                    skel_s = 0.44f + ((ld.elapsed - kLingerSkelHoldEndSec) /
                                      (kLingerSkelEndSec - kLingerSkelHoldEndSec)) * 0.56f;
                }
                skel_s = clamp01(skel_s);
                float s_pose_row = 0.0f;
                float s_max_row = 0.0f;
                if (sclip != nullptr && sclip->frame_count > 1u) {
                    s_pose_row = static_cast<float>(sclip->start_row) +
                                 skel_s * static_cast<float>(sclip->frame_count - 1u);
                    s_max_row = static_cast<float>(sclip->start_row + sclip->frame_count - 1u);
                }
                InstanceData3D sk{};
                sk.x = ld.tx;
                sk.y = ld.hill_y + ld.ground_y;
                sk.z = ld_wz;
                sk.yaw = ld.yaw;
                sk.pose_row = s_pose_row;
                sk.clip_max_row = s_max_row;
                sk.scale = base_scale;
                sk.extra = 0.0f;
                sk.team_id = 0.0f;
                sk.allow_underwater = 0.0f;
                sk.flags = fog_flag;
                sk.phase = std::fmod(static_cast<float>(ld.id) * 0.37f, 1.0f);
                if (is_combat_skel) {
                    combat_skeleton_bucket_.push_back(sk);
                } else {
                    ant_skeleton_bucket_.push_back(sk);
                }
                const uint64_t sqx = static_cast<uint64_t>(static_cast<int32_t>(std::floor(sk.x * 64.0f)));
                const uint64_t sqy = static_cast<uint64_t>(static_cast<int32_t>(std::floor(sk.y * 64.0f)));
                const uint64_t sqz = static_cast<uint64_t>(static_cast<int32_t>(std::floor(sk.z * 64.0f)));
                const uint64_t sqyaw = static_cast<uint64_t>(static_cast<int32_t>(std::floor(sk.yaw * 32.0f)));
                const uint64_t sqp = static_cast<uint64_t>(static_cast<int32_t>(std::floor(sk.pose_row * 4.0f)));
                shadow_pose_hash_ ^= (static_cast<uint64_t>(ld.id) * UINT64_C(0x517CC1B727220A95)) ^
                                     (sqx * UINT64_C(0x9E3779B97F4A7C15)) ^ (sqy * UINT64_C(0xD6E8FEB86659FD93)) ^
                                     (sqz * UINT64_C(0xBF58476D1CE4E5B9)) ^ (sqyaw * UINT64_C(0x94D049BB133111EB)) ^
                                     (sqp * UINT64_C(0x2545F4914F6CDD1D)) ^ UINT64_C(0xCAFEBABE00000002);
                shadow_pose_hash_ *= UINT64_C(1099511628211);
            }
        }
    }

    // Ambient tiny realistic 6-legged backyard ant bugs scurrying in/out of each visible anthill crater
    // with exact surface-tangent pitch/roll matching the dirt slope (1 single instanced draw call total!).
    if (!anthills.empty() && ambient_bug_model_.valid()) {
        const BakedClip* walk_clip = ambient_bug_model_.find_clip("walk");
        const float walk_start = walk_clip ? static_cast<float>(walk_clip->start_row) : 0.0f;
        const float walk_span = (walk_clip && walk_clip->frame_count > 1u)
            ? static_cast<float>(walk_clip->frame_count - 1u) : 0.0f;
        const float walk_max = walk_start + walk_span;

        for (const AnthillSurface& hill : anthills) {
            if (hill.origin_x < min_tx - kCullMargin || hill.origin_x > max_tx + kCullMargin ||
                hill.origin_z < min_tz - kCullMargin || hill.origin_z > max_tz + kCullMargin) {
                continue;
            }
            for (int bi = 0; bi < kAmbientBugsPerHill; ++bi) {
                const AmbientBugPose pose = eval_ambient_bug_pose(hill, bi, time_sec);
                if (!pose.visible) {
                    continue;
                }
                InstanceData3D inst{};
                inst.x = pose.x;
                inst.y = pose.y;
                inst.z = pose.z;
                inst.yaw = pose.yaw;
                inst.pose_row = walk_start + pose.stride_phase * walk_span;
                inst.clip_max_row = walk_max;
                inst.scale = pose.scale;
                inst.extra = pose.pitch;
                inst.team_id = static_cast<float>(hill.team_id & 3u);
                inst.allow_underwater = 0.0f;
                inst.flags = kInstanceFlagTiltFogGated;  // enables shader pitch/roll while strictly respecting fog
                inst.phase = pose.roll;
                ambient_bug_bucket_.push_back(inst);
            }
        }
    }

    // Prune stale flight/walk/morph tracks periodically so long matches never grow maps unboundedly.
    if ((collect_epoch_ & 63u) == 0u) {
        if (flights_.size() > 64u) {
            for (auto it = flights_.begin(); it != flights_.end(); ) {
                if (collect_epoch_ - it->second.last_seen > 60u) {
                    last_normal_type_.erase(it->first);
                    it = flights_.erase(it);
                } else {
                    ++it;
                }
            }
        }
        if (walks_.size() > 64u) {
            for (auto it = walks_.begin(); it != walks_.end(); ) {
                if (collect_epoch_ - it->second.last_seen > 60u) {
                    it = walks_.erase(it);
                } else {
                    ++it;
                }
            }
        }
    }

    auto in_main_view = [&](const InstanceData3D& inst) noexcept -> bool {
        if (!tight_main_cull) return true;
        return inst.x >= min_tx - 2.2f && inst.x <= max_tx + 2.2f &&
               inst.z >= min_tz - 1.8f && inst.z <= max_tz + 3.2f;
    };
    auto append_group = [&](const std::vector<InstanceData3D>& vec,
                            const GlModelAsset* main_asset,
                            const GlModelAsset* shadow_asset,
                            bool is_ambient_bug) {
        if (vec.empty() || main_asset == nullptr) return;
        const uint32_t base = static_cast<uint32_t>(flat_instances_.size());
        const uint32_t count = static_cast<uint32_t>(vec.size());
        uint32_t main_count = 0u;
        if (tight_main_cull) {
            for (const InstanceData3D& inst : vec) {
                if (in_main_view(inst)) {
                    flat_instances_.push_back(inst);
                    ++main_count;
                }
            }
            for (const InstanceData3D& inst : vec) {
                if (!in_main_view(inst)) {
                    flat_instances_.push_back(inst);
                }
            }
        } else {
            flat_instances_.insert(flat_instances_.end(), vec.begin(), vec.end());
            main_count = count;
        }
        draw_groups_.push_back(DrawGroup{main_asset, shadow_asset, base, count, main_count, is_ambient_bug});
    };

    for (size_t cls = 0; cls < kAntClassCount; ++cls) {
        if (!buckets_[cls].empty()) {
            const uint32_t cls_lod =
                (active_lod_ == 1u && models_[cls][1u].valid() &&
                 models_[cls][1u].opaque_index_count() < models_[cls][0u].opaque_index_count())
                    ? 1u : 0u;
            const GlModelAsset* main_asset = &models_[cls][cls_lod];
#if defined(__EMSCRIPTEN__)
            const GlModelAsset* shadow_asset =
                (quality >= 2 || !models_[cls][1u].valid() ||
                 models_[cls][1u].opaque_index_count() >= models_[cls][0u].opaque_index_count())
                    ? main_asset : &models_[cls][1u];
#else
            const GlModelAsset* shadow_asset = main_asset;
#endif
            append_group(buckets_[cls], main_asset, shadow_asset, false);
        }
    }
    if (!ambient_bug_bucket_.empty() && ambient_bug_model_.valid()) {
        append_group(ambient_bug_bucket_, &ambient_bug_model_, &ambient_bug_model_, true);
    }
    if (!ant_skeleton_bucket_.empty() && ant_skeleton_model_.valid()) {
        append_group(ant_skeleton_bucket_, &ant_skeleton_model_, &ant_skeleton_model_, false);
    }
    if (!combat_skeleton_bucket_.empty() && combat_skeleton_model_.valid()) {
        append_group(combat_skeleton_bucket_, &combat_skeleton_model_, &combat_skeleton_model_, false);
    }
}
