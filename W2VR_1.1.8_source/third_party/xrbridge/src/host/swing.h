#pragma once
#include <cmath>
#include <cstdint>

// OpenXR positions are in meters and display times are in nanoseconds.
class SwingDetector {
    float x_ = 0, y_ = 0, z_ = 0, fastTime_ = 0, distance_ = 0;
    int64_t last_ = 0, readyAt_ = 0;
    bool armed_ = false;

public:
    void Reset() {
        last_ = 0;
        fastTime_ = distance_ = 0;
        armed_ = false;
    }

    bool Sample(int64_t time, float x, float y, float z) {
        const float dt = last_ ? float(time - last_) * 1e-9f : 0;
        const float dx = x - x_, dy = y - y_, dz = z - z_;
        const float step = std::sqrt(dx * dx + dy * dy + dz * dz);
        x_ = x; y_ = y; z_ = z; last_ = time;
        if (dt <= 0 || dt > 0.05f || !std::isfinite(step) || step > 0.25f) {
            fastTime_ = distance_ = 0;
            armed_ = false;
            return false;
        }
        const float speed = step / dt;
        if (speed < 0.65f) armed_ = true;
        if (!armed_ || time < readyAt_ || speed < 1.35f) {
            fastTime_ = distance_ = 0;
            return false;
        }
        fastTime_ += dt;
        distance_ += step;
        if (fastTime_ < 0.045f || distance_ < 0.09f) return false;
        fastTime_ = distance_ = 0;
        armed_ = false;
        readyAt_ = time + 300000000;
        return true;
    }
};
