    if(articulated) out.node_count=static_cast<uint32_t>(blend_rows.size());
    out.pose_rgba32f.resize(static_cast<size_t>(out.node_count)*12u*total_rows,0.0f);
    std::vector<Mat4> mixed(out.node_count);
    auto store_pose=[&](uint32_t row, const std::vector<Mat4>& mats, bool walking=false){
        if(!articulated){
            write_pose_row(out.pose_rgba32f,row,node_count,mats);
            return;
        }
        for (size_t slot=0;slot<blend_rows.size();++slot) {
            auto& compiled=mixed[slot];
            std::fill_n(compiled.m,16,0.0f);
            for (const auto& part:blend_rows[slot]){
                const Mat4 pose=mat4_mul(mats[part.joint],part.bind);
                for (int k=0;k<16;++k) compiled.m[k]+=pose.m[k]*part.weight;
            }
        }
        // Lower the whole pose together, keeping the lunchbox registered to the hand.
        if (walking && !soles.empty()) {
            float min_y=1.f;
            for(const auto& v:soles){
                const auto& a=mixed[v.node_idx].m;
                min_y=std::min(min_y,a[1]*v.px+a[5]*v.py+a[9]*v.pz+a[13]);
            }
            const float drop=std::clamp(min_y-.00045f,0.f,.020f);
            for(auto& matrix:mixed) matrix.m[13]-=drop;
        }
        write_pose_row(out.pose_rgba32f,row,out.node_count,mixed);
    };
    store_pose(0u,base_world);
