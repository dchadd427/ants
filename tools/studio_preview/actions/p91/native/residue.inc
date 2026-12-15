// After the game removes a unit only these render transforms can remain.
// The times are in seconds and match the Studio presentation clock.
struct DriftClock {
    float start, cruise, extra, fade;
    float phase(float seconds, float duration) const noexcept {
        if (seconds <= duration*start) return clamp01(seconds/duration);
        const float slope=extra/(1.0f-(start+cruise)*.5f);
        const float span=cruise-start;
        const float dt=seconds-duration*start;
        if (dt>=span*(duration+.5f*slope))
            return clamp01(start+(dt+span*.5f*slope)/(duration+slope));
        return start+2.0f*dt/(duration+std::sqrt(duration*duration+2.f*slope*dt/span));
    }
    float opacity(float u) const noexcept {return 1.f-smooth01((u-fade)/(1.f-fade));}
};
constexpr DriftClock drift_fall{@FALL@};
constexpr DriftClock drift_smoke{@SMOKE@};
constexpr const DriftClock& drift_clock(uint32_t variant) {
    return variant==3u ? drift_smoke : drift_fall;
}
