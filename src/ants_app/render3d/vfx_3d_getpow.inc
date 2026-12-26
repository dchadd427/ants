struct GetPowPalette {
    float aura[3];        // Warm-gold-blended main aura / cocoon tint
    float accent[3];      // Vibrant class-themed accent (rune ring, helix B, shockwave)
    float spark_gold[3];  // Classic warm-gold transformation sparkles
    float spark_class[3]; // Class-themed burst sparkles & 4-point star flares
    float glow[3];        // Dynamic HDR TerrainGlow color beneath the morphing ant
};

GetPowPalette getpow_palette_for(ants::sim::AntType type) noexcept {
    using ants::sim::AntType;
    switch (type) {
        case AntType::Combat:
            // Warm brass with a white-gold specular glint.
            return GetPowPalette{
                {1.00f, 0.84f, 0.28f}, {1.00f, 0.62f, 0.10f},
                {1.00f, 0.90f, 0.34f}, {1.00f, 0.98f, 0.74f}, {2.25f, 1.54f, 0.62f}
            };
        case AntType::Bomber:
            return GetPowPalette{
                {1.00f, 0.56f, 0.12f}, {1.00f, 0.34f, 0.04f},
                {1.00f, 0.72f, 0.12f}, {1.00f, 0.46f, 0.06f}, {2.18f, 0.94f, 0.18f}
            };
        case AntType::Fire:
            // Bright solar orange-gold + crimson ember sparks
            return GetPowPalette{
                {1.00f, 0.74f, 0.22f},
                {1.00f, 0.40f, 0.08f},
                {1.00f, 0.84f, 0.24f},
                {1.00f, 0.24f, 0.08f},
                {2.35f, 1.26f, 0.26f}
            };
        case AntType::Thief:
            return GetPowPalette{
                {0.49f, 0.25f, 0.82f}, {0.34f, 0.09f, 0.64f},
                {0.66f, 0.45f, 0.96f}, {0.44f, 0.16f, 0.86f}, {0.68f, 0.19f, 1.28f}
            };
        case AntType::Swimmer:
            // Vivid aqua-cyan + sunlit gold shimmer
            return GetPowPalette{
                {0.48f, 0.94f, 0.96f},
                {0.16f, 0.88f, 1.00f},
                {1.00f, 0.90f, 0.34f},
                {0.24f, 0.92f, 1.00f},
                {1.06f, 1.94f, 2.18f}
            };
        case AntType::Worker:
        default:
            // Radiant golden-white
            return GetPowPalette{
                {1.00f, 0.92f, 0.56f},
                {1.00f, 0.84f, 0.30f},
                {1.00f, 0.92f, 0.42f},
                {1.00f, 0.97f, 0.82f},
                {2.18f, 1.88f, 0.88f}
            };
    }
}

