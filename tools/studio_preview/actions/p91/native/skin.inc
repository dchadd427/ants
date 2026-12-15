    // Preview-only. Resample skin blends at bake time in the same palette that
    // the existing instanced, shadow and depth draws all sample.
    std::vector<RigidVertex> soles;
    struct Source {
        uint32_t joint{};
        float weight{};
        Mat4 bind;
    };
    using Blend = std::vector<Source>;
    const bool articulated = data->skins_count != 0u && data->animations_count != 0u;
    std::map<std::vector<uint32_t>,uint32_t> slots;
    std::vector<Blend> blend_rows;
    auto build_slot = [&](const cgltf_skin* skin, const cgltf_accessor* ja,
                          const cgltf_accessor* wa, size_t v, uint32_t ni) -> uint32_t {
        if (!articulated) return ni;
        Blend contributors;
        std::vector<uint32_t> key;
        if (skin && ja && wa) {
            cgltf_uint joint[4]{};
            float weights[4]{};
            if (!cgltf_accessor_read_uint(ja, v, joint, 4) ||
                !cgltf_accessor_read_float(wa, v, weights, 4)) return 256u;
            key.push_back(1u + static_cast<uint32_t>(skin - data->skins));
            std::map<uint32_t, uint32_t> blend;
            for (uint32_t i=0; i<4; ++i) {
                if (!std::isfinite(weights[i]) || weights[i]<0 || weights[i]>1.001f) return 256u;
                const auto w = static_cast<uint32_t>(std::lround(weights[i]*6.0f));
                if (w>0) blend[joint[i]]+=w;
            }
            if (blend.empty()) return 256u;
            for (const auto& pair : blend) {
                key.push_back(pair.first);
                key.push_back(pair.second);
            }
            const auto found=slots.find(key);
            if (found!=slots.end()) return found->second;
            float sum=0.0f;
            for (const auto& pair : blend) {
                if (pair.first>=skin->joints_count || !skin->joints[pair.first]) return 256u;
                const auto index = static_cast<uint32_t>(skin->joints[pair.first]-data->nodes);
                if (index>=node_count) return 256u;
                Mat4 inverse;
                if (skin->inverse_bind_matrices && !cgltf_accessor_read_float(
                        skin->inverse_bind_matrices,pair.first,inverse.m,16u)) return 256u;
                const auto weight=static_cast<float>(pair.second);
                contributors.push_back(Source{index,weight,inverse});
                sum+=weight;
            }
            for (auto& part : contributors) part.weight/=sum;
        } else {
            key={0u,ni};
            const auto found=slots.find(key);
            if (found!=slots.end()) return found->second;
            contributors.push_back(Source{ni,1.0f,Mat4{}});
        }
        const auto slot=static_cast<uint32_t>(blend_rows.size());
        slots.emplace(std::move(key),slot);
        blend_rows.emplace_back(std::move(contributors));
        return slot;
    };
