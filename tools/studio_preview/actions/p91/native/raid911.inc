                    // "Steal" has full-size, pivot-correct travel baked in. Position its
                    // landing mark over the cap, and sample the hill along its path.
                    yaw = std::atan2(-.44f,-.26f);
                    const float bx=-std::sin(yaw), bz=-std::cos(yaw);
                    const float in=smooth01((clip_u-.62f)/.123f);
                    const float out=smooth01((clip_u-.897f)/.09f);
                    const float at_hole=in-out;
                    const float stand=std::hypot(.44f,.26f);
                    const float radius=lerpf(stand,.08f,at_hole);
                    const float offset=radius+.653f*ant_scale*at_hole;
                    render_wx=hill.cap_wx+bx*offset;
                    render_wz=hill.cap_wz+bz*offset;
                    hill_y=std::max(.01f,anthill_surface_y(hill,hill.cap_wx+bx*radius,
                                                               hill.cap_wz+bz*radius))+.012f;
                    break;
                }
