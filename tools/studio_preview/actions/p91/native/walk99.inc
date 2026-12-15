        // Drive the visible root and planted foot from the very same delta.
        // Filtering phase alone lets feet slide when the simulation steps.
        const bool first=wt.last_seen==0u || wt.last_seen+1u<collect_epoch_ || time_sec<wt.last_time;
        if (first) {
            wt.total_cycles = std::fmod(static_cast<double>(ant.id) * 0.61803399, 1.0);
            wt.last_move_time = -10.0f;
        } else if (ant.state == ants::sim::UnitState::Walking) {
            const float dx=base_tx-wt.prev_tx, dz=base_tz-wt.prev_tz;
            const float distance=std::hypot(dx,dz);
            if(distance>0.f && distance<=1.5f) {
                const float dt=std::clamp(time_sec-wt.last_time,0.f,.15f);
                const float speed=ant.is_on_mud?1.25f:2.6f;
                // Never extrapolate or fall behind by more than one tick.
                const float step=std::min(distance,std::max(speed*dt,distance-.05f*speed));
                if(step<distance) {
                    tx=wt.prev_tx+dx*(step/distance);
                    tz=wt.prev_tz+dz*(step/distance);
                }
                const float shown=std::hypot(tx-wt.prev_tx,tz-wt.prev_tz);
                wt.total_cycles+=static_cast<double>(shown)/stride_tiles;
                if(shown>1e-5f)wt.last_move_time=time_sec;
            }
        }
        wt.prev_tx=tx;
        wt.prev_tz=tz;
        wt.last_time=time_sec;