void emit_getpow_cocoon(const SceneAnt& ant, float x, float z, int32_t quality, VfxFrameData& out) {
    const float u = clamp01(static_cast<float>(ant.clip_elapsed_ms) / static_cast<float>(kGetPowDurationMs));
    // Smooth zero at exact start (u == 0) and exact end (u >= 1) — zero abrupt pop-in or cutoff!
    if (u <= 0.001f || u >= 1.0f) return;

    const int32_t q = std::clamp(quality, 0, 2);
    const GetPowPalette pal = getpow_palette_for(ant.type);

    // Anchor directly beneath the 3D ant model's feet and track its heroic vertical morph lift.
    const float cx = x;
    const float cz = z + UnitsRenderer3D::kGroundAnchorZOffset;
    const float lift_y = 0.14f * std::sin(kPi * u);
    const float body_y = 0.62f + lift_y;

    // ------------------------------------------------------------------------
    // Phase 1 — Rising Glowing Morph Aura (u in [0.00, 0.52], brisk fade by 0.68 so emerged ant is crisp!)
    // ------------------------------------------------------------------------
    const float aura_in = smooth01(u / 0.14f);
    const float charge = smooth01(u / 0.50f);
    const float aura_out = 1.0f - smooth01((u - 0.48f) / 0.22f);
    const float aura_env = aura_in * aura_out;
    const float charge_int = aura_env * (0.38f + 0.62f * charge);

    // Crisp asymmetric metamorphosis flash envelope over u in [0.42, 0.58], peaking sharply at u = 0.50 (385 ms!)
    float flash_env = 0.0f;
    if (u > 0.42f && u < 0.58f) {
        flash_env = (u <= 0.50f)
            ? smooth01((u - 0.42f) / 0.08f)
            : (1.0f - smooth01((u - 0.50f) / 0.08f));
    }

    if (charge_int > 0.01f) {
        // 1A. Expanding rotating ground rune halo ring beneath the spinning ant (balanced alpha: no white-out!)
        const float ring_r = lerpf(0.38f, 0.88f, std::pow(charge, 0.75f)) +
                             smooth01((u - 0.50f) / 0.24f) * 0.08f + flash_env * 0.06f;
        const float ring_a = clamp01(charge_int * 0.44f + flash_env * 0.10f);
        out.additive_discs.push_back(VfxGroundDisc3D{
            cx, 0.026f, cz, ring_r,
            u, u * kTwoPi * 1.15f, lerpf(0.13f, 0.09f, charge), hash01(ant.id + 7u),
            lerpf(pal.accent[0], pal.spark_gold[0], 0.25f),
            lerpf(pal.accent[1], pal.spark_gold[1], 0.25f),
            lerpf(pal.accent[2], pal.spark_gold[2], 0.25f),
            ring_a,
            3.0f, 0.0f, 0.0f, 0.0f
        });

        // Subtle warm-class inner floor glow (Medium / High)
        if (q >= 1) {
            out.additive_discs.push_back(VfxGroundDisc3D{
                cx, 0.024f, cz, lerpf(0.26f, 0.64f, charge) + flash_env * 0.06f,
                u, -u * 3.2f, 0.12f, hash01(ant.id + 11u),
                pal.aura[0], pal.aura[1], pal.aura[2], clamp01(charge_int * 0.20f + flash_env * 0.06f),
                5.0f, 0.0f, 0.0f, 0.0f
            });
        }

        // 1B. Vertical luminous morphing helical ribbon cocoon wrapping the ant
        const float cocoon_w = lerpf(0.34f, 0.50f, charge) + flash_env * 0.08f;
        const float cocoon_aspect = 1.72f + flash_env * 0.18f;
        const float cocoon_a = clamp01(charge_int * 0.44f + flash_env * 0.10f);
        out.additive_billboards.push_back(VfxBillboard3D{
            cx, body_y + 0.06f, cz, cocoon_w,
            u, cocoon_aspect, 0.0f, hash01(ant.id + 13u),
            lerpf(pal.aura[0], pal.accent[0], 0.35f),
            lerpf(pal.aura[1], pal.accent[1], 0.35f),
            lerpf(pal.aura[2], pal.accent[2], 0.35f),
            cocoon_a,
            4.0f, clamp01(charge * 0.65f + flash_env * 0.35f), 0.0f, 0.0f
        });

        // Delicate translucent rim aura veil (orthographic camera-ward depth bias so ant glows cleanly from within)
        if (q >= 1) {
            constexpr float kVeilBias = 0.36f;
            const float veil_a = clamp01(charge_int * 0.20f);
            if (veil_a > 0.01f) {
                out.additive_billboards.push_back(VfxBillboard3D{
                    cx, (body_y + 0.04f) + kVeilBias * kSinTheta, cz + kVeilBias * kCosTheta,
                    lerpf(0.34f, 0.56f, charge),
                    u, 1.32f, 0.0f, hash01(ant.id + 17u),
                    lerpf(pal.aura[0], pal.accent[0], 0.42f),
                    lerpf(pal.aura[1], pal.accent[1], 0.42f),
                    lerpf(pal.aura[2], pal.accent[2], 0.42f),
                    veil_a,
                    4.0f, charge * 0.55f, 1.0f, 0.0f
                });
            }
        }
    }

    // 1C. Twin counter-rotating 3D helical light ribbons / rising energy orbs spiraling cleanly around the ant
    const float helix_env = smooth01(u / 0.10f) * (1.0f - smooth01((u - 0.48f) / 0.20f));
    if (helix_env > 0.01f) {
        const int per_strand = (q == 0) ? 3 : ((q == 1) ? 5 : 6);
        const float r_base = lerpf(0.66f, 0.44f, charge) + smooth01((u - 0.48f) / 0.20f) * 0.26f;
        for (int s = 0; s < 2; ++s) {
            const float dir = (s == 0) ? 1.0f : -1.0f;
            const float* scol = (s == 0) ? pal.spark_gold : pal.accent;
            for (int k = 0; k < per_strand; ++k) {
                const float frac = static_cast<float>(k) / static_cast<float>(per_strand);
                const float h_prog = std::fmod(u * 1.95f + frac + static_cast<float>(s) * 0.17f, 1.0f);
                const float h_fade = std::sin(h_prog * kPi);
                const float orb_a = helix_env * h_fade * (0.54f + 0.20f * charge);
                if (orb_a < 0.015f) continue;

                const float waist = 0.88f + 0.22f * h_fade;
                const float rad = r_base * waist;
                const float ang = dir * (h_prog * kTwoPi * 1.45f + u * kTwoPi * 2.10f) + static_cast<float>(s) * kPi;
                const float px = cx + std::cos(ang) * rad;
                const float py = 0.08f + lift_y + h_prog * 1.32f;
                const float pz = cz + std::sin(ang) * rad;
                const uint32_t hseed = ant.id * 29u + static_cast<uint32_t>(s * 31 + k * 7);

                if ((k & 1) == 0) {
                    // Glowing rising energy orb / mini 4-point sparkle
                    out.additive_billboards.push_back(VfxBillboard3D{
                        px, py, pz, (0.125f + 0.035f * charge) * (0.60f + 0.45f * h_fade),
                        u, 1.0f, dir * u * 5.2f + frac * kTwoPi, hash01(hseed),
                        scol[0], scol[1], scol[2], clamp01(orb_a),
                        2.0f, 4.0f, 0.68f, 0.0f
                    });
                } else {
                    // Velocity-aligned helical light ribbon streak tangent to the rising 3D spiral
                    const float vx = -std::sin(ang) * rad * dir * 8.5f;
                    const float vy = 2.6f;
                    const float vz = std::cos(ang) * rad * dir * 8.5f;
                    const float vel_r = vx;
                    const float vel_u = vy * kCosTheta - vz * kSinTheta;
                    const float spin = std::atan2(-vel_r, vel_u);
                    out.additive_billboards.push_back(VfxBillboard3D{
                        px, py, pz, (0.095f + 0.025f * charge) * (0.55f + 0.45f * h_fade),
                        u, 2.25f, spin, hash01(hseed),
                        scol[0], scol[1], scol[2], clamp01(orb_a * 0.88f),
                        3.0f, 0.0f, 0.0f, 0.0f
                    });
                }
            }
        }
    }

    // ------------------------------------------------------------------------
    // Phase 2 — Peak Morph Flash (u in [0.42, 0.58], crisp diamond burst at u = 0.50!)
    //           + Expanding Horizontal Energy Shockwave Ring (u in [0.48, 0.92])
    // ------------------------------------------------------------------------
    if (flash_env > 0.01f) {
        // Orthographic camera-ward depth bias (+0.44 along kViewDir = zero screen-space drift)
        // so the crisp metamorphosis starburst sits cleanly over the exact class-swap frame without clipping white!
        constexpr float kFlashBias = 0.44f;
        const float fx = cx;
        const float fy = (body_y + 0.08f) + kFlashBias * kSinTheta;
        const float fz = cz + kFlashBias * kCosTheta;

        // 2A. Vivid class-colored translucent rim metamorphosis shell
        out.additive_billboards.push_back(VfxBillboard3D{
            fx, fy, fz, lerpf(0.36f, 0.68f, flash_env),
            u, 1.12f, 0.0f, hash01(ant.id + 19u),
            lerpf(pal.aura[0], pal.accent[0], 0.45f),
            lerpf(pal.aura[1], pal.accent[1], 0.45f),
            lerpf(pal.aura[2], pal.accent[2], 0.45f),
            clamp01(flash_env * 0.28f),
            4.0f, flash_env, 1.0f, 0.0f
        });

        // 2B. Crisp golden-class 8-ray metamorphosis starburst
        out.additive_billboards.push_back(VfxBillboard3D{
            fx, fy, fz, lerpf(0.26f, 0.68f, std::pow(flash_env, 0.75f)),
            u, 1.0f, (u - 0.50f) * 3.8f + hash01(ant.id + 23u) * kTwoPi, hash01(ant.id + 29u),
            lerpf(pal.spark_gold[0], 1.00f, 0.45f),
            lerpf(pal.spark_gold[1], 0.96f, 0.45f),
            lerpf(pal.spark_gold[2], 0.72f, 0.45f),
            clamp01(flash_env * 0.56f),
            2.0f, 8.0f, 0.74f, 0.0f
        });

        // 2C. Long needle-sharp 4-point diamond hero cross-flare right at the swap instant (Medium / High)
        if (q >= 1) {
            const float cross_a = flash_env * flash_env * 0.64f;
            if (cross_a > 0.015f) {
                out.additive_billboards.push_back(VfxBillboard3D{
                    fx, fy, fz, lerpf(0.40f, 1.12f, flash_env),
                    u, 1.0f, (u - 0.50f) * 1.6f, hash01(ant.id + 31u),
                    lerpf(1.00f, pal.accent[0], 0.35f),
                    lerpf(0.98f, pal.accent[1], 0.35f),
                    lerpf(0.88f, pal.accent[2], 0.35f),
                    clamp01(cross_a),
                    2.0f, 4.0f, 0.94f, 0.0f
                });
            }
        }
    }

    // 2D. Crisp expanding horizontal energy shockwave ring pulsing along the ground (u in [0.48, 0.92])
    if (u > 0.48f && u < 0.92f) {
        const float sw_u = clamp01((u - 0.48f) / 0.44f);
        const float sw_a = smooth01(sw_u / 0.08f) * std::pow(1.0f - smooth01((sw_u - 0.16f) / 0.84f), 1.25f);
        if (sw_a > 0.015f) {
            out.additive_discs.push_back(VfxGroundDisc3D{
                cx, 0.036f, cz, lerpf(0.46f, 1.72f, std::pow(sw_u, 0.55f)),
                sw_u, -sw_u * 1.8f, lerpf(0.11f, 0.045f, sw_u), hash01(ant.id + 37u),
                lerpf(pal.accent[0], pal.spark_gold[0], 0.22f),
                lerpf(pal.accent[1], pal.spark_gold[1], 0.22f),
                lerpf(pal.accent[2], pal.spark_gold[2], 0.22f),
                clamp01(sw_a * 0.68f),
                5.0f, 1.0f, 0.0f, 0.0f
            });
        }
        // Secondary inner golden harmonic pulse ring (Medium / High)
        if (q >= 1 && u > 0.51f && u < 0.88f) {
            const float sw2_u = clamp01((u - 0.51f) / 0.37f);
            const float sw2_a = smooth01(sw2_u / 0.10f) * std::pow(1.0f - smooth01((sw2_u - 0.16f) / 0.84f), 1.30f);
            if (sw2_a > 0.015f) {
                out.additive_discs.push_back(VfxGroundDisc3D{
                    cx, 0.034f, cz, lerpf(0.30f, 1.24f, std::pow(sw2_u, 0.62f)),
                    sw2_u, sw2_u * 2.2f, lerpf(0.095f, 0.045f, sw2_u), hash01(ant.id + 41u),
                    pal.spark_gold[0], pal.spark_gold[1], pal.spark_gold[2],
                    clamp01(sw2_a * 0.42f),
                    5.0f, 1.0f, 0.0f, 0.0f
                });
            }
        }
    }

    // ------------------------------------------------------------------------
    // Phase 3 — Celebratory Particle Burst (u in [0.46, 1.00], wide sparkling bloom fading smoothly to 0)
    // ------------------------------------------------------------------------
    if (u > 0.46f) {
        const int burst_count = (q == 0) ? 12 : ((q == 1) ? 16 : 20);
        const uint32_t bseed = ant.id * 131u + 0x507Au;
        const float clip_sec = static_cast<float>(kGetPowDurationMs) * 0.001f;

        for (int i = 0; i < burst_count; ++i) {
            const uint32_t ps = bseed + static_cast<uint32_t>(i) * 29u;
            const float delay = hash01(ps + 1u) * 0.030f;
            const float start_u = 0.46f + delay;
            if (u <= start_u) continue;
            const float span_u = std::max(0.18f, 1.0f - start_u);
            const float bu = clamp01((u - start_u) / span_u);
            if (bu >= 1.0f) continue;

            const float env = smooth01(bu / 0.08f) * std::pow(1.0f - smooth01((bu - 0.34f) / 0.66f), 1.30f);
            if (env < 0.015f) continue;

            const float h2 = hash01(ps + 2u);
            const float h3 = hash01(ps + 3u);
            const float h4 = hash01(ps + 4u);
            const float h5 = hash01(ps + 5u);
            const float h6 = hash01(ps + 6u);

            const float sector = kTwoPi / static_cast<float>(burst_count);
            const float ang = static_cast<float>(i) * sector + (h2 - 0.5f) * sector * 0.60f;
            using ants::sim::AntType;
            const int pkind = ant.type == AntType::Bomber ? 1 :
                              ant.type == AntType::Combat ? 0 : i % 3;  // 0: 4-point star flare, 1: tapered spark streak, 2: fluttering mote

            float spd_h = 2.45f + 1.45f * h3;
            float spd_y = 2.40f + 1.55f * h4;
            float grav = 3.4f;
            float drag = 2.5f;
            if (pkind == 1) {
                spd_h = 3.15f + 1.85f * h3;
                spd_y = 2.75f + 1.65f * h4;
                grav = 4.8f;
                drag = 2.2f;
            } else if (pkind == 2) {
                spd_h = 1.85f + 1.25f * h3;
                spd_y = 1.90f + 1.25f * h4;
                grav = 2.1f;
                drag = 3.1f;
            }

            if (ant.type == AntType::Swimmer) {
                grav = 25.0f;
                spd_y = 2.8f + h4 * 1.6f;
            }
            const float dt = bu * span_u * clip_sec;
            const float drag_t = (1.0f - std::exp(-dt * drag)) / drag;
            const float drag_v = std::exp(-dt * drag);
            const float flutter_phase = dt * (9.5f + 5.5f * h5) + h6 * kTwoPi;
            const float flutter_amp = (pkind == 2 ? 0.060f : 0.025f) * smooth01(bu / 0.25f);
            const float fl_x = std::cos(flutter_phase) * flutter_amp;
            const float fl_z = std::sin(flutter_phase * 0.85f) * flutter_amp;

            const float rh = 0.34f + spd_h * drag_t;
            const float px = cx + std::cos(ang) * rh + fl_x;
            const float pz = cz + std::sin(ang) * rh + fl_z;
            float py = (0.56f + lift_y + (h4 - 0.30f) * 0.28f) + spd_y * dt - 0.5f * grav * dt * dt;
            float vy = spd_y - grav * dt;
            if (py < 0.08f) {
                py = 0.08f + std::fabs(py - 0.08f) * 0.25f;
                vy = std::fabs(vy) * 0.25f;
            }

            const float twinkle = (pkind == 1)
                ? (0.84f + 0.16f * std::sin(bu * 18.0f + h6 * kTwoPi))
                : (0.72f + 0.28f * std::sin(bu * 22.0f + h6 * kTwoPi));
            const float base_a = (pkind == 0) ? 0.86f : ((pkind == 1) ? 0.82f : 0.78f);
            const float alpha = clamp01(env * twinkle * base_a);
            if (alpha < 0.015f) continue;

            const float* bcol = ((i & 1) == 0) ? pal.spark_class : pal.spark_gold;
            const float hot_launch = (1.0f - smooth01(bu / 0.20f)) * 0.18f;
            const float cr = lerpf(bcol[0], 1.00f, hot_launch);
            const float cg = lerpf(bcol[1], 0.98f, hot_launch);
            const float cb = lerpf(bcol[2], 0.86f, hot_launch);

            if (ant.type == AntType::Thief) {
                out.alpha_billboards.push_back(VfxBillboard3D{
                    px, py, pz, 0.28f + 0.52f * bu, bu, 1.1f, ang + bu, h6,
                    0.19f, 0.07f, 0.32f, alpha * 0.86f, 1.0f, 0.0f, 0.0f, 0.0f
                });
            } else if (ant.type == AntType::Swimmer) {
                out.additive_billboards.push_back(VfxBillboard3D{
                    px, py, pz, 0.12f + 0.08f * h5, bu, 1.35f, std::atan2(-std::cos(ang), vy), h6,
                    0.35f, 0.86f, 1.0f, alpha, 3.0f, 0.0f, 0.0f, 0.0f
                });
            } else if (ant.type == AntType::Fire) {
                out.additive_billboards.push_back(VfxBillboard3D{
                    px, py + bu * 0.35f, pz, 0.11f + 0.08f * h5, bu, 1.45f, fl_x, h6,
                    cr, cg, cb, alpha, 0.0f, 0.0f, 0.0f, 0.0f
                });
            } else if (pkind == 0) {
                // Shimmering mini 4-point star flare
                const float spin = (((i & 2) == 0) ? 1.0f : -1.0f) * bu * 2.4f + h6 * kPi;
                out.additive_billboards.push_back(VfxBillboard3D{
                    px, py, pz, (0.175f + 0.065f * h5) * (0.50f + 0.60f * env),
                    bu, 1.0f, spin, h6,
                    cr, cg, cb, alpha,
                    2.0f, 4.0f, 0.86f, 0.0f
                });
            } else if (pkind == 1) {
                // Velocity-aligned glowing spark comet streak
                const float vh = spd_h * drag_v;
                const float vel_r = std::cos(ang) * vh;
                const float vel_u = vy * kCosTheta - std::sin(ang) * vh * kSinTheta;
                const float spin = std::atan2(-vel_r, vel_u);
                out.additive_billboards.push_back(VfxBillboard3D{
                    px, py, pz, (0.095f + 0.035f * h5) * (0.50f + 0.55f * env),
                    bu, 2.60f, spin, h6,
                    cr, cg, cb, alpha,
                    3.0f, 0.0f, 0.0f, 0.0f
                });
            } else {
                // Soft glowing fairy-dust sparkle mote
                out.additive_billboards.push_back(VfxBillboard3D{
                    px, py, pz, (0.120f + 0.045f * h5) * (0.50f + 0.55f * env),
                    bu, 1.0f, bu * 1.8f + h6 * kTwoPi, h6,
                    cr, cg, cb, alpha,
                    2.0f, 4.0f, 0.30f, 0.0f
                });
            }
        }
    }

    // Dynamic class-themed ground illumination peaking cleanly at u = 0.50 and fading smoothly to 0 at u = 1.00
    const float glow_fade = smooth01(u / 0.14f) * (1.0f - smooth01((u - 0.56f) / 0.44f));
    const float glow_int = glow_fade * (0.28f + 0.24f * charge + 0.44f * flash_env);
    if (glow_int > 0.02f) {
        const float glow_rad = lerpf(1.60f, 2.45f, charge) + flash_env * 0.35f;
        out.glows.push_back(VfxGlowCandidate{
            TerrainGlow{
                cx, cz, glow_rad, glow_int,
                pal.glow[0] * 0.82f,
                pal.glow[1] * 0.82f,
                pal.glow[2] * 0.82f
            },
            78.0f
        });
    }
}
