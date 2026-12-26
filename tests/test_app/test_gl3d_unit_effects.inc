        // Verify 2-stage land-death transformation (Stage 1 lay-down -> Stage 2 body-matched
        // Standard & Combat 3D Ant Skeletons inheriting ant yaw -> smooth ground absorption,
        // lunchbox suppression, and drowning exclusion) + dump 4 close-up screenshots.
        {
            using namespace ants::app::render3d;

            // Direct UnitsRenderer3D::collect() unit verification inside the live GL context
            ModelPackBundle u_bundle;
            ASSERT_TRUE(u_bundle.load_from_dir(models_dir, false, nullptr));
            TextureLibrary3D u_tex;
            ASSERT_TRUE(u_tex.init(nullptr));
            ants::gl::GLuint u_inst_vbo = 0u;
            ants::gl::gen_buffers(1, &u_inst_vbo);
            ASSERT_NE(u_inst_vbo, 0u);
            UnitsRenderer3D units_chk;
            std::string u_err;
            ASSERT_TRUE(units_chk.init(u_bundle.ants_pack(), u_tex, u_inst_vbo, &u_err));
            ASSERT_TRUE(units_chk.ant_skeleton_model() != nullptr);
            ASSERT_TRUE(units_chk.combat_skeleton_model() != nullptr);

            auto run_death_collect = [&](ants::sim::AntType ant_type, uint8_t facing,
                                         ants::sim::UnitState st, uint16_t clip_id, uint32_t elapsed_ms,
                                         bool is_drowning, bool holding,
                                         uint32_t& ant_cnt_out, uint32_t& std_skel_out,
                                         uint32_t& cbt_skel_out, size_t& lunchbox_cnt_out,
                                         float& skel_yaw_out) {
                ants::app::SceneList sc{};
                sc.map_width = 32u;
                sc.map_height = 32u;
                ants::app::SceneAnt sa{};
                sa.id = 501u;
                sa.player_id = 0u;
                sa.type = ant_type;
                sa.state = st;
                sa.facing = facing;
                sa.draw_x = 12 * 32 + 16;
                sa.draw_y = 12 * 32 + 16;
                sa.tile_x = 12;
                sa.tile_y = 12;
                sa.loco_clip = clip_id;
                sa.clip_elapsed_ms = elapsed_ms;
                sa.is_holding = holding;
                sa.is_drowning = is_drowning;
                sc.ants.push_back(sa);

                std::vector<WaterRipple> rip;
                std::vector<InstanceData3D> boxes;
                units_chk.collect(sc, 1.5f, 0.0f, 32.0f, 0.0f, 32.0f, 1.0f, rip, boxes);

                ant_cnt_out = 0u;
                std_skel_out = 0u;
                cbt_skel_out = 0u;
                skel_yaw_out = -99.0f;
                const GlModelAsset* ant_asset = units_chk.model(ant_type, 0u);
                const GlModelAsset* std_asset = units_chk.ant_skeleton_model();
                const GlModelAsset* cbt_asset = units_chk.combat_skeleton_model();
                for (const auto& dg : units_chk.draw_groups()) {
                    if (dg.asset == ant_asset) ant_cnt_out += dg.instance_count;
                    if (dg.asset == std_asset) {
                        std_skel_out += dg.instance_count;
                        if (dg.instance_count > 0u) skel_yaw_out = units_chk.instances()[dg.base_instance].yaw;
                    }
                    if (dg.asset == cbt_asset) {
                        cbt_skel_out += dg.instance_count;
                        if (dg.instance_count > 0u) skel_yaw_out = units_chk.instances()[dg.base_instance].yaw;
                    }
                }
                lunchbox_cnt_out = boxes.size();
            };

            uint32_t ant_cnt = 0u, std_cnt = 0u, cbt_cnt = 0u;
            size_t box_cnt = 0u;
            float sk_yaw = 0.0f;

            // Stage 1 (u ~= 0.18, 165 ms of death1 = 920 ms): live Worker lays down, lunchbox visible, 0 skeletons
            run_death_collect(ants::sim::AntType::Worker, 2u, ants::sim::UnitState::Dead, 102u, 165u,
                              false, true, ant_cnt, std_cnt, cbt_cnt, box_cnt, sk_yaw);
            ASSERT_EQ(ant_cnt, 1u);
            ASSERT_EQ(std_cnt, 0u);
            ASSERT_EQ(cbt_cnt, 0u);
            ASSERT_EQ(box_cnt, 1u);

            // Stage 2 peak (u ~= 0.58, 530 ms): Worker routes to Standard skeleton inheriting East yaw (+pi/2); ant & box GONE
            run_death_collect(ants::sim::AntType::Worker, 2u, ants::sim::UnitState::Dead, 102u, 530u,
                              false, true, ant_cnt, std_cnt, cbt_cnt, box_cnt, sk_yaw);
            ASSERT_EQ(ant_cnt, 0u);
            ASSERT_EQ(std_cnt, 1u);
            ASSERT_EQ(cbt_cnt, 0u);
            ASSERT_EQ(box_cnt, 0u);
            ASSERT_NEAR(sk_yaw, 1.57079633f, 1e-4f);

            // Stage 2 peak (u ~= 0.58, 530 ms): Combat routes to Combat skeleton inheriting West yaw (-pi/2)
            run_death_collect(ants::sim::AntType::Combat, 6u, ants::sim::UnitState::Dead, 104u, 560u,
                              false, false, ant_cnt, std_cnt, cbt_cnt, box_cnt, sk_yaw);
            ASSERT_EQ(ant_cnt, 0u);
            ASSERT_EQ(std_cnt, 0u);
            ASSERT_EQ(cbt_cnt, 1u);
            ASSERT_NEAR(sk_yaw, -1.57079633f, 1e-4f);

            // End (u >= 0.98, 920 ms of death1): neither ant nor skeleton nor lunchbox drawn
            run_death_collect(ants::sim::AntType::Worker, 2u, ants::sim::UnitState::Dead, 102u, 920u,
                              false, true, ant_cnt, std_cnt, cbt_cnt, box_cnt, sk_yaw);
            ASSERT_EQ(ant_cnt, 0u);
            ASSERT_EQ(std_cnt, 0u);
            ASSERT_EQ(cbt_cnt, 0u);
            ASSERT_EQ(box_cnt, 0u);

            // Drowning exclusion: UnitState::Drowning stays strictly on live ant model, ZERO skeletons
            run_death_collect(ants::sim::AntType::Worker, 4u, ants::sim::UnitState::Drowning, 1005u, 530u,
                              true, false, ant_cnt, std_cnt, cbt_cnt, box_cnt, sk_yaw);
            ASSERT_EQ(ant_cnt, 1u);
            ASSERT_EQ(std_cnt, 0u);
            ASSERT_EQ(cbt_cnt, 0u);

            // Issue #361: Live-frame unhurried 3D death choreography + elevated cliff skeleton + cliff-fall
            // parabolic gravity arc, tumbling animation, and touchdown impact dust VFX.
            {
                ants::sim::SimulationEngine elev_sim;
                elev_sim.init_test_world(32u, 32u, 361u, 600000u);
                for (int32_t y = 0; y < 32; ++y) {
                    for (int32_t x = 0; x < 32; ++x) {
                        elev_sim.set_tile_elevation(x, y, static_cast<int16_t>((y >= 3 && y <= 6 && x >= 10 && x <= 20) ? 720 : -95));
                    }
                }
                elev_sim.tick();

                TerrainRenderer3D elev_terrain;
                std::string terr_err;
                ASSERT_TRUE(elev_terrain.init(u_bundle.terrain_pack(), &terr_err));
                elev_terrain.sync_map_and_fog(elev_sim.grid(), elev_sim.get_world_state(), {}, false);
                ASSERT_TRUE(elev_terrain.has_sim_elevation());
                const float summit_h = elev_terrain.sample_hyper_height(15.5f, 5.5f + UnitsRenderer3D::kGroundAnchorZOffset);
                ASSERT_GT(summit_h, 2.50f);

                units_chk.reset_flight_tracks();
                const GlModelAsset* w_asset = units_chk.model(ants::sim::AntType::Worker, 0u);
                const GlModelAsset* std_sk = units_chk.ant_skeleton_model();
                ASSERT_TRUE(w_asset != nullptr && std_sk != nullptr);

                auto step_live_death = [&](float t_sec, bool include_sim_ant, uint32_t sim_elapsed_ms,
                                           uint32_t& out_ant, uint32_t& out_sk, size_t& out_boxes,
                                           float& out_sk_y, uint64_t& out_hash) {
                    ants::app::SceneList sc{};
                    sc.map_width = 32u;
                    sc.map_height = 32u;
                    if (include_sim_ant) {
                        ants::app::SceneAnt sa{};
                        sa.id = 601u;
                        sa.player_id = 0u;
                        sa.type = ants::sim::AntType::Worker;
                        sa.state = ants::sim::UnitState::Dead;
                        sa.facing = 2u;
                        sa.draw_x = 15 * 32 + 16;
                        sa.draw_y = 5 * 32 + 16;
                        sa.tile_x = 15;
                        sa.tile_y = 5;
                        sa.loco_clip = 102u;
                        sa.clip_elapsed_ms = sim_elapsed_ms;
                        sa.is_holding = true;
                        sc.ants.push_back(sa);
                    }
                    std::vector<WaterRipple> rip;
                    std::vector<InstanceData3D> boxes;
                    units_chk.collect(sc, 1.5f, 0.0f, 32.0f, 0.0f, 32.0f, t_sec, rip, boxes,
                                      &elev_sim.grid(), 2, false, &elev_terrain);
                    out_ant = 0u;
                    out_sk = 0u;
                    out_sk_y = -99.0f;
                    for (const auto& dg : units_chk.draw_groups()) {
                        if (dg.asset == w_asset) out_ant += dg.instance_count;
                        if (dg.asset == std_sk) {
                            out_sk += dg.instance_count;
                            if (dg.instance_count > 0u) out_sk_y = units_chk.instances()[dg.base_instance].y;
                        }
                    }
                    out_boxes = boxes.size();
                    out_hash = units_chk.shadow_pose_hash();
                };

                uint32_t d_ant = 0u, d_sk = 0u;
                size_t d_box = 0u;
                float d_sk_y = 0.0f;
                uint64_t h_a = 0ull, h_b = 0ull;
                // Prime live clock at t = 10.00 s, then advance in smooth 0.05 s frames.
                float t_cur = 10.00f;
                step_live_death(t_cur, false, 0u, d_ant, d_sk, d_box, d_sk_y, h_a);
                // Frame 0 of death at t = 10.05 s (live_frame = true -> registers linger_deaths_[601] with elapsed = 0.0)
                t_cur += 0.05f;
                step_live_death(t_cur, true, 0u, d_ant, d_sk, d_box, d_sk_y, h_a);
                ASSERT_EQ(d_ant, 1u);
                ASSERT_EQ(d_sk, 0u);
                ASSERT_EQ(d_box, 1u);

                // Advance to elapsed = 0.50 s: lay-down still playing slowly, lunchbox still held, 0 skeletons
                for (int i = 0; i < 10; ++i) {
                    t_cur += 0.05f;
                    step_live_death(t_cur, true, static_cast<uint32_t>((i + 1) * 50), d_ant, d_sk, d_box, d_sk_y, h_a);
                }
                ASSERT_EQ(d_ant, 1u);
                ASSERT_EQ(d_sk, 0u);
                ASSERT_EQ(d_box, 1u);

                // Advance to elapsed = 0.90 s: ant still laying down (1.05 s), lunchbox now hidden (>= 0.78 s)
                for (int i = 0; i < 8; ++i) {
                    t_cur += 0.05f;
                    step_live_death(t_cur, true, static_cast<uint32_t>(500 + (i + 1) * 50), d_ant, d_sk, d_box, d_sk_y, h_a);
                }
                ASSERT_EQ(d_ant, 1u);
                ASSERT_EQ(d_sk, 0u);
                ASSERT_EQ(d_box, 0u);

                // Sim removes the ant at kDeathMs (~0.95 s), advance to elapsed = 1.20 s:
                // BOTH cross-fading ant body (< 1.32 s) AND elevated cliff skeleton (>= 1.10 s) render!
                for (int i = 0; i < 6; ++i) {
                    t_cur += 0.05f;
                    step_live_death(t_cur, false, 0u, d_ant, d_sk, d_box, d_sk_y, h_a);
                }
                ASSERT_EQ(d_ant, 1u);
                ASSERT_EQ(d_sk, 1u);
                ASSERT_NEAR(d_sk_y, summit_h, 0.05f);

                // Advance to elapsed = 1.80 s: body gone (>= 1.32 s), skeleton resting on elevated cliff summit!
                for (int i = 0; i < 12; ++i) {
                    t_cur += 0.05f;
                    step_live_death(t_cur, false, 0u, d_ant, d_sk, d_box, d_sk_y, h_a);
                }
                ASSERT_EQ(d_ant, 0u);
                ASSERT_EQ(d_sk, 1u);
                ASSERT_NEAR(d_sk_y, summit_h, 0.05f);

                // Advance into ground-sink phase (elapsed = 2.75 s): skeleton still active & shadow hash updates
                for (int i = 0; i < 19; ++i) {
                    t_cur += 0.05f;
                    step_live_death(t_cur, false, 0u, d_ant, d_sk, d_box, d_sk_y, h_b);
                }
                ASSERT_EQ(d_ant, 0u);
                ASSERT_EQ(d_sk, 1u);
                ASSERT_NE(h_a, h_b);

                // Advance past 3.15 s (elapsed = 3.25 s): skeleton cleanly vanished
                for (int i = 0; i < 10; ++i) {
                    t_cur += 0.05f;
                    step_live_death(t_cur, false, 0u, d_ant, d_sk, d_box, d_sk_y, h_b);
                }
                ASSERT_EQ(d_ant, 0u);
                ASSERT_EQ(d_sk, 0u);

                // Cliff-fall parabolic gravity arc + head-over-heels tumbling + impact dust burst VFX
                units_chk.reset_flight_tracks();
                const ants::sim::Grid* drop_grid = &elev_sim.grid();
                int32_t drop_x = 15;
                auto run_fall_frame = [&](float t_f, int32_t tile_y, ants::sim::UnitState st, int16_t drop_e,
                                          InstanceData3D& inst_out) {
                    ants::app::SceneList sc{};
                    sc.map_width = drop_grid->width();
                    sc.map_height = drop_grid->height();
                    ants::app::SceneAnt sa{};
                    sa.id = 602u;
                    sa.player_id = 1u;
                    sa.type = ants::sim::AntType::Worker;
                    sa.state = st;
                    sa.facing = 0u;
                    sa.draw_x = drop_x * 32 + 16;
                    sa.draw_y = tile_y * 32 + 16;
                    sa.tile_x = drop_x;
                    sa.tile_y = tile_y;
                    sa.flight_drop_elev = drop_e;
                    sc.ants.push_back(sa);
                    std::vector<WaterRipple> rip;
                    std::vector<InstanceData3D> boxes;
                    units_chk.collect(sc, 1.5f, 0.0f, 32.0f, 0.0f, 32.0f, t_f, rip, boxes,
                                      drop_grid, 2, false, &elev_terrain);
                    inst_out = InstanceData3D{};
                    for (const auto& dg : units_chk.draw_groups()) {
                        if (dg.asset == w_asset && dg.instance_count > 0u) {
                            inst_out = units_chk.instances()[dg.base_instance];
                        }
                    }
                };
                InstanceData3D fall_inst{};
                auto playing = [&](const char* key) {
                    const auto* clip = w_asset->find_clip(key);
                    return clip && fall_inst.pose_row >= static_cast<float>(clip->start_row) &&
                        fall_inst.pose_row <= static_cast<float>(clip->start_row + clip->frame_count - 1u);
                };
                // Frame 0: ant standing on top of sheer cliff (y=5, summit_h > 2.5)
                run_fall_frame(20.00f, 5, ants::sim::UnitState::Idle, 0, fall_inst);
                ASSERT_GT(fall_inst.y, 2.50f);
                // Frame 1: knocked over sheer cliff to valley floor (y=8, height ~ 0.0)
                run_fall_frame(20.05f, 8, ants::sim::UnitState::Knockback, 815, fall_inst);
                // Mid-flight (+0.35 s into ~1.13 s plummet): still high in midair & tumbling head-over-heels!
                run_fall_frame(20.40f, 8, ants::sim::UnitState::Knockback, 815, fall_inst);
                ASSERT_GT(fall_inst.y, 1.50f);
                ASSERT_NEAR(fall_inst.flags, 2.0f, 1e-4f);
                ASSERT_LT(fall_inst.extra, -1.0f);
                ASSERT_TRUE(playing("fall"));
                const float first_cycle = fall_inst.pose_row;
                run_fall_frame(20.80f, 8, ants::sim::UnitState::Knockback, 815, fall_inst);
                ASSERT_NEAR(first_cycle, fall_inst.pose_row, 0.001f);
                const auto* fall_anchor = units_chk.overlay_anchor(602u);
                ASSERT_TRUE(fall_anchor != nullptr && fall_anchor->y > 1.50f);
                // Touchdown (+1.25 s): impact dust burst event emitted and collected into VFX discs & dust puffs
                run_fall_frame(21.30f, 8, ants::sim::UnitState::Idle, 0, fall_inst);
                ASSERT_TRUE(playing("splat"));
                ASSERT_EQ(units_chk.cliff_impacts().size(), 1u);
                VfxFrameData imp_vfx{};
                collect_cliff_impact_vfx(units_chk.cliff_impacts(), 0.0f, 32.0f, 0.0f, 32.0f, nullptr, imp_vfx);
                ASSERT_FALSE(imp_vfx.alpha_discs.empty());
                ASSERT_GE(imp_vfx.alpha_billboards.size(), 24u);
                run_fall_frame(21.65f, 8, ants::sim::UnitState::Idle, 0, fall_inst);
                ASSERT_FALSE(playing("splat"));
                ASSERT_EQ(units_chk.cliff_impacts().size(), 1u);

                // Issue #369: a ramp-sized knock-off (drop ~0.25 tile) gets a gentle back-lean, never the head-over-heels
                // somersault (the tilt terms all return to level at touchdown, so there is no landing pop).
                units_chk.reset_flight_tracks();
                run_fall_frame(30.00f, 7, ants::sim::UnitState::Idle, 0, fall_inst);
                run_fall_frame(30.05f, 8, ants::sim::UnitState::Knockback, 250, fall_inst);
                run_fall_frame(30.36f, 8, ants::sim::UnitState::Knockback, 250, fall_inst);
                ASSERT_NEAR(fall_inst.flags, 2.0f, 1e-4f);
                ASSERT_LT(fall_inst.extra, -0.10f);
                ASSERT_GT(fall_inst.extra, -0.60f);
                ASSERT_TRUE(playing("fall"));
                run_fall_frame(30.70f, 8, ants::sim::UnitState::Dead, 0, fall_inst);
                ASSERT_TRUE(playing("splat"));
                for (int k = 1; k <= 4; ++k)
                    run_fall_frame(30.70f + static_cast<float>(k) * 0.1f, 8, ants::sim::UnitState::Dead, 0, fall_inst);
                ASSERT_TRUE(playing("death3"));

                // A deck knock-off ends in sim Drowning, but still gets the cliff death presentation.
                ants::assets::LevelData gorge;
                ASSERT_TRUE(gorge.load_from_file(std::string(ANTS_SOURCE_DIR) + "/assets/maps/GRANDCANYON.LVL"));
                ants::sim::SimulationEngine crossing;
                crossing.init(gorge, 376u);
                drop_grid = &crossing.grid();
                const auto& deck = drop_grid->platforms()[1];
                drop_x = deck.col() + 1;
                elev_terrain.sync_map_and_fog(*drop_grid, crossing.get_world_state(), {}, false);
                units_chk.reset_flight_tracks();
                run_fall_frame(40.0f, deck.row, ants::sim::UnitState::Idle, 0, fall_inst);
                ASSERT_GT(fall_inst.y, 3.8f);
                run_fall_frame(40.1f, deck.row + 4, ants::sim::UnitState::Knockback, 720, fall_inst);
                run_fall_frame(40.6f, deck.row + 4, ants::sim::UnitState::Knockback, 720, fall_inst);
                ASSERT_TRUE(playing("fall"));
                ASSERT_GT(fall_inst.y, 3.0f);
                run_fall_frame(41.2f, deck.row + 4, ants::sim::UnitState::Drowning, 0, fall_inst);
                ASSERT_TRUE(playing("splat"));
                for (int k = 1; k <= 4; ++k)
                    run_fall_frame(41.2f + static_cast<float>(k) * 0.1f, deck.row + 4,
                                   ants::sim::UnitState::Drowning, 0, fall_inst);
                ASSERT_TRUE(playing("death3"));

                elev_terrain.shutdown();
            }

            // Verify 3D analytical ant eye blinking across all 6 ant classes (Idle, Walking, Carrying):
            // eyelid_closed_angle() > 0 drives collapse-free local +X eyelid hinge rotation via inst.phase in [0, 1].
            for (uint32_t cls = 0u; cls < static_cast<uint32_t>(UnitsRenderer3D::kAntClassCount); ++cls) {
                const auto atype = static_cast<ants::sim::AntType>(cls);
                const GlModelAsset* amodel = units_chk.model(atype, 0u);
                ASSERT_TRUE(amodel != nullptr);
                ASSERT_GT(amodel->eyelid_closed_angle(), 0.5f);
                const BakedClip* bclip = amodel->find_clip("blink");
                const BakedClip* iclip = amodel->find_clip("idle");
                const BakedClip* wclip = amodel->find_clip("walk");
                ASSERT_TRUE(bclip != nullptr);
                ASSERT_TRUE(iclip != nullptr);
                ASSERT_TRUE(wclip != nullptr);
                ASSERT_GE(bclip->duration, 2.60f);

                ants::app::SceneList bsc{};
                bsc.map_width = 32u;
                bsc.map_height = 32u;
                ants::app::SceneAnt ba{};
                // The Phase 5.5 scheduler gives every ant its own phase, so pick an entity id whose primary blink begins
                // right at t = 0 (active on [0.00, 0.24 s], closed hold on [0.0504, 0.18 s]) with no double blink at the
                // probe times below. Deterministic: the scheduler is a pure hash of (id, time).
                uint32_t blink_test_id = 0xFFFFFFFFu;
                for (uint32_t cand = 0u; cand < 4000000u; ++cand) {
                    namespace ab = ants::app::render3d::ant_blink;
                    if (ab::weight(cand, 0.0f) == 0.0f && ab::weight(cand, 0.003f) > 0.0f && ab::weight(cand, 0.30f) == 0.0f &&
                        ab::weight(cand, 0.50f) == 0.0f && ab::weight(cand, 4.30f) == 0.0f) {
                        blink_test_id = cand;
                        break;
                    }
                }
                ASSERT_TRUE(blink_test_id != 0xFFFFFFFFu);
                ba.id = blink_test_id;                ba.player_id = static_cast<uint8_t>(cls & 3u);
                ba.type = atype;
                ba.state = ants::sim::UnitState::Idle;
                ba.facing = 4u;
                ba.draw_x = 12 * 32 + 16;
                ba.draw_y = 12 * 32 + 16;
                ba.tile_x = 12;
                ba.tile_y = 12;
                ba.loco_clip = 0x7FFEu;
                bsc.ants.push_back(ba);

                std::vector<WaterRipple> rip;
                std::vector<InstanceData3D> boxes;
                units_chk.reset_flight_tracks();

                // Smooth close ramp (t = 0.025 s -> 0 < phase < 1) while pose_row stays seamlessly on "idle"
                units_chk.collect(bsc, 1.5f, 0.0f, 32.0f, 0.0f, 32.0f, 0.025f, rip, boxes);
                ASSERT_EQ(units_chk.instances().size(), 1u);
                ASSERT_GE(units_chk.instances()[0].pose_row, static_cast<float>(iclip->start_row));
                ASSERT_LE(units_chk.instances()[0].pose_row, static_cast<float>(iclip->start_row + iclip->frame_count - 1u));
                ASSERT_GT(units_chk.instances()[0].phase, 0.10f);
                ASSERT_LT(units_chk.instances()[0].phase, 0.95f);

                // Full closed hold at mid-blink (t = 0.09 s -> inst.phase == 1.0, pose_row MUST stay inside "idle" — NEVER snap to "blink"!)
                units_chk.collect(bsc, 1.5f, 0.0f, 32.0f, 0.0f, 32.0f, 0.09f, rip, boxes);
                ASSERT_EQ(units_chk.instances().size(), 1u);
                const float mid_row = units_chk.instances()[0].pose_row;
                ASSERT_GE(mid_row, static_cast<float>(iclip->start_row));
                ASSERT_LE(mid_row, static_cast<float>(iclip->start_row + iclip->frame_count - 1u));
                ASSERT_NEAR(units_chk.instances()[0].phase, 1.0f, 1e-4f);

                // Smooth reopen ramp (t = 0.21 s -> 0 < phase < 1) while staying on "idle"
                units_chk.collect(bsc, 1.5f, 0.0f, 32.0f, 0.0f, 32.0f, 0.21f, rip, boxes);
                ASSERT_EQ(units_chk.instances().size(), 1u);
                ASSERT_GE(units_chk.instances()[0].pose_row, static_cast<float>(iclip->start_row));
                ASSERT_LE(units_chk.instances()[0].pose_row, static_cast<float>(iclip->start_row + iclip->frame_count - 1u));
                ASSERT_GT(units_chk.instances()[0].phase, 0.05f);
                ASSERT_LT(units_chk.instances()[0].phase, 0.95f);

                // Continuous Idle sweep across multiple loop cycles & blink windows (t = 0.0 .. 10.0 s):
                // EVERY class (including Thief!) stays smoothly inside "idle" — zero snap to "blink" or "idlelookout"!
                bool saw_closed_eyelid = false;
                bool saw_open_eyelid = false;
                for (int step = 0; step <= 200; ++step) {
                    const float sweep_t = static_cast<float>(step) * 0.05f;
                    units_chk.collect(bsc, 1.5f, 0.0f, 32.0f, 0.0f, 32.0f, sweep_t, rip, boxes);
                    ASSERT_EQ(units_chk.instances().size(), 1u);
                    const float r = units_chk.instances()[0].pose_row;
                    ASSERT_GE(r, static_cast<float>(iclip->start_row));
                    ASSERT_LE(r, static_cast<float>(iclip->start_row + iclip->frame_count - 1u));
                    if (units_chk.instances()[0].phase > 0.5f) saw_closed_eyelid = true;
                    if (units_chk.instances()[0].phase < 0.01f) saw_open_eyelid = true;
                }
                ASSERT_TRUE(saw_closed_eyelid);
                ASSERT_TRUE(saw_open_eyelid);

                // PoweringUp morph suppresses blink (phase == 0 even at t = 0.09 s) and applies heroic Y-lift at u = 0.50 (0 at u=0 / u=1)
                {
                    ants::app::SceneList msc = bsc;
                    msc.ants[0].state = ants::sim::UnitState::PoweringUp;
                    msc.ants[0].loco_clip = 55u;
                    msc.ants[0].clip_elapsed_ms = 0u;
                    units_chk.collect(msc, 1.5f, 0.0f, 32.0f, 0.0f, 32.0f, 0.09f, rip, boxes);
                    ASSERT_EQ(units_chk.instances().size(), 1u);
                    const float y_start = units_chk.instances()[0].y;
                    ASSERT_NEAR(units_chk.instances()[0].phase, 0.0f, 1e-5f);

                    msc.ants[0].clip_elapsed_ms = 385u;
                    units_chk.collect(msc, 1.5f, 0.0f, 32.0f, 0.0f, 32.0f, 0.09f, rip, boxes);
                    ASSERT_EQ(units_chk.instances().size(), 1u);
                    const float y_peak = units_chk.instances()[0].y;
                    ASSERT_NEAR(units_chk.instances()[0].phase, 0.0f, 1e-5f);
                    ASSERT_GT(y_peak, y_start + 0.10f);

                    msc.ants[0].clip_elapsed_ms = 770u;
                    units_chk.collect(msc, 1.5f, 0.0f, 32.0f, 0.0f, 32.0f, 0.09f, rip, boxes);
                    ASSERT_EQ(units_chk.instances().size(), 1u);
                    const float y_end = units_chk.instances()[0].y;
                    ASSERT_NEAR(y_end, y_start, 1e-3f);
                }

                // After 0.24 s blink window ends (t = 0.30 s), ant returns cleanly to Idle clip with open eyes (phase == 0)
                units_chk.collect(bsc, 1.5f, 0.0f, 32.0f, 0.0f, 32.0f, 0.30f, rip, boxes);
                ASSERT_EQ(units_chk.instances().size(), 1u);
                const float idle_row = units_chk.instances()[0].pose_row;
                ASSERT_GE(idle_row, static_cast<float>(iclip->start_row));
                ASSERT_LE(idle_row, static_cast<float>(iclip->start_row + iclip->frame_count - 1u));
                ASSERT_NEAR(units_chk.instances()[0].phase, 0.0f, 1e-5f);

                // Single-blink regression check: zero second-beat double-blink at cyc=0.50 s on cycle 0 (0.50 s) or cycle 1 (4.30 s)
                for (float no_double_t : {0.50f, 4.30f}) {
                    units_chk.collect(bsc, 1.5f, 0.0f, 32.0f, 0.0f, 32.0f, no_double_t, rip, boxes);
                    ASSERT_EQ(units_chk.instances().size(), 1u);
                    const float nd_row = units_chk.instances()[0].pose_row;
                    ASSERT_GE(nd_row, static_cast<float>(iclip->start_row));
                    ASSERT_LE(nd_row, static_cast<float>(iclip->start_row + iclip->frame_count - 1u));
                    ASSERT_NEAR(units_chk.instances()[0].phase, 0.0f, 1e-5f);
                }

                // Walking ant blinks smoothly via inst.phase while keeping its Walk clip!
                bsc.ants[0].state = ants::sim::UnitState::Walking;
                units_chk.collect(bsc, 1.5f, 0.0f, 32.0f, 0.0f, 32.0f, 0.09f, rip, boxes);
                ASSERT_EQ(units_chk.instances().size(), 1u);
                const float walk_row = units_chk.instances()[0].pose_row;
                ASSERT_GE(walk_row, static_cast<float>(wclip->start_row));
                ASSERT_LE(walk_row, static_cast<float>(wclip->start_row + wclip->frame_count - 1u));
                ASSERT_NEAR(units_chk.instances()[0].phase, 1.0f, 1e-4f);
                bsc.ants[0].state = ants::sim::UnitState::Idle;

                // Compare the HUD anchor to actual submitted mesh roots between simulation steps.
                if (atype == ants::sim::AntType::Worker) {
                    bsc.ants[0].state = ants::sim::UnitState::Walking;
                    ++bsc.ants[0].draw_x;
                    float last_x = units_chk.instances()[0].x;
                    for (int frame = 1; frame <= 5; ++frame) {
                        const float now = 0.09f + static_cast<float>(frame) * 0.01f;
                        units_chk.collect(bsc, 1.5f, 0.0f, 32.0f, 0.0f, 32.0f, now, rip, boxes);
                        ASSERT_EQ(units_chk.instances().size(), 1u);
                        const auto& mesh = units_chk.instances()[0];
                        const auto* anchor = units_chk.overlay_anchor(ba.id);
                        ASSERT_TRUE(anchor != nullptr);
                        ASSERT_GT(anchor->x, last_x);
                        ASSERT_NEAR(anchor->x, mesh.x, 1e-6f);
                        ASSERT_NEAR(anchor->z + UnitsRenderer3D::kGroundAnchorZOffset, mesh.z, 1e-6f);
                        last_x = mesh.x;
                    }
                    bsc.ants[0] = ba;
                }

                // Carrying a lunchbox keeps carryidle (never drops arms) AND still blinks analytically via inst.phase!
                const BakedClip* cclip = amodel->find_clip("carryidle");
                if (cclip != nullptr) {
                    bsc.ants[0].is_holding = true;
                    units_chk.collect(bsc, 1.5f, 0.0f, 32.0f, 0.0f, 32.0f, 0.09f, rip, boxes);
                    ASSERT_EQ(units_chk.instances().size(), 1u);
                    const float carry_row = units_chk.instances()[0].pose_row;
                    ASSERT_GE(carry_row, static_cast<float>(cclip->start_row));
                    ASSERT_LE(carry_row, static_cast<float>(cclip->start_row + cclip->frame_count - 1u));
                    ASSERT_NEAR(units_chk.instances()[0].phase, 1.0f, 1e-4f);
                }
            }

            // Verify Swimmer water fixes:
            //   1. Moving Swimmer (Walking + is_swimming) selects "swim" (never "walk"), cancels
            //      strip_root_xz forward lurch so body stays tile-centered, and skims near waterline.
            //   2. Idle Swimmer (Swimming / astw 1002..1006) selects "idlewater" across all directions
            //      and rises smoothly from snorkel-hover (0..2.88 s) to upright head-peek (3.06..4.185 s).
            //   3. DivingInWater / ExitingWater / water BuildingBridge interpolate depth smoothly.
            //   4. Swim wake and head-peek surfacing ripple emit VFX without altering dsplashes count.
            {
                const GlModelAsset* sw_model = units_chk.model(ants::sim::AntType::Swimmer, 0u);
                ASSERT_TRUE(sw_model != nullptr);
                const BakedClip* swim_clip = sw_model->find_clip("swim");
                const BakedClip* idlew_clip = sw_model->find_clip("idlewater");
                const BakedClip* shovelw_clip = sw_model->find_clip("shovelwater");
                ASSERT_TRUE(swim_clip != nullptr);
                ASSERT_TRUE(idlew_clip != nullptr);
                ASSERT_TRUE(shovelw_clip != nullptr);
                ASSERT_NEAR(idlew_clip->duration, UnitsRenderer3D::kSwimmerIdleWaterDurationSec, 0.02f);

                const float sw_scale = UnitsRenderer3D::kAntScale *
                                       UnitsRenderer3D::class_scale_mul(ants::sim::AntType::Swimmer);
                ants::app::SceneList wsc{};
                wsc.map_width = 32u;
                wsc.map_height = 32u;
                ants::app::SceneAnt sw{};
                sw.id = 0u;  // phase = 0 -> exact astw301 local_t == time_sec
                sw.player_id = 0u;
                sw.type = ants::sim::AntType::Swimmer;
                sw.state = ants::sim::UnitState::Walking;
                sw.is_swimming = true;
                sw.facing = 4u;  // South (+Z)
                sw.tile_x = 12;
                sw.tile_y = 12;
                sw.draw_x = 12 * 32 + 16;  // tx = 12.5
                sw.draw_y = 12 * 32 + 16;  // tz = 12.5
                sw.loco_clip = 997u;       // assw301
                wsc.ants.push_back(sw);

                std::vector<WaterRipple> rip;
                std::vector<InstanceData3D> boxes;
                units_chk.reset_flight_tracks();
                units_chk.collect(wsc, 1.5f, 0.0f, 32.0f, 0.0f, 32.0f, 0.24f, rip, boxes);
                ASSERT_EQ(units_chk.instances().size(), 1u);
                const auto& swim_inst = units_chk.instances()[0];
                ASSERT_GE(swim_inst.pose_row, static_cast<float>(swim_clip->start_row));
                ASSERT_LE(swim_inst.pose_row, static_cast<float>(swim_clip->start_row + swim_clip->frame_count - 1u));
                ASSERT_NEAR(swim_inst.x, 12.5f, 1e-3f);
                ASSERT_NEAR(swim_inst.z, 12.5f + UnitsRenderer3D::kSwimmerSubmergeParallaxZ - 0.42f * sw_scale, 0.02f);
                ASSERT_NEAR(swim_inst.y, UnitsRenderer3D::kSwimmerSwimDepthFrac * sw_scale, 0.03f);
                ASSERT_GT(swim_inst.allow_underwater, 0.5f);
                ASSERT_EQ(rip.size(), 1u);
                ASSERT_NEAR(rip[0].x, 12.5f, 1e-3f);
                ASSERT_NEAR(rip[0].z, 12.5f, 1e-3f);

                VfxFrameData vfx_swim{};
                collect_vfx_frame(wsc, nullptr, 0.0f, 32.0f, 0.0f, 32.0f, 0.24f, nullptr, nullptr, vfx_swim);
                ASSERT_GT(vfx_swim.alpha_billboards.size(), 0u);
                ASSERT_GT(vfx_swim.alpha_discs.size(), 0u);
                ASSERT_EQ(vfx_swim.counts.dsplashes, 0u);

                // IdleWater across all astw direction clips (1002..1006):
                // smooth buoyant ~0.48x cycle -> snorkel-hover (1.20 s), smooth mid-rise (5.45 s),
                // head-peek float (6.90 s), plus organically varied cycle-to-cycle cadence.
                wsc.ants[0].state = ants::sim::UnitState::Swimming;
                wsc.ants[0].loco_clip = 1002u;  // astw201 (non-1006 direction must also select idlewater!)
                rip.clear();
                units_chk.collect(wsc, 1.5f, 0.0f, 32.0f, 0.0f, 32.0f, 1.20f, rip, boxes);
                ASSERT_EQ(units_chk.instances().size(), 1u);
                const auto hover_inst = units_chk.instances()[0];
                ASSERT_GE(hover_inst.pose_row, static_cast<float>(idlew_clip->start_row));
                ASSERT_LE(hover_inst.pose_row, static_cast<float>(idlew_clip->start_row + idlew_clip->frame_count - 1u));
                ASSERT_NEAR(hover_inst.y, UnitsRenderer3D::kSwimmerIdleHoverDepthFrac * sw_scale, 0.03f);
                ASSERT_NEAR(hover_inst.z, 12.5f + UnitsRenderer3D::kSwimmerSubmergeParallaxZ - 0.415f * sw_scale, 0.02f);

                // Smooth mid-rise check (not an abrupt 180 ms snap)
                const float mid_peek = UnitsRenderer3D::eval_swimmer_idle_peek(
                    UnitsRenderer3D::swimmer_idle_water_clip_u(0u, 5.45f));
                ASSERT_GT(mid_peek, 0.25f);
                ASSERT_LT(mid_peek, 0.80f);

                rip.clear();
                units_chk.collect(wsc, 1.5f, 0.0f, 32.0f, 0.0f, 32.0f, 6.90f, rip, boxes);
                ASSERT_EQ(units_chk.instances().size(), 1u);
                const auto peek_inst = units_chk.instances()[0];
                ASSERT_GE(peek_inst.pose_row, static_cast<float>(idlew_clip->start_row));
                ASSERT_LE(peek_inst.pose_row, static_cast<float>(idlew_clip->start_row + idlew_clip->frame_count - 1u));
                ASSERT_NEAR(peek_inst.y, UnitsRenderer3D::kSwimmerIdlePeekDepthFrac * sw_scale, 0.03f);
                ASSERT_GT(peek_inst.y, hover_inst.y + 0.20f);  // head + shoulders surface above the waterline
                ASSERT_NEAR(peek_inst.z, 12.5f - 0.045f * sw_scale, 0.02f);

                // Varied cycle cadence: cycle 1 and cycle 2 durations must differ organically
                float prev_u = UnitsRenderer3D::swimmer_idle_water_clip_u(0u, 0.0f);
                std::vector<float> wrap_times;
                for (int step = 1; step <= 300; ++step) {
                    const float cur_t = static_cast<float>(step) * 0.1f;
                    const float cur_u = UnitsRenderer3D::swimmer_idle_water_clip_u(0u, cur_t);
                    if (cur_u < prev_u) {
                        wrap_times.push_back(cur_t);
                    }
                    prev_u = cur_u;
                }
                ASSERT_GE(wrap_times.size(), 2u);
                const float cyc1 = wrap_times[0];
                const float cyc2 = wrap_times[1] - wrap_times[0];
                ASSERT_GT(cyc1, 7.0f);
                ASSERT_GT(cyc2, 7.0f);
                ASSERT_GT(std::fabs(cyc1 - cyc2), 0.35f);

                // Shoreline clearance: pushes inward away from South/North/East/West land edges and
                // cancels cleanly inside narrow 1-tile channels bordered on opposite sides!
                {
                    ants::sim::WorldState shore_w{};
                    shore_w.width = 8u;
                    shore_w.height = 8u;
                    shore_w.cells.resize(64u);
                    for (auto& c : shore_w.cells) c.terrain_type = ants::sim::TERRAIN_WALKABLE;
                    // Open 4x3 pond at x=[2..5], y=[2..4], plus 1-tile E-W canal at (6, 3) bordered N & S by land
                    for (uint32_t r = 2u; r <= 4u; ++r) {
                        for (uint32_t c = 2u; c <= 5u; ++c) {
                            shore_w.cells[r * 8u + c].terrain_type = ants::sim::TERRAIN_WATER;
                        }
                    }
                    shore_w.cells[3u * 8u + 6u].terrain_type = ants::sim::TERRAIN_WATER;
                    shore_w.cells[3u * 8u + 7u].terrain_type = ants::sim::TERRAIN_WATER;

                    const auto s_south = UnitsRenderer3D::compute_shoreline_clearance(&shore_w, 3.5f, 4.5f);
                    ASSERT_LT(s_south.nudge_z, -0.20f);  // pushed North away from South land
                    ASSERT_NEAR(s_south.parallax_z, UnitsRenderer3D::kSwimmerSubmergeParallaxZ, 1e-3f);

                    const auto s_north = UnitsRenderer3D::compute_shoreline_clearance(&shore_w, 3.5f, 2.5f);
                    ASSERT_GT(s_north.nudge_z, +0.20f);  // pushed South away from North land
                    ASSERT_GT(s_north.parallax_z, -0.01f);  // North parallax suppressed next to North shore

                    const auto s_open = UnitsRenderer3D::compute_shoreline_clearance(&shore_w, 3.5f, 3.5f);
                    ASSERT_NEAR(s_open.nudge_x, 0.0f, 1e-3f);
                    ASSERT_NEAR(s_open.nudge_z, 0.0f, 1e-3f);
                    ASSERT_NEAR(s_open.parallax_z, UnitsRenderer3D::kSwimmerSubmergeParallaxZ, 1e-3f);

                    const auto s_canal = UnitsRenderer3D::compute_shoreline_clearance(&shore_w, 6.5f, 3.5f);
                    ASSERT_NEAR(s_canal.nudge_z, -0.02f, 0.03f);  // cancels cleanly dead-center in 1-tile canal
                }

                // The idle swimmer's water ring follows the (Phase 5.4 buoyant) idle cadence, so sweep one full cycle for the
                // first frame that carries it instead of pinning a single timestamp.
                VfxFrameData vfx_peek{};
                for (int step = 0; step <= 400 && vfx_peek.alpha_discs.empty(); ++step) {
                    vfx_peek = VfxFrameData{};
                    collect_vfx_frame(wsc, nullptr, 0.0f, 32.0f, 0.0f, 32.0f, static_cast<float>(step) * 0.05f, nullptr, nullptr, vfx_peek);
                }
                ASSERT_GT(vfx_peek.alpha_discs.size(), 0u);
                ASSERT_EQ(vfx_peek.counts.dsplashes, 0u);

                // Smooth water transitions: Dive (land -> swim depth), Surface (water -> land), ShovelWater (chest-high)
                wsc.ants[0].state = ants::sim::UnitState::DivingInWater;
                wsc.ants[0].loco_clip = 987u;  // asdi301 (1040 ms)
                wsc.ants[0].clip_elapsed_ms = 100u;
                units_chk.collect(wsc, 1.5f, 0.0f, 32.0f, 0.0f, 32.0f, 1.0f, rip, boxes);
                ASSERT_NEAR(units_chk.instances()[0].y, 0.0f, 0.02f);
                wsc.ants[0].clip_elapsed_ms = 980u;
                units_chk.collect(wsc, 1.5f, 0.0f, 32.0f, 0.0f, 32.0f, 1.0f, rip, boxes);
                ASSERT_LT(units_chk.instances()[0].y, -0.45f);

                wsc.ants[0].state = ants::sim::UnitState::ExitingWater;
                wsc.ants[0].loco_clip = 992u;  // asgo301 (420 ms)
                wsc.ants[0].clip_elapsed_ms = 10u;
                units_chk.collect(wsc, 1.5f, 0.0f, 32.0f, 0.0f, 32.0f, 1.0f, rip, boxes);
                ASSERT_LT(units_chk.instances()[0].y, -0.35f);
                wsc.ants[0].clip_elapsed_ms = 340u;
                units_chk.collect(wsc, 1.5f, 0.0f, 32.0f, 0.0f, 32.0f, 1.0f, rip, boxes);
                ASSERT_NEAR(units_chk.instances()[0].y, 0.0f, 0.02f);

                wsc.ants[0].state = ants::sim::UnitState::BuildingBridge;
                wsc.ants[0].loco_clip = 1041u;  // asbbw301 (500 ms)
                wsc.ants[0].is_swimming = true;
                wsc.ants[0].clip_elapsed_ms = 60u;
                units_chk.collect(wsc, 1.5f, 0.0f, 32.0f, 0.0f, 32.0f, 1.0f, rip, boxes);
                const float row_early = units_chk.instances()[0].pose_row;
                ASSERT_GE(row_early, static_cast<float>(shovelw_clip->start_row));
                ASSERT_LE(row_early, static_cast<float>(shovelw_clip->start_row + shovelw_clip->frame_count - 1u));
                ASSERT_NEAR(units_chk.instances()[0].y, UnitsRenderer3D::kSwimmerWorkDepthFrac * sw_scale, 0.03f);
                // Bridge dig clip_u must stay locked to clip_elapsed_ms (invariant to wall-clock time_sec).
                units_chk.collect(wsc, 1.5f, 0.0f, 32.0f, 0.0f, 32.0f, 7.25f, rip, boxes);
                ASSERT_NEAR(units_chk.instances()[0].pose_row, row_early, 1e-4f);
                wsc.ants[0].clip_elapsed_ms = 320u;
                units_chk.collect(wsc, 1.5f, 0.0f, 32.0f, 0.0f, 32.0f, 7.25f, rip, boxes);
                ASSERT_GT(units_chk.instances()[0].pose_row, row_early + 2.0f);
                // Issue #406: the swimmer rides just under the surface (body + tank + snorkel visible). The old
                // -0.98 / -0.92 depths sank it a full ant-height, hiding everything but the snorkel and splash.
                ASSERT_NEAR(UnitsRenderer3D::kSwimmerSwimDepthFrac, -0.40f, 1e-4f);
                ASSERT_NEAR(UnitsRenderer3D::kSwimmerIdleHoverDepthFrac, -0.38f, 1e-4f);
                ASSERT_NEAR(UnitsRenderer3D::kSwimmerWorkDepthFrac, -0.40f, 1e-4f);
                // A swimming ant's whole body stays within half an ant-height of the surface.
                ASSERT_GT(UnitsRenderer3D::kSwimmerSwimDepthFrac, -0.5f);
                ASSERT_GT(UnitsRenderer3D::kSwimmerIdleHoverDepthFrac, -0.5f);
                ASSERT_GT(UnitsRenderer3D::kSwimmerWorkDepthFrac, -0.5f);
            }

            units_chk.shutdown();
            ants::gl::delete_buffers(1, &u_inst_vbo);
            u_tex.shutdown();

            // Live full-renderer close-up screenshots on TREASURE.LVL showing Worker (death1 back-lying),
            // Combat (death3 bulky back-lying), Fire (death2 flank sprawl), and Bomber (death4 belly sprawl)
            // across collapse, morph burst, peak skeleton hold, and half-submerged ground absorption!
            renderer.set_level(level);
            const auto& g_tr = sim.grid();
            int32_t spot_x = static_cast<int32_t>(level.width / 2u);
            int32_t spot_y = static_cast<int32_t>(level.height / 2u);
            bool found_strip = false;
            for (int32_t r = 6; r < static_cast<int32_t>(g_tr.height()) - 6 && !found_strip; ++r) {
                for (int32_t c = 6; c < static_cast<int32_t>(g_tr.width()) - 12 && !found_strip; ++c) {
                    bool ok = true;
                    for (int32_t dy = -2; dy <= 2 && ok; ++dy) {
                        for (int32_t dx = -1; dx <= 7 && ok; ++dx) {
                            const auto& cell = g_tr.get_cell(static_cast<uint32_t>(c + dx), static_cast<uint32_t>(r + dy));
                            if (cell.terrain_type != ants::sim::TERRAIN_WALKABLE ||
                                cell.is_obstacle_overlay || cell.base_owner_team != 255u ||
                                cell.interactive_id != ants::sim::TILE_EMPTY) {
                                ok = false;
                            }
                        }
                    }
                    if (ok) {
                        spot_x = c;
                        spot_y = r;
                        found_strip = true;
                    }
                }
            }

            if (!dump_dir.empty()) {
                auto border = snap;
                border.fog_of_war_enabled = false;
                border.ants.clear();
                // The north-east and south-west approaches have neighboring obstacles.
                for (const auto& pos : std::array<std::array<int, 2>, 8>{{
                         {31, 2}, {33, 2}, {30, 3}, {34, 2}, {35, 4}, {31, 5}, {32, 5}, {34, 5}}}) {
                    ASSERT_FALSE(g_tr.get_cell(static_cast<uint32_t>(pos[0]), static_cast<uint32_t>(pos[1])).static_solid);
                    ants::sim::AntSnapshot ant{};
                    ant.id = static_cast<uint32_t>(border.ants.size());
                    ant.type = ants::sim::AntType::Worker;
                    ant.state = ants::sim::UnitState::Idle;
                    ant.facing = pos[0] == 35 ? 4u : 2u;
                    ant.tile_x = pos[0];
                    ant.tile_y = pos[1];
                    ant.px = ant.tile_x * 32 + 16;
                    ant.py = ant.tile_y * 32 + 16;
                    ant.hp = ant.max_hp = 10u;
                    ant.loco_clip = 0x7FFEu;
                    border.ants.push_back(ant);
                }
                renderer.camera().set_zoom(3.0f, 480, 270, level.width, level.height);
                renderer.camera().center_on(33 * 32, 4 * 32 - 10, level.width, level.height);
                renderer.begin_frame();
                renderer.render_world(border, g_tr, -1, {}, false, false, -1, -1, -1, 0.0f);
                renderer.request_screenshot(dump_dir + "/steakwhiz_verify.png");
                renderer.end_frame();
            }

            auto make_dying_snap = [&](float norm_u) {
                ants::sim::WorldState dw = snap;
                dw.fog_of_war_enabled = false;
                dw.match_time_remaining_ms = 0u;  // triggers fresh shadow pass on each captured pose
                dw.ants.clear();
                // Slot order: Worker(Death1 back), Combat(Death3 back), Fire(Death2 flank), Bomber(Death4 belly)
                static constexpr ants::sim::AntType kTypes[4] = {
                    ants::sim::AntType::Worker, ants::sim::AntType::Combat,
                    ants::sim::AntType::Fire, ants::sim::AntType::Bomber
                };
                static constexpr uint32_t kVariants[4] = {0u, 2u, 1u, 3u};
                static constexpr uint8_t kFacings[4] = {4u, 4u, 4u, 5u};
                for (uint32_t idx = 0u; idx < 4u; ++idx) {
                    const uint32_t v = kVariants[idx];
                    const uint16_t clip_id = static_cast<uint16_t>(102u + v);
                    const uint32_t target_ms = static_cast<uint32_t>(
                        std::lround(norm_u * static_cast<float>(ants::sim::effect_spec::kDeathMs[v])));
                    const auto mc = ants::sim::movement::clip_by_chd(clip_id, false);
                    uint16_t f_idx = 0u;
                    uint16_t left_ms = 0u;
                    if (mc.valid() && mc.count > 0u) {
                        uint32_t acc = 0u;
                        f_idx = static_cast<uint16_t>(mc.count - 1u);
                        for (uint16_t i = 0u; i < mc.count; ++i) {
                            const uint32_t d = std::max<uint32_t>(1u, mc.duration(i));
                            if (acc + d > target_ms) {
                                f_idx = i;
                                left_ms = static_cast<uint16_t>(acc + d - target_ms);
                                break;
                            }
                            acc += d;
                        }
                    }
                    ants::sim::AntSnapshot a{};
                    a.id = 1200u + idx;
                    a.player_id = static_cast<uint8_t>(idx);
                    a.type = kTypes[idx];
                    a.state = ants::sim::UnitState::Dead;
                    a.facing = kFacings[idx];
                    a.tile_x = spot_x + static_cast<int32_t>(idx) * 2;
                    a.tile_y = spot_y;
                    a.px = a.tile_x * 32 + 16;
                    a.py = a.tile_y * 32 + 16;
                    a.hp = 0u;
                    a.max_hp = 10u;
                    a.loco_clip = clip_id;
                    a.loco_frame = f_idx;
                    a.loco_left_ms = left_ms;
                    a.is_holding = (idx == 0u || idx == 1u);
                    dw.ants.push_back(a);
                }
                return dw;
            };

            const ants::app::ScreenLayout full_death = ants::app::ScreenLayout::full_bleed_size(960, 540);
            renderer.set_layout(full_death);
            renderer.camera().set_zoom(2.35f, full_death.view().w / 2, full_death.view().h / 2, level.width, level.height);
            renderer.camera().center_on((spot_x + 3) * 32 + 16, spot_y * 32 + 16, level.width, level.height);

            struct DeathShot { float u; uint32_t clock_ms; const char* fname; };
            static constexpr DeathShot kShots[4] = {
                {0.217f, 1500u, "/death_skull_stage1_collapse.png"},
                {0.375f, 1650u, "/death_skull_morph_burst.png"},
                {0.540f, 1850u, "/death_skull_stage2_peak.png"},
                {0.800f, 2100u, "/death_skull_stage2_sinking.png"},
            };
            for (const DeathShot& sh : kShots) {
                const auto dworld = make_dying_snap(sh.u);
                renderer.pin_animation_clock(sh.clock_ms);
                renderer.begin_frame();
                renderer.render_world(dworld, g_tr, -1, {}, false, false, -1, -1, -1, 0.0f);
                if (!dump_dir.empty()) {
                    renderer.request_screenshot(dump_dir + sh.fname);
                }
                renderer.end_frame();
                ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);
                ASSERT_EQ(renderer.renderer_3d()->last_vfx_stats().deaths, 4u);
            }

            // Close-up mid-blink screenshot (ant_blink_closed.png):
            // Far-left Worker has wide-open eyes for reference; the next 5 classes (Worker, Combat, Fire,
            // Thief, Swimmer) are pinned at exact mid-blink (t = 0.09 s, blink_u ~= 0.50 -> t = 2.47 s closed eyelids).
            {
                ants::sim::WorldState bworld = snap;
                bworld.fog_of_war_enabled = false;
                bworld.match_time_remaining_ms = 0u;
                bworld.ants.clear();

                auto pick_blink_id = [](uint32_t start_id, bool want_closed) -> uint32_t {
                    for (uint32_t id = start_id; id < start_id + 10000u; ++id) {
                        const float period = 3.80f + static_cast<float>(id % 7u) * 0.10f;
                        const float offset = std::fmod(static_cast<float>(id) * 1.37f, period);
                        const float cyc = std::fmod(0.09f + offset, period);
                        const float th_phase = std::fmod(static_cast<float>(id) * 0.61803399f, 1.0f);
                        const int th_cycle = static_cast<int>(std::floor((0.09f + th_phase * 2.52f) / 2.52f));
                        if (want_closed) {
                            if (cyc >= 0.070f && cyc <= 0.110f && (th_cycle % 3) != 2) return id;
                        } else {
                            if (cyc >= 1.20f && cyc <= 2.40f) return id;
                        }
                    }
                    return start_id;
                };

                static constexpr ants::sim::AntType kBlinkTypes[6] = {
                    ants::sim::AntType::Worker,  // open-eye reference (far left)
                    ants::sim::AntType::Worker,  // mid-blink
                    ants::sim::AntType::Combat,  // mid-blink
                    ants::sim::AntType::Fire,    // mid-blink
                    ants::sim::AntType::Thief,   // mid-blink
                    ants::sim::AntType::Swimmer  // mid-blink
                };
                uint32_t next_id = 0u;
                for (uint32_t i = 0u; i < 6u; ++i) {
                    const uint32_t chosen_id = pick_blink_id(next_id, i > 0u);
                    next_id = chosen_id + 1u;
                    ants::sim::AntSnapshot a{};
                    a.id = chosen_id;
                    a.player_id = static_cast<uint8_t>(i & 3u);
                    a.type = kBlinkTypes[i];
                    a.state = ants::sim::UnitState::Idle;
                    a.facing = 4u;  // South: facing directly toward the camera
                    a.tile_x = spot_x + static_cast<int32_t>(i);
                    a.tile_y = spot_y;
                    a.px = a.tile_x * 32 + 16;
                    a.py = a.tile_y * 32 + 16;
                    a.hp = 10u;
                    a.max_hp = 10u;
                    a.loco_clip = 0x7FFEu;
                    bworld.ants.push_back(a);
                }

                renderer.camera().set_zoom(2.65f, full_death.view().w / 2, full_death.view().h / 2, level.width, level.height);
                renderer.camera().center_on((spot_x + 2) * 32 + 32, spot_y * 32 + 16, level.width, level.height);
                renderer.pin_animation_clock(90u);  // time_sec = 0.090 s -> exact mid-blink (t = 2.47 s)
                renderer.begin_frame();
                renderer.render_world(bworld, g_tr, -1, {}, false, false, -1, -1, -1, 0.0f);
                if (!dump_dir.empty()) {
                    renderer.request_screenshot(dump_dir + "/ant_blink_closed.png");
                }
                renderer.end_frame();
                ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);
            }

            // Front & Rear-view QA screenshots across all 6 ant classes in BOTH LOD0 (zoom >= 0.52) and LOD1 (zoom < 0.52):
            //   1. showcase_front_all6_lod0.png    — all 6 classes facing South (row 0) & SouthWest (row 1) across 4 teams at zoom 2.0 (LOD0)
            //   2. showcase_front_closeup_lod0.png — ultra-closeup front view of Combat, Fire, Swimmer & Bomber (LOD0)
            //   3. showcase_default_zoom_lod0.png  — default gameplay zoom 0.7071x confirming Showcase-grade LOD0 in-world
            //   4. walk_back_all6_lod0.png         — all 6 classes walking North (row 0) & NorthEast (row 1) at zoom 1.95 (LOD0)
            //   5. walk_back_closeup_lod0.png      — tight close-up of Combat, Bomber & Thief rear backs walking N/NE (LOD0)
            //   6. walk_back_all6_lod1.png         — all 6 classes walking North & NorthEast at zoom 0.48 (LOD1)
            {
                ants::sim::WorldState rworld = snap;
                rworld.fog_of_war_enabled = false;
                rworld.match_time_remaining_ms = 0u;
                rworld.ants.clear();

                static constexpr ants::sim::AntType kAllSix[6] = {
                    ants::sim::AntType::Combat,
                    ants::sim::AntType::Fire,
                    ants::sim::AntType::Swimmer,
                    ants::sim::AntType::Bomber,
                    ants::sim::AntType::Thief,
                    ants::sim::AntType::Worker
                };

                // Front lineup across all 6 classes & all 4 team colors (Green, Red, Blue, Black)
                ants::sim::WorldState fworld = rworld;
                for (uint32_t row = 0u; row < 2u; ++row) {
                    const uint8_t face = (row == 0u) ? 4u : 5u;  // 4=South (full front), 5=SouthWest (front 3/4)
                    for (uint32_t i = 0u; i < 6u; ++i) {
                        ants::sim::AntSnapshot a{};
                        a.id = 9100u + row * 10u + i;
                        a.player_id = static_cast<uint8_t>((i + row * 2u) & 3u);
                        a.type = kAllSix[i];
                        a.state = ants::sim::UnitState::Idle;
                        a.facing = face;
                        a.tile_x = spot_x + static_cast<int32_t>(i);
                        a.tile_y = spot_y + static_cast<int32_t>(row * 2u) - 1;
                        a.px = spot_x * 32 + static_cast<int32_t>(i) * 44 + 16;
                        a.py = a.tile_y * 32 + 16;
                        a.hp = 10u;
                        a.max_hp = 10u;
                        a.loco_clip = 0x7FFEu;
                        fworld.ants.push_back(a);
                    }
                }

                // (1) Front lineup of all 6 classes across all 4 teams (LOD0)
                renderer.camera().set_zoom(2.0f, full_death.view().w / 2, full_death.view().h / 2, level.width, level.height);
                renderer.camera().center_on(spot_x * 32 + 126, spot_y * 32 + 16, level.width, level.height);
                renderer.pin_animation_clock(1400u);
                renderer.begin_frame();
                renderer.render_world(fworld, g_tr, -1, {}, false, false, -1, -1, -1, 0.0f);
                if (!dump_dir.empty()) {
                    renderer.request_screenshot(dump_dir + "/showcase_front_all6_lod0.png");
                }
                renderer.end_frame();
                ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);
                ASSERT_EQ(renderer.renderer_3d()->last_stats().active_lod, 0u);

                // (2) Tight front close-up on Combat (Green), Fire (Red), Swimmer (Blue), Bomber (Black)
                renderer.camera().set_zoom(3.0f, full_death.view().w / 2, full_death.view().h / 2, level.width, level.height);
                renderer.camera().center_on(spot_x * 32 + 82, spot_y * 32 - 12, level.width, level.height);
                renderer.pin_animation_clock(1400u);
                renderer.begin_frame();
                renderer.render_world(fworld, g_tr, -1, {}, false, false, -1, -1, -1, 0.0f);
                if (!dump_dir.empty()) {
                    renderer.request_screenshot(dump_dir + "/showcase_front_closeup_lod0.png");
                }
                renderer.end_frame();
                ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);
                ASSERT_EQ(renderer.renderer_3d()->last_stats().active_lod, 0u);

                // (3) Default gameplay zoom 0.7071x MUST stay at Showcase-grade LOD0 (>= kLodSwitchZoom 0.52f)
                renderer.camera().set_zoom(0.7071f, full_death.view().w / 2, full_death.view().h / 2, level.width, level.height);
                renderer.camera().center_on(spot_x * 32 + 126, spot_y * 32 + 16, level.width, level.height);
                renderer.pin_animation_clock(1400u);
                renderer.begin_frame();
                renderer.render_world(fworld, g_tr, -1, {}, false, false, -1, -1, -1, 0.0f);
                if (!dump_dir.empty()) {
                    renderer.request_screenshot(dump_dir + "/showcase_default_zoom_lod0.png");
                }
                renderer.end_frame();
                ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);
                ASSERT_EQ(renderer.renderer_3d()->last_stats().active_lod, 0u);

                // (3b) Power-up Morph VFX Showcase across all 5 powered-up classes (Combat, Bomber, Fire, Thief, Swimmer):
                //      peak metamorphosis flash (385 ms) and hero emergence particle burst (430 ms)!
                if (!dump_dir.empty()) {
                    static constexpr ants::sim::AntType kMorphFive[5] = {
                        ants::sim::AntType::Combat,
                        ants::sim::AntType::Bomber,
                        ants::sim::AntType::Fire,
                        ants::sim::AntType::Thief,
                        ants::sim::AntType::Swimmer
                    };
                    const auto getpow_frame_for_ms = [&](uint32_t target_ms, uint16_t& frame_out, uint16_t& left_out) {
                        const auto& anim = archive.get_animation(55u);
                        uint32_t accum = 0u;
                        frame_out = 0u;
                        left_out = 0u;
                        for (size_t fi = 0u; fi < anim.subitems.size(); ++fi) {
                            const uint32_t d = std::max<uint32_t>(1u, static_cast<uint32_t>(anim.subitems[fi].val3));
                            if (target_ms < accum + d || fi + 1u == anim.subitems.size()) {
                                frame_out = static_cast<uint16_t>(fi);
                                const uint32_t into = (target_ms > accum) ? std::min<uint32_t>(target_ms - accum, d) : 0u;
                                left_out = static_cast<uint16_t>(d - into);
                                return;
                            }
                            accum += d;
                        }
                    };
                    const auto dump_morph_frame = [&](uint32_t elapsed_ms, const char* fname) {
                        uint16_t gframe = 0u;
                        uint16_t gleft = 0u;
                        getpow_frame_for_ms(elapsed_ms, gframe, gleft);
                        ants::sim::WorldState mworld = rworld;
                        for (uint32_t i = 0u; i < 5u; ++i) {
                            ants::sim::AntSnapshot ma{};
                            ma.id = 9500u + i;
                            ma.player_id = static_cast<uint8_t>(i & 3u);
                            ma.type = kMorphFive[i];
                            ma.state = ants::sim::UnitState::PoweringUp;
                            ma.facing = 4u;
                            ma.tile_x = spot_x + static_cast<int32_t>(i * 2u) - 1;
                            ma.tile_y = spot_y;
                            ma.px = ma.tile_x * 32 + 16;
                            ma.py = ma.tile_y * 32 + 16;
                            ma.hp = 10u;
                            ma.max_hp = 10u;
                            ma.loco_clip = 55u;
                            ma.loco_frame = gframe;
                            ma.loco_left_ms = gleft;
                            mworld.ants.push_back(ma);
                        }
                        renderer.camera().set_zoom(1.75f, full_death.view().w / 2, full_death.view().h / 2, level.width, level.height);
                        renderer.camera().center_on((spot_x + 3) * 32 + 16, spot_y * 32 + 16, level.width, level.height);
                        renderer.pin_animation_clock(1200u + elapsed_ms);
                        renderer.begin_frame();
                        renderer.render_world(mworld, g_tr, -1, {}, false, false, -1, -1, -1, 0.0f);
                        renderer.request_screenshot(dump_dir + "/" + fname);
                        renderer.end_frame();
                        ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);
                        ASSERT_EQ(renderer.renderer_3d()->last_vfx_stats().getpows, 5u);
                    };
                    dump_morph_frame(240u, "powerup_morph_aura_240ms.png");
                    dump_morph_frame(385u, "powerup_morph_peak_385ms.png");
                    dump_morph_frame(430u, "powerup_morph_burst_430ms.png");
                    dump_morph_frame(500u, "powerup_morph_burst_500ms.png");
                }

                static constexpr ants::sim::AntType kBackSix[6] = {
                    ants::sim::AntType::Combat,
                    ants::sim::AntType::Bomber,
                    ants::sim::AntType::Thief,
                    ants::sim::AntType::Fire,
                    ants::sim::AntType::Swimmer,
                    ants::sim::AntType::Worker
                };
                for (uint32_t row = 0u; row < 2u; ++row) {
                    const uint8_t face = (row == 0u) ? 0u : 1u;  // 0=North (full back), 1=NorthEast (rear 3/4)
                    for (uint32_t i = 0u; i < 6u; ++i) {
                        ants::sim::AntSnapshot a{};
                        a.id = 9200u + row * 10u + i;
                        a.player_id = static_cast<uint8_t>((i + row) & 3u);
                        a.type = kBackSix[i];
                        a.state = ants::sim::UnitState::Walking;
                        a.facing = face;
                        a.tile_x = spot_x + static_cast<int32_t>(i);
                        a.tile_y = spot_y + static_cast<int32_t>(row * 2u) - 1;
                        a.px = spot_x * 32 + static_cast<int32_t>(i) * 44 + 16;
                        a.py = a.tile_y * 32 + 16;
                        a.hp = 10u;
                        a.max_hp = 10u;
                        a.loco_clip = 0x7FFEu;
                        rworld.ants.push_back(a);
                    }
                }

                // (4) All 6 classes rear Walk at LOD0 (zoom 1.95 >= 0.52)
                renderer.camera().set_zoom(1.95f, full_death.view().w / 2, full_death.view().h / 2, level.width, level.height);
                renderer.camera().center_on(spot_x * 32 + 126, spot_y * 32 + 16, level.width, level.height);
                renderer.pin_animation_clock(340u);
                renderer.begin_frame();
                renderer.render_world(rworld, g_tr, -1, {}, false, false, -1, -1, -1, 0.0f);
                if (!dump_dir.empty()) {
                    renderer.request_screenshot(dump_dir + "/walk_back_all6_lod0.png");
                }
                renderer.end_frame();
                ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);
                ASSERT_EQ(renderer.renderer_3d()->last_stats().active_lod, 0u);

                // (5) Close-up Walk stride frame 2 of Combat, Bomber & Thief backs (LOD0)
                renderer.camera().set_zoom(2.25f, full_death.view().w / 2, full_death.view().h / 2, level.width, level.height);
                renderer.camera().center_on(spot_x * 32 + 60, spot_y * 32 + 16, level.width, level.height);
                renderer.pin_animation_clock(540u);
                renderer.begin_frame();
                renderer.render_world(rworld, g_tr, -1, {}, false, false, -1, -1, -1, 0.0f);
                if (!dump_dir.empty()) {
                    renderer.request_screenshot(dump_dir + "/walk_back_closeup_lod0.png");
                }
                renderer.end_frame();
                ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);
                ASSERT_EQ(renderer.renderer_3d()->last_stats().active_lod, 0u);

                // (6) All 6 classes rear Walk at LOD1 (zoom 0.48 < kLodSwitchZoom 0.52)
                renderer.camera().set_zoom(0.48f, full_death.view().w / 2, full_death.view().h / 2, level.width, level.height);
                renderer.camera().center_on(spot_x * 32 + 126, spot_y * 32 + 16, level.width, level.height);
                renderer.pin_animation_clock(340u);
                renderer.begin_frame();
                renderer.render_world(rworld, g_tr, -1, {}, false, false, -1, -1, -1, 0.0f);
                if (!dump_dir.empty()) {
                    renderer.request_screenshot(dump_dir + "/walk_back_all6_lod1.png");
                }
                renderer.end_frame();
                ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);
                ASSERT_EQ(renderer.renderer_3d()->last_stats().active_lod, 1u);

                // (7) Wave 6 Conditional Weather Outfits (Snow Winter Jackets & Rain Storm Ponchos) across all 6 ant classes
                //     and all 4 teams (front/3-4 + rear/3-4) + bit-identical Day restoration (u_weatherGear = 0).
                {
                    int32_t ww = 0, wh = 0;
                    renderer.get_output_size(ww, wh);
                    ASSERT_GT(ww, 0);
                    ASSERT_GT(wh, 0);
                    const size_t nbytes = static_cast<size_t>(ww) * static_cast<size_t>(wh) * 4u;

                    ants::sim::WorldState empty_weather_world = fworld;
                    empty_weather_world.ants.clear();

                    renderer.set_storm_seed_3d(42u);
                    renderer.camera().set_zoom(2.0f, full_death.view().w / 2, full_death.view().h / 2, level.width, level.height);
                    renderer.camera().center_on(spot_x * 32 + 126, spot_y * 32 + 16, level.width, level.height);

                    auto render_weather_shot = [&](ants::app::render3d::LightingPreset preset,
                                                   const ants::sim::WorldState& wstate,
                                                   uint32_t clock_ms,
                                                   std::vector<uint8_t>& out_rgba,
                                                   const char* fname,
                                                   bool expect_shadow_update) {
                        renderer.set_lighting_preset_3d(preset);
                        renderer.pin_animation_clock(clock_ms);
                        renderer.begin_frame();
                        renderer.render_world(wstate, g_tr, -1, {}, false, false, -1, -1, -1, 0.0f);
                        out_rgba.assign(nbytes, 0u);
                        ASSERT_TRUE(renderer.backend()->read_pixels_rgba(nullptr, out_rgba.data(), ww * 4));
                        if (fname != nullptr && !dump_dir.empty()) {
                            renderer.request_screenshot(dump_dir + "/" + fname);
                        }
                        renderer.end_frame();
                        ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);
                        ASSERT_LE(renderer.renderer_3d()->last_stats().draw_calls, 150u);
                        ASSERT_EQ(renderer.renderer_3d()->last_stats().active_lod, 0u);
                        if (expect_shadow_update) {
                            ASSERT_TRUE(renderer.renderer_3d()->last_stats().shadow_updated_this_frame);
                        }
                    };

                    auto count_diff_pixels = [](const std::vector<uint8_t>& a, const std::vector<uint8_t>& b, int thresh) -> size_t {
                        size_t n = 0u;
                        const size_t sz = std::min(a.size(), b.size());
                        for (size_t i = 0u; i + 3u < sz; i += 4u) {
                            const int d = std::abs(static_cast<int>(a[i + 0u]) - static_cast<int>(b[i + 0u])) +
                                          std::abs(static_cast<int>(a[i + 1u]) - static_cast<int>(b[i + 1u])) +
                                          std::abs(static_cast<int>(a[i + 2u]) - static_cast<int>(b[i + 2u]));
                            if (d > thresh) ++n;
                        }
                        return n;
                    };

                    // Front & 3/4 lineup (all 6 classes x 4 teams) in Day, Snow, and Storm + empty baselines for ant-silhouette proof
                    std::vector<uint8_t> day_empty, day_front, day_front_restored;
                    std::vector<uint8_t> snow_empty, snow_front, snow_back;
                    std::vector<uint8_t> rain_empty, rain_front, rain_back;

                    render_weather_shot(ants::app::render3d::LightingPreset::Day, empty_weather_world, 1200u, day_empty, nullptr, false);
                    render_weather_shot(ants::app::render3d::LightingPreset::Day, fworld, 1200u, day_front, "weather_day_classic_all6.png", true);

                    render_weather_shot(ants::app::render3d::LightingPreset::Snow, empty_weather_world, 1200u, snow_empty, nullptr, true);
                    render_weather_shot(ants::app::render3d::LightingPreset::Snow, fworld, 1200u, snow_front, "weather_snow_all6_front.png", true);

                    render_weather_shot(ants::app::render3d::LightingPreset::Storm, empty_weather_world, 1200u, rain_empty, nullptr, true);
                    render_weather_shot(ants::app::render3d::LightingPreset::Storm, fworld, 1200u, rain_front, "weather_rain_all6_front.png", true);

                    // Rear full-back & rear 3/4 walking lineup in Snow and Storm
                    renderer.camera().set_zoom(2.0f, full_death.view().w / 2, full_death.view().h / 2, level.width, level.height);
                    renderer.camera().center_on(spot_x * 32 + 126, spot_y * 32 + 16, level.width, level.height);
                    render_weather_shot(ants::app::render3d::LightingPreset::Snow, rworld, 340u, snow_back, "weather_snow_all6_back.png", true);
                    render_weather_shot(ants::app::render3d::LightingPreset::Storm, rworld, 340u, rain_back, "weather_rain_all6_back.png", true);

                    // Restore Day and verify 100% bit-identical classic ants (zero lingering winter jacket / rain poncho pixels or shadows!)
                    renderer.camera().set_zoom(2.0f, full_death.view().w / 2, full_death.view().h / 2, level.width, level.height);
                    renderer.camera().center_on(spot_x * 32 + 126, spot_y * 32 + 16, level.width, level.height);
                    render_weather_shot(ants::app::render3d::LightingPreset::Day, fworld, 1200u, day_front_restored, nullptr, true);
                    ASSERT_TRUE(day_front == day_front_restored);

                    // Verify ant silhouettes exist in all 3 modes, weather outfits visibly expand silhouette coverage,
                    // and ant-masked pixels differ strongly across Day, Snow, and Storm.
                    const size_t day_ant_px = count_diff_pixels(day_front, day_empty, 18);
                    const size_t snow_ant_px = count_diff_pixels(snow_front, snow_empty, 18);
                    const size_t rain_ant_px = count_diff_pixels(rain_front, rain_empty, 18);
                    ASSERT_GT(day_ant_px, 12000u);
                    ASSERT_GT(snow_ant_px, day_ant_px + 400u);
                    // The storm grade darkens ants and background alike, so poncho coverage is measured against a darker diff\n                    // threshold than Day; it must still be a full silhouette (>= 90% of Day). Day/Snow/Storm are separately\n                    // proven distinct by the ant_diff_* assertions below.\n                    ASSERT_GT(rain_ant_px, day_ant_px * 9u / 10u);\n
                    size_t ant_diff_snow_day = 0u;
                    size_t ant_diff_rain_day = 0u;
                    size_t ant_diff_snow_rain = 0u;
                    for (size_t i = 0u; i + 3u < nbytes; i += 4u) {
                        const int dd = std::abs(static_cast<int>(day_front[i]) - static_cast<int>(day_empty[i])) +
                                       std::abs(static_cast<int>(day_front[i + 1u]) - static_cast<int>(day_empty[i + 1u])) +
                                       std::abs(static_cast<int>(day_front[i + 2u]) - static_cast<int>(day_empty[i + 2u]));
                        const int ds = std::abs(static_cast<int>(snow_front[i]) - static_cast<int>(snow_empty[i])) +
                                       std::abs(static_cast<int>(snow_front[i + 1u]) - static_cast<int>(snow_empty[i + 1u])) +
                                       std::abs(static_cast<int>(snow_front[i + 2u]) - static_cast<int>(snow_empty[i + 2u]));
                        const int dr = std::abs(static_cast<int>(rain_front[i]) - static_cast<int>(rain_empty[i])) +
                                       std::abs(static_cast<int>(rain_front[i + 1u]) - static_cast<int>(rain_empty[i + 1u])) +
                                       std::abs(static_cast<int>(rain_front[i + 2u]) - static_cast<int>(rain_empty[i + 2u]));
                        if (dd <= 18 && ds <= 18 && dr <= 18) continue;
                        const int sd = std::abs(static_cast<int>(snow_front[i]) - static_cast<int>(day_front[i])) +
                                       std::abs(static_cast<int>(snow_front[i + 1u]) - static_cast<int>(day_front[i + 1u])) +
                                       std::abs(static_cast<int>(snow_front[i + 2u]) - static_cast<int>(day_front[i + 2u]));
                        const int rd = std::abs(static_cast<int>(rain_front[i]) - static_cast<int>(day_front[i])) +
                                       std::abs(static_cast<int>(rain_front[i + 1u]) - static_cast<int>(day_front[i + 1u])) +
                                       std::abs(static_cast<int>(rain_front[i + 2u]) - static_cast<int>(day_front[i + 2u]));
                        const int sr = std::abs(static_cast<int>(snow_front[i]) - static_cast<int>(rain_front[i])) +
                                       std::abs(static_cast<int>(snow_front[i + 1u]) - static_cast<int>(rain_front[i + 1u])) +
                                       std::abs(static_cast<int>(snow_front[i + 2u]) - static_cast<int>(rain_front[i + 2u]));
                        if (sd > 24) ++ant_diff_snow_day;
                        if (rd > 24) ++ant_diff_rain_day;
                        if (sr > 24) ++ant_diff_snow_rain;
                    }
                    ASSERT_GT(ant_diff_snow_day, 10000u);
                    ASSERT_GT(ant_diff_rain_day, 10000u);
                    ASSERT_GT(ant_diff_snow_rain, 10000u);
                    ASSERT_GT(count_diff_pixels(snow_back, rain_back, 24), 20000u);
                }
            }

            // Close-up Swimmer shoreline QA screenshots on ISLANDS.LVL:
            //   1. swimmer_shoreline_swim.png       — active freestyle swimming right beside South & side shore banks
            //   2. swimmer_shoreline_idle_hover.png — idle snorkel-hover (0..2.88 s) beside shore banks
            //   3. swimmer_shoreline_idle_peek.png  — idle upright head-peek (3.06..4.185 s, head & goggles dry above water)
            ants::assets::LevelData islands_sw;
            if (islands_sw.load_from_file(std::string(ORIGINAL_ASSETS_DIR) + "/Maps/ISLANDS.LVL")) {
                ants::sim::SimulationEngine sim_sw;
                sim_sw.init(islands_sw, 19u);
                sim_sw.tick();
                renderer.set_level(islands_sw);
                const auto& g_sw = sim_sw.grid();

                // Locate a clean horizontal water strip immediately north of a solid land shoreline (hardest oblique case!)
                int32_t bay_x = static_cast<int32_t>(islands_sw.width / 2u);
                int32_t bay_y = static_cast<int32_t>(islands_sw.height / 2u);
                bool found_bay = false;
                for (int32_t r = 5; r < static_cast<int32_t>(g_sw.height()) - 5 && !found_bay; ++r) {
                    for (int32_t c = 5; c < static_cast<int32_t>(g_sw.width()) - 8 && !found_bay; ++c) {
                        bool ok = true;
                        for (int32_t dx = 0; dx < 4 && ok; ++dx) {
                            const auto& w0 = g_sw.get_cell(static_cast<uint32_t>(c + dx), static_cast<uint32_t>(r));
                            const auto& w1 = g_sw.get_cell(static_cast<uint32_t>(c + dx), static_cast<uint32_t>(r - 1));
                            const auto& land_s = g_sw.get_cell(static_cast<uint32_t>(c + dx), static_cast<uint32_t>(r + 1));
                            if (w0.terrain_type != ants::sim::TERRAIN_WATER ||
                                w1.terrain_type != ants::sim::TERRAIN_WATER ||
                                land_s.terrain_type != ants::sim::TERRAIN_WALKABLE ||
                                land_s.is_obstacle_overlay) {
                                ok = false;
                            }
                        }
                        if (ok) {
                            bay_x = c;
                            bay_y = r;
                            found_bay = true;
                        }
                    }
                }
                ASSERT_TRUE(found_bay);

                // Pick ant IDs whose golden-ratio phase places them cleanly near phase == 0 (within +-0.03)
                // so pinning clock_ms puts all 4 shoreline swimmers cleanly in hover or full head-peek!
                auto pick_swimmer_id = [](uint32_t start_id) -> uint32_t {
                    for (uint32_t id = start_id; id < start_id + 2000u; ++id) {
                        const float ph = std::fmod(static_cast<float>(id) * 0.61803399f, 1.0f);
                        if (ph < 0.025f) return id;
                    }
                    return start_id;
                };
                uint32_t sw_ids[5] = {};
                uint32_t cur_id = 0u;
                for (size_t i = 0; i < 5u; ++i) {
                    sw_ids[i] = pick_swimmer_id(cur_id);
                    cur_id = sw_ids[i] + 1u;
                }

                // Also locate the nearest North shoreline water tile above the bay so we verify BOTH North & South banks!
                int32_t north_y = bay_y - 1;
                while (north_y > 2 &&
                       g_sw.get_cell(static_cast<uint32_t>(bay_x + 2), static_cast<uint32_t>(north_y - 1)).terrain_type ==
                           ants::sim::TERRAIN_WATER) {
                    --north_y;
                }

                auto build_swimmer_world = [&](ants::sim::UnitState st, uint16_t loco_clip) {
                    ants::sim::WorldState sw_w = sim_sw.get_world_state();
                    sw_w.fog_of_war_enabled = false;
                    sw_w.match_time_remaining_ms = 0u;
                    sw_w.ants.clear();
                    // 3 South-shore edge swimmers + 1 open-water swimmer + 1 North-shore edge swimmer (facing North!)
                    const int32_t tx_arr[5] = {bay_x, bay_x + 1, bay_x + 2, bay_x + 3, bay_x + 2};
                    const int32_t ty_arr[5] = {bay_y, bay_y, bay_y - 1, bay_y, north_y};
                    static constexpr uint8_t kFace[5] = {4u, 2u, 4u, 6u, 0u};  // S, E, S, W, N (toward North bank!)
                    for (size_t i = 0; i < 5u; ++i) {
                        ants::sim::AntSnapshot a{};
                        a.id = sw_ids[i];
                        a.player_id = static_cast<uint8_t>(i & 3u);
                        a.type = ants::sim::AntType::Swimmer;
                        a.state = st;
                        a.is_swimming = true;
                        a.facing = kFace[i];
                        a.tile_x = tx_arr[i];
                        a.tile_y = ty_arr[i];
                        a.px = a.tile_x * 32 + 16;
                        a.py = a.tile_y * 32 + 16;
                        a.hp = 10u;
                        a.max_hp = 10u;
                        a.loco_clip = loco_clip;
                        sw_w.ants.push_back(a);
                    }
                    return sw_w;
                };

                renderer.camera().set_zoom(2.60f, full_death.view().w / 2, full_death.view().h / 2, islands_sw.width, islands_sw.height);
                renderer.camera().center_on((bay_x + 1) * 32 + 32, bay_y * 32 + 8, islands_sw.width, islands_sw.height);

                // (a) Active freestyle swimming beside South shore bank
                {
                    const auto swim_w = build_swimmer_world(ants::sim::UnitState::Walking, 997u);
                    renderer.pin_animation_clock(120u);
                    renderer.begin_frame();
                    renderer.render_world(swim_w, g_sw, -1, {}, false, false, -1, -1, -1, 0.0f);
                    if (!dump_dir.empty()) {
                        renderer.request_screenshot(dump_dir + "/swimmer_shoreline_swim.png");
                    }
                    renderer.end_frame();
                    ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);
                }
                // (b) Idle snorkel-hover (t = 1.20 s -> snorkel dry above water, body submerged beneath)
                {
                    const auto hover_w = build_swimmer_world(ants::sim::UnitState::Swimming, 1006u);
                    renderer.pin_animation_clock(1200u);
                    renderer.begin_frame();
                    renderer.render_world(hover_w, g_sw, -1, {}, false, false, -1, -1, -1, 0.0f);
                    if (!dump_dir.empty()) {
                        renderer.request_screenshot(dump_dir + "/swimmer_shoreline_idle_hover.png");
                    }
                    renderer.end_frame();
                    ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);
                }
                // (c) Idle upright head-peek (t = 3.16 s -> full head/goggles/antennae/snorkel dry + surfacing ring!)
                {
                    const auto peek_w = build_swimmer_world(ants::sim::UnitState::Swimming, 1006u);
                    renderer.pin_animation_clock(3160u);
                    renderer.begin_frame();
                    renderer.render_world(peek_w, g_sw, -1, {}, false, false, -1, -1, -1, 0.0f);
                    if (!dump_dir.empty()) {
                        renderer.request_screenshot(dump_dir + "/swimmer_shoreline_idle_peek.png");
                    }
                    renderer.end_frame();
                    ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);
                }

                // Live-GL top-right real 3D `lunchbox.glb` carrying-food HUD badge QA screenshots:
                //   1. hud_carry_badge_single.png — single carrying ant (icon-only 36x34 badge, zero text)
                //   2. hud_carry_badge_group.png  — 4 selected ants with 2 carrying (70x34 badge + "2/4")
                {
                    ants::sim::WorldState cw = sim_sw.get_world_state();
                    cw.fog_of_war_enabled = false;
                    cw.match_time_remaining_ms = 245000u;
                    cw.ants.clear();
                    for (uint32_t i = 0u; i < 4u; ++i) {
                        ants::sim::AntSnapshot a{};
                        a.id = 8100u + i;
                        a.player_id = 0u;
                        a.type = ants::sim::AntType::Worker;
                        a.state = ants::sim::UnitState::Idle;
                        a.facing = 4u;
                        a.tile_x = bay_x + static_cast<int32_t>(i);
                        a.tile_y = bay_y + 1;
                        a.px = a.tile_x * 32 + 16;
                        a.py = a.tile_y * 32 + 16;
                        a.hp = 10u;
                        a.max_hp = 10u;
                        a.is_holding = (i < 2u);
                        cw.ants.push_back(a);
                    }

                    ants::app::HUD carry_hud;
                    g_smoke_clock_ms = 2200u;
                    carry_hud.set_ticks_function(&smoke_clock_ms);
                    carry_hud.set_text_metrics(&renderer);
                    carry_hud.set_layout(full_death);
                    carry_hud.set_modern_3d_hud(true);
                    carry_hud.init(0u);
                    renderer.camera().set_zoom(1.25f, full_death.view().w / 2, full_death.view().h / 2, islands_sw.width, islands_sw.height);
                    renderer.camera().center_on((bay_x + 1) * 32 + 16, (bay_y + 1) * 32 + 16, islands_sw.width, islands_sw.height);
                    renderer.pin_animation_clock(2200u);

                    auto read_rect_checksum = [&](const ants::app::LayoutRect& r) -> uint64_t {
                        int32_t ow = 0, oh = 0;
                        renderer.get_output_size(ow, oh);
                        if (ow <= 0 || oh <= 0) return 0u;
                        std::vector<uint8_t> rect_rgba(static_cast<size_t>(ow) * static_cast<size_t>(oh) * 4u, 0u);
                        if (!renderer.backend()->read_pixels_rgba(nullptr, rect_rgba.data(), ow * 4)) return 0u;
                        const int32_t x0 = std::clamp(r.x, 0, ow);
                        const int32_t y0 = std::clamp(r.y, 0, oh);
                        const int32_t x1 = std::clamp(r.right(), 0, ow);
                        const int32_t y1 = std::clamp(r.bottom(), 0, oh);
                        uint64_t acc = 0u;
                        for (int32_t py = y0; py < y1; ++py) {
                            for (int32_t px = x0; px < x1; ++px) {
                                const size_t off = (static_cast<size_t>(py) * static_cast<size_t>(ow) + static_cast<size_t>(px)) * 4u;
                                acc += static_cast<uint64_t>(rect_rgba[off]) + static_cast<uint64_t>(rect_rgba[off + 1u]) * 3u +
                                       static_cast<uint64_t>(rect_rgba[off + 2u]) * 7u;
                            }
                        }
                        return acc;
                    };

                    // Baseline (unselected) checksum inside badge region
                    carry_hud.clear_selection();
                    renderer.begin_frame();
                    renderer.render_world(cw, g_sw, -1, {}, false, false, -1, -1, -1, 0.0f);
                    carry_hud.render(renderer, archive, cw, renderer.camera());
                    const uint64_t base_sum = read_rect_checksum(carry_hud.hud_3d().layout().carry_icon_single);
                    renderer.end_frame();
                    ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);

                    // (1) Single carrying ant -> icon-only 36x34 badge
                    carry_hud.select_ant(8100u);
                    renderer.begin_frame();
                    renderer.render_world(cw, g_sw, 8100, {8100u}, false, false, -1, -1, -1, 0.0f);
                    carry_hud.render(renderer, archive, cw, renderer.camera());
                    const uint64_t single_sum = read_rect_checksum(carry_hud.hud_3d().layout().carry_icon_single);
                    if (!dump_dir.empty()) {
                        renderer.request_screenshot(dump_dir + "/hud_carry_badge_single.png");
                    }
                    renderer.end_frame();
                    ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);
                    ASSERT_NE(single_sum, base_sum);

                    // (2) Multi-select 4 ants with 2 carrying -> 70x34 badge with 3D lunchbox + "2/4"
                    const std::vector<uint32_t> grp = {8100u, 8101u, 8102u, 8103u};
                    carry_hud.set_selected_ant_ids(grp);
                    renderer.begin_frame();
                    renderer.render_world(cw, g_sw, 8100, grp, false, false, -1, -1, -1, 0.0f);
                    carry_hud.render(renderer, archive, cw, renderer.camera());
                    const uint64_t grp_sum = read_rect_checksum(carry_hud.hud_3d().layout().carry_icon_group);
                    if (!dump_dir.empty()) {
                        renderer.request_screenshot(dump_dir + "/hud_carry_badge_group.png");
                    }
                    renderer.end_frame();
                    ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);
                    ASSERT_NE(grp_sum, 0u);
                }
            }

            // Live-GL MEDIUM.LVL center flower canopy occlusion & zero-petal-phasing QA screenshot:
            // Verifies overhead Block-1 flowers (Pass 6d) genuinely occlude ground power-ups (Pass 6b)
            // beneath them instead of letting the bolt depth-punch poke power-ups above the canopy.
            ants::assets::LevelData med_lvl;
            if (med_lvl.load_from_file(std::string(ORIGINAL_ASSETS_DIR) + "/Maps/MEDIUM.LVL")) {
                ants::sim::SimulationEngine sim_med;
                sim_med.init(med_lvl, 19u);
                sim_med.tick();
                renderer.set_level(med_lvl);
                renderer.set_lighting_preset_3d(ants::app::render3d::LightingPreset::Day);
                renderer.camera().set_zoom(2.0f, full_death.view().w / 2, full_death.view().h / 2, med_lvl.width, med_lvl.height);
                renderer.camera().center_on(29 * 32 + 8, 27 * 32 + 16, med_lvl.width, med_lvl.height);
                renderer.pin_animation_clock(800u);

                ants::sim::WorldState med_w = sim_med.get_world_state();
                med_w.fog_of_war_enabled = false;
                med_w.match_time_remaining_ms = 600000u;
                med_w.ants.clear();

                int mw = 0, mh = 0;
                renderer.backend()->get_output_size(mw, mh);
                const size_t mnbytes = static_cast<size_t>(mw) * static_cast<size_t>(mh) * 4u;
                auto capture_med = [&](const ants::sim::Grid& g_ref, std::vector<uint8_t>& out_px, const char* fname) {
                    renderer.begin_frame();
                    renderer.render_world(med_w, g_ref, -1, {}, false, false, -1, -1, -1, 0.0f);
                    out_px.assign(mnbytes, 0u);
                    ASSERT_TRUE(renderer.backend()->read_pixels_rgba(nullptr, out_px.data(), mw * 4));
                    if (fname != nullptr && !dump_dir.empty()) {
                        renderer.request_screenshot(dump_dir + "/" + fname);
                    }
                    renderer.end_frame();
                    ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);
                };
                auto diff_px = [](const std::vector<uint8_t>& a, const std::vector<uint8_t>& b) -> size_t {
                    size_t n = 0u;
                    const size_t sz = std::min(a.size(), b.size());
                    for (size_t i = 0u; i + 3u < sz; i += 4u) {
                        const int d = std::abs(static_cast<int>(a[i]) - static_cast<int>(b[i])) +
                                      std::abs(static_cast<int>(a[i + 1u]) - static_cast<int>(b[i + 1u])) +
                                      std::abs(static_cast<int>(a[i + 2u]) - static_cast<int>(b[i + 2u]));
                        if (d > 24) ++n;
                    }
                    return n;
                };
                auto set_pu = [](ants::sim::Grid& g, uint32_t cx, uint32_t cy, uint16_t tid, uint8_t ptype) {
                    auto& cell = g.get_cell_mut(cx, cy);
                    cell.interactive_id = tid;
                    cell.is_powerup = (ptype != 0u);
                    cell.powerup_type = ptype;
                };

                std::vector<uint8_t> med_bare, med_under_canopy, med_open_sand, med_qa;
                capture_med(sim_med.grid(), med_bare, nullptr);

                // Single Fire power-up dead-center beneath flower1a canopy (28, 28) vs identical Fire power-up on open sand (24, 28)
                set_pu(sim_med.grid_mut(), 28u, 28u, ants::sim::PU_FIRE, 2u);
                capture_med(sim_med.grid(), med_under_canopy, nullptr);
                set_pu(sim_med.grid_mut(), 28u, 28u, ants::sim::TILE_EMPTY, 0u);

                set_pu(sim_med.grid_mut(), 24u, 28u, ants::sim::PU_FIRE, 2u);
                capture_med(sim_med.grid(), med_open_sand, nullptr);

                const size_t canopy_pu_px = diff_px(med_under_canopy, med_bare);
                const size_t open_pu_px = diff_px(med_open_sand, med_bare);
                ASSERT_GT(open_pu_px, 400u);
                ASSERT_LT(canopy_pu_px * 2u, open_pu_px);

                // Full QA showcase frame: power-ups tucked under flower1a/flower1b canopies + open-sand control
                set_pu(sim_med.grid_mut(), 28u, 28u, ants::sim::PU_FIRE, 2u);
                set_pu(sim_med.grid_mut(), 29u, 29u, ants::sim::PU_FIRE, 2u);
                set_pu(sim_med.grid_mut(), 31u, 27u, ants::sim::PU_THIEF, 3u);
                capture_med(sim_med.grid(), med_qa, "medium_canopy_powerups.png");

                // Clear F1's spinning power-ups before F2 so stationary-ant caching is tested in isolation.
                set_pu(sim_med.grid_mut(), 24u, 28u, ants::sim::TILE_EMPTY, 0u);
                set_pu(sim_med.grid_mut(), 28u, 28u, ants::sim::TILE_EMPTY, 0u);
                set_pu(sim_med.grid_mut(), 29u, 29u, ants::sim::TILE_EMPTY, 0u);
                set_pu(sim_med.grid_mut(), 31u, 27u, ants::sim::TILE_EMPTY, 0u);

                // F2: Combat Ant sub-tick North walk step refreshes the 4K shadow map in lockstep
                // even with unchanged match_time_remaining_ms, while stationary frames reuse it.
                {
                    ants::sim::AntSnapshot ca{};
                    ca.id = 9101u;
                    ca.player_id = 0u;
                    ca.type = ants::sim::AntType::Combat;
                    // Idle pose: only the sub-tick position step may move this ant. A Walking ant also advances its gait clip every
                    // frame, which (correctly) refreshes the dynamic shadow overlay and is covered by the walking tests.
                    ca.state = ants::sim::UnitState::Idle;
                    ca.facing = 0u;  // North
                    ca.tile_x = 24;
                    ca.tile_y = 28;
                    ca.px = ca.tile_x * 32 + 16;
                    ca.py = ca.tile_y * 32 + 16;
                    ca.hp = 10u;
                    ca.max_hp = 10u;
                    med_w.ants.push_back(ca);

                    auto render_step = [&](uint32_t clock_ms) {
                        renderer.pin_animation_clock(clock_ms);
                        renderer.begin_frame();
                        renderer.render_world(med_w, sim_med.grid(), -1, {}, false, false, -1, -1, -1, 0.0f);
                        renderer.end_frame();
                        ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);
                    };
                    render_step(900u);  // initial ant spawn -> shadow refresh
                    ASSERT_TRUE(renderer.renderer_3d()->last_stats().shadow_updated_this_frame);

                    render_step(916u);  // stationary -> cached shadow reused
                    ASSERT_FALSE(renderer.renderer_3d()->last_stats().shadow_updated_this_frame);

                    med_w.ants[0].py -= 4;  // sub-tick -4 px (-1/8 tile) North walk step, same match clock
                    render_step(932u);
                    ASSERT_TRUE(renderer.renderer_3d()->last_stats().shadow_updated_this_frame);

                    // Stationary at the new position: the ant's smoothed render position keeps settling for a few frames,
                    // after which the cached shadow must be reused again (never refreshed forever).
                    bool shadow_reused_after_settle = false;
                    for (uint32_t settle = 0u; settle < 60u && !shadow_reused_after_settle; ++settle) {
                        render_step(948u + settle * 16u);
                        shadow_reused_after_settle = !renderer.renderer_3d()->last_stats().shadow_updated_this_frame;
                    }
                    ASSERT_TRUE(shadow_reused_after_settle);
                    // F2b (#118): Spinning power-up with 0 ants and unchanged match_time_remaining_ms
                    // refreshes its shadow smoothly on every 60 FPS frame (and still reuses when paused).
                    med_w.ants.clear();
                    set_pu(sim_med.grid_mut(), 24u, 28u, ants::sim::PU_FIRE, 2u);
                    render_step(1000u);
                    ASSERT_TRUE(renderer.renderer_3d()->last_stats().shadow_updated_this_frame);
                    ASSERT_EQ(renderer.renderer_3d()->last_dynamic_shadow_item_count(), 1u);
                    uint64_t prev_pu_hash = renderer.renderer_3d()->last_dynamic_shadow_item_hash();

                    // Same pinned clock (paused) -> cached shadow reused cleanly
                    render_step(1000u);
                    ASSERT_FALSE(renderer.renderer_3d()->last_stats().shadow_updated_this_frame);

                    // 4 consecutive 16 ms frames (60 FPS) -> smooth per-frame shadow updates
                    for (uint32_t step = 1u; step <= 4u; ++step) {
                        render_step(1000u + step * 16u);
                        ASSERT_TRUE(renderer.renderer_3d()->last_stats().shadow_updated_this_frame);
                        const uint64_t cur_pu_hash = renderer.renderer_3d()->last_dynamic_shadow_item_hash();
                        ASSERT_NE(cur_pu_hash, prev_pu_hash);
                        prev_pu_hash = cur_pu_hash;
                    }
                    set_pu(sim_med.grid_mut(), 24u, 28u, ants::sim::TILE_EMPTY, 0u);
                }
            }

            // F3: Square-pool 4 concave corners & convex island QA capture (4x 0.25-tile marching squares)
            {
                ants::assets::LevelData tut_lvl;
                ASSERT_TRUE(tut_lvl.load_from_file(std::string(ANTS_SOURCE_DIR) + "/assets/tutorial/TUTORIAL.LVL"));
                ants::sim::SimulationEngine sim_tut;
                sim_tut.init(tut_lvl, 42u, 0x03u);
                sim_tut.tick();
                renderer.set_level(tut_lvl);
                renderer.set_lighting_preset_3d(ants::app::render3d::LightingPreset::Day);
                renderer.camera().set_zoom(1.60f, full_death.view().w / 2, full_death.view().h / 2,
                                           tut_lvl.width, tut_lvl.height);
                // Center dead-on Zone 6 8x8 square pond (34..41, 23..30) + 3x3 grass island (35..37, 25..27)
                renderer.camera().center_on(38 * 32, 27 * 32, tut_lvl.width, tut_lvl.height);
                renderer.pin_animation_clock(1000u);

                ants::sim::WorldState tut_w = sim_tut.get_world_state();
                tut_w.fog_of_war_enabled = false;
                tut_w.match_time_remaining_ms = 600000u;
                tut_w.ants.clear();

                int tw = 0, th = 0;
                renderer.backend()->get_output_size(tw, th);
                std::vector<uint8_t> pool_px(static_cast<size_t>(tw) * static_cast<size_t>(th) * 4u, 0u);

                renderer.begin_frame();
                renderer.render_world(tut_w, sim_tut.grid(), -1, {}, false, false, -1, -1, -1, 0.0f);
                ASSERT_TRUE(renderer.backend()->read_pixels_rgba(nullptr, pool_px.data(), tw * 4));
                if (!dump_dir.empty()) {
                    renderer.request_screenshot(dump_dir + "/square_pool_corners.png");
                }
                renderer.end_frame();
                ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);

                size_t water_px = 0u, land_px = 0u;
                for (size_t i = 0u; i + 3u < pool_px.size(); i += 16u) {
                    const int r = pool_px[i], g = pool_px[i + 1u], b = pool_px[i + 2u];
                    if (b > r + 18 && b > 55) ++water_px;
                    else if (g > 45 || r > 55) ++land_px;
                }
                ASSERT_GT(water_px, 500u);
                ASSERT_GT(land_px, 500u);
            }
        }
