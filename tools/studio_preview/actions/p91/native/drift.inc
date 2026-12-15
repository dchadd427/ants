    // A last visible frame can precede the simulation boundary by a tick.
    // Carry forward from that sample. Never simulate a dead unit or draw new
    // positions in fog, and always re-resolve the pose when the LOD changes.
    for (auto it=residue_.begin();it!=residue_.end();){
        const auto& r=it->second;
        const float dt=time_sec-r.sample_time;
        const float age=r.elapsed+dt;
        const auto& clock=drift_clock(r.variant);
        if(dt<0.f || age>=r.duration+clock.extra) {
            it=residue_.erase(it);
            continue;
        }
        ++it;
        if(r.epoch==collect_epoch_ || age<r.duration-.0001f)continue;
        InstanceData3D visual=r.visual;
        if(visual.x<min_tx-kCullMargin||visual.x>max_tx+kCullMargin||
           visual.z<min_tz-kCullMargin||visual.z>max_tz+kCullMargin)continue;
        static constexpr const char* keys[]={"death1","death2","death3","death4"};
        const auto& asset=models_[r.cls][active_lod_];
        const BakedClip* action=asset.valid()?asset.find_clip(keys[r.variant]):nullptr;
        if(!action||!action->frame_count)continue;
        const float u=clock.phase(age,r.duration);
        visual.pose_row=static_cast<float>(action->start_row)+u*static_cast<float>(action->frame_count-1u);
        visual.clip_max_row=static_cast<float>(action->start_row+action->frame_count-1u);
        visual.extra=clock.opacity(u)-1.001f;
        visual.flags=0.f;
        buckets_[r.cls].push_back(visual);
    }
