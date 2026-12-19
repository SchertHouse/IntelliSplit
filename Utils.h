#pragma once

#include <cmath>

class Utils {
public:
    static constexpr float kDecayThreshold = 0.01f;

    static float ComputeSmoothingP(float updateIntervalMs, float totalDecayTimeMs, float threshold = kDecayThreshold) {
        if (totalDecayTimeMs <= 0.0f)
            return 1.0f;

        float iterations = totalDecayTimeMs / updateIntervalMs;
        float p = 1.0f - std::pow(threshold, 1.0f / iterations);
        return p;
    }

    static float Smooth(float b, float newVal, float p) {
        float val = b * (1 - p) + newVal * p;
        return val < kDecayThreshold ? 0 : val;
    }
};
