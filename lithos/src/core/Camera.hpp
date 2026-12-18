#pragma once

#include <algorithm>
#include <cmath>

namespace lithos {

struct Camera {
    float centerU = 0.5f;   // [0, 1), wraps longitudinally
    float centerV = 0.5f;   // [0, 1], clamped latitudinally
    float zoom = 1.0f;      // 1.0 fits full width of 2:1 equirectangular map
    float minZoom = 0.9f;
    float maxZoom = 12.0f;

    static float wrapU(float u) {
        float w = std::fmod(u, 1.0f);
        if (w < 0.0f) w += 1.0f;
        return w;
    }

    static float signedDeltaU(float a, float b) {
        float d = a - b;
        d -= std::floor(d + 0.5f);
        return d;
    }

    void pan(float du, float dv) {
        centerU = wrapU(centerU + du);
        float halfVisV = std::min(0.5f, 0.5f / zoom);
        float minV = std::min(0.5f, halfVisV);
        float maxV = std::max(0.5f, 1.0f - halfVisV);
        centerV = std::clamp(centerV + dv, minV, maxV);
    }

    void zoomBy(float factor, float anchorU, float anchorV) {
        float oldZoom = zoom;
        zoom = std::clamp(zoom * factor, minZoom, maxZoom);
        if (std::abs(zoom - oldZoom) < 1e-5f) return;

        // Keep anchor world point stationary under cursor
        float ratio = oldZoom / zoom;
        float du = signedDeltaU(anchorU, centerU);
        float dv = anchorV - centerV;
        centerU = wrapU(anchorU - du * ratio);
        centerV = std::clamp(anchorV - dv * ratio, 0.0f, 1.0f);
        pan(0.0f, 0.0f); // re-clamp vertically for new zoom
    }

    // Matches world.frag screen -> UV mapping exactly
    void screenToUV(float screenX, float screenY, float viewW, float viewH, float& outU, float& outV) const {
        float aspect = (viewH > 0.0f) ? (viewW / viewH) : 1.0f;
        // 2:1 world aspect scaled by zoom
        float ndcX = (screenX / viewW) * 2.0f - 1.0f;
        float ndcY = (screenY / viewH) * 2.0f - 1.0f;
        float spanU = 1.0f / zoom;
        float spanV = spanU * (2.0f / aspect); // keeps square map pixels for 2:1 world
        outU = wrapU(centerU + ndcX * 0.5f * spanU);
        outV = centerV + ndcY * 0.5f * spanV;
    }

    void uvToScreen(float u, float v, float viewW, float viewH, float& outX, float& outY) const {
        float aspect = (viewH > 0.0f) ? (viewW / viewH) : 1.0f;
        float spanU = 1.0f / zoom;
        float spanV = spanU * (2.0f / aspect);
        float du = signedDeltaU(u, centerU);
        float dv = v - centerV;
        float ndcX = (du / (0.5f * spanU));
        float ndcY = (dv / (0.5f * spanV));
        outX = (ndcX * 0.5f + 0.5f) * viewW;
        outY = (ndcY * 0.5f + 0.5f) * viewH;
    }
};

} // namespace lithos
