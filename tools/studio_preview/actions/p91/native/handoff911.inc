        // Follow the Studio prop until release. Settle at the rendered tile's
        // own origin, scale and orientation, including diagonal approaches.
        const auto& metric=bundle.item_metrics()[static_cast<size_t>(item_idx)];
        struct Pose { float x,y,z,size; };
        static constexpr Pose motion[] = {
@FRAMES@
        };
        constexpr size_t count=sizeof(motion)/sizeof(Pose);
        const float f=u*static_cast<float>(count-1u);
        const size_t frame=std::min(static_cast<size_t>(f),count-2u);
        const float w=f-static_cast<float>(frame);
        const auto& a=motion[frame];
        const auto& b=motion[frame+1u];
        const float dx=static_cast<float>(kFacingDx[dir]);
        const float dz=static_cast<float>(kFacingDz[dir]);
        const float norm=1.f/std::hypot(dx,dz);
        const float x=lerpf(a.x,b.x,w);
        const float z=lerpf(a.z,b.z,w);
        const float blend=smooth01((u-.589f)/.222f);
        const float px=static_cast<float>(ant.draw_x)/32.f-metric.ox;
        const float pz=static_cast<float>(ant.draw_y)/32.f+.16f-metric.oz;
        const float anchor_x=px+(dz*x+dx*z)*norm+(ftc-px-dx*norm)*blend;
        const float anchor_z=pz+(dz*z-dx*x)*norm+(ftr-pz-dz*norm)*blend;
        const float y_lift=std::max(0.f,lerpf(a.y,b.y,w));
        const float sc_mul=lerpf(lerpf(a.size,b.size,w)/std::max(.001f,metric.scale),1.24f,blend);
        if(sc_mul<.002f)continue;
