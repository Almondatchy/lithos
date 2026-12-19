#pragma once

#include "core/Types.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace lithos {

struct Vec3 {
    float x = 0.0f, y = 0.0f, z = 0.0f;
    Vec3 operator+(const Vec3& o) const { return {x + o.x, y + o.y, z + o.z}; }
    Vec3 operator-(const Vec3& o) const { return {x - o.x, y - o.y, z - o.z}; }
    Vec3 operator*(float s) const { return {x * s, y * s, z * s}; }
};

inline float dot3(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec3 cross3(const Vec3& a, const Vec3& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
inline Vec3 norm3(const Vec3& v) {
    float len = std::sqrt(dot3(v, v));
    return (len > 1e-6f) ? Vec3{v.x / len, v.y / len, v.z / len} : Vec3{0.0f, 0.0f, 1.0f};
}

// Rotate vector v around unit axis k by angle theta (Rodrigues formula)
inline Vec3 rotateAround(const Vec3& v, const Vec3& k, float theta) {
    float c = std::cos(theta);
    float s = std::sin(theta);
    return v * c + cross3(k, v) * s + k * (dot3(k, v) * (1.0f - c));
}

struct Camera {
    static constexpr float kPi = 3.14159265359f;
    static constexpr float kFovTanHalfY = 0.44f; // ~47.5 deg vertical FOV for comfortable globe framing

    ProjectionMode mode = ProjectionMode::Flat2D;

    float centerU = 0.5f;   // [0, 1), wraps longitudinally
    float centerV = 0.5f;   // [0, 1], clamped latitudinally
    float zoom = 1.0f;      // 1.0 fits full width of 2:1 map / full globe with atmospheric margin
    float minZoom = 0.9f;
    float maxZoom = 12.0f;

    // Gimbal-free orthonormal basis for 3D Globe view (planet-space unit vectors)
    // Convention: u=0 is lon=-pi, u=0.5 is lon=0 (+Z), u=1 is lon=+pi; v=0 is North Pole (+Y), v=1 is South Pole (-Y)
    Vec3 globeRight{1.0f, 0.0f, 0.0f};
    Vec3 globeUp{0.0f, 1.0f, 0.0f};
    Vec3 globeFwd{0.0f, 0.0f, 1.0f}; // points FROM planet center TO camera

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

    static Vec3 uvToSphere(float u, float v) {
        float lon = (u - 0.5f) * (2.0f * kPi);
        float lat = (0.5f - v) * kPi; // v=0 -> +pi/2 (North), v=1 -> -pi/2 (South)
        float cl = std::cos(lat);
        return {cl * std::sin(lon), std::sin(lat), cl * std::cos(lon)};
    }

    static void sphereToUV(const Vec3& p, float& outU, float& outV) {
        Vec3 n = norm3(p);
        float lon = std::atan2(n.x, n.z); // [-pi, pi]
        float lat = std::asin(std::clamp(n.y, -1.0f, 1.0f));
        outU = wrapU(lon / (2.0f * kPi) + 0.5f);
        outV = std::clamp(0.5f - lat / kPi, 0.0f, 1.0f);
    }

    float globeDistance() const {
        // zoom=1.0 -> 3.0 (comfortable full globe); zoom=12 -> 1.18 (dramatic low-orbit close-up)
        return 1.0f + 2.0f / std::max(0.5f, zoom);
    }

    void reorthonormalizeGlobe() {
        globeFwd = norm3(globeFwd);
        globeRight = norm3(cross3(globeUp, globeFwd));
        globeUp = norm3(cross3(globeFwd, globeRight));
    }

    void focusUV(float u, float v) {
        centerU = wrapU(u);
        centerV = std::clamp(v, 0.02f, 0.98f);
        globeFwd = uvToSphere(centerU, centerV);
        Vec3 worldUp = (std::fabs(globeFwd.y) < 0.96f) ? Vec3{0.0f, 1.0f, 0.0f} : Vec3{0.0f, 0.0f, 1.0f};
        globeRight = norm3(cross3(worldUp, globeFwd));
        globeUp = norm3(cross3(globeFwd, globeRight));
        if (mode == ProjectionMode::Flat2D) pan(0.0f, 0.0f);
    }

    void setMode(ProjectionMode newMode) {
        if (mode == newMode) return;
        if (newMode == ProjectionMode::Globe3D) {
            focusUV(centerU, centerV);
        } else {
            sphereToUV(globeFwd, centerU, centerV);
        }
        mode = newMode;
        if (mode == ProjectionMode::Flat2D) pan(0.0f, 0.0f);
    }

    // Orbit 3D globe seamlessly including straight over the North/South Poles
    void orbitGlobe(float dYawRad, float dPitchRad) {
        if (std::fabs(dYawRad) > 1e-7f) {
            Vec3 yawAxis = norm3(globeUp);
            globeFwd = rotateAround(globeFwd, yawAxis, dYawRad);
            globeRight = rotateAround(globeRight, yawAxis, dYawRad);
        }
        if (std::fabs(dPitchRad) > 1e-7f) {
            Vec3 pitchAxis = norm3(globeRight);
            globeFwd = rotateAround(globeFwd, pitchAxis, dPitchRad);
            globeUp = rotateAround(globeUp, pitchAxis, dPitchRad);
        }
        reorthonormalizeGlobe();
        sphereToUV(globeFwd, centerU, centerV);
    }

    void pan(float du, float dv) {
        if (mode == ProjectionMode::Globe3D) {
            orbitGlobe(du * 2.0f * kPi, dv * kPi);
            return;
        }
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

        if (mode == ProjectionMode::Globe3D) {
            // Subtle pull toward picked surface point when zooming in
            if (factor > 1.0f) {
                Vec3 target = uvToSphere(anchorU, anchorV);
                float t = std::clamp((factor - 1.0f) * 0.25f, 0.0f, 0.18f);
                globeFwd = norm3(globeFwd * (1.0f - t) + target * t);
                reorthonormalizeGlobe();
                sphereToUV(globeFwd, centerU, centerV);
            }
            return;
        }

        // Keep anchor world point stationary under cursor
        float ratio = oldZoom / zoom;
        float du = signedDeltaU(anchorU, centerU);
        float dv = anchorV - centerV;
        centerU = wrapU(anchorU - du * ratio);
        centerV = std::clamp(anchorV - dv * ratio, 0.0f, 1.0f);
        pan(0.0f, 0.0f); // re-clamp vertically for new zoom
    }

    // Matches world.frag screen -> UV mapping exactly in BOTH Flat2D and Globe3D modes
    bool screenToUVPick(float screenX, float screenY, float viewW, float viewH, float& outU, float& outV) const {
        float aspect = (viewH > 0.0f) ? (viewW / viewH) : 1.0f;
        float ndcX = (screenX / viewW) * 2.0f - 1.0f;
        float ndcY = (screenY / viewH) * 2.0f - 1.0f;

        if (mode == ProjectionMode::Globe3D) {
            float dist = globeDistance();
            Vec3 ro = globeFwd * dist;
            // Screen Y points down in window coords, so invert ndcY for globeUp
            float px = ndcX * aspect * kFovTanHalfY;
            float py = -ndcY * kFovTanHalfY;
            Vec3 rd = norm3(globeRight * px + globeUp * py - globeFwd);
            float b = dot3(ro, rd);
            float c = dot3(ro, ro) - 1.0f;
            float disc = b * b - c;
            if (disc < 0.0f) return false;
            float t = -b - std::sqrt(disc);
            if (t < 0.0f) return false;
            Vec3 hit = ro + rd * t;
            sphereToUV(hit, outU, outV);
            return true;
        }

        float spanU = 1.0f / zoom;
        float spanV = spanU * (2.0f / aspect); // keeps square map pixels for 2:1 world
        outU = wrapU(centerU + ndcX * 0.5f * spanU);
        outV = centerV + ndcY * 0.5f * spanV;
        return (outV >= 0.0f && outV <= 1.0f);
    }

    void screenToUV(float screenX, float screenY, float viewW, float viewH, float& outU, float& outV) const {
        if (!screenToUVPick(screenX, screenY, viewW, viewH, outU, outV) && mode == ProjectionMode::Globe3D) {
            // Fallback to center when dragging off-sphere
            outU = centerU;
            outV = centerV;
        }
    }

    bool uvToScreen(float u, float v, float viewW, float viewH, float& outX, float& outY) const {
        float aspect = (viewH > 0.0f) ? (viewW / viewH) : 1.0f;
        if (mode == ProjectionMode::Globe3D) {
            Vec3 p = uvToSphere(u, v);
            float dist = globeDistance();
            Vec3 rel = p - globeFwd * dist;
            float cz = -dot3(rel, globeFwd);
            if (cz <= 0.05f || dot3(p, globeFwd) < 0.0f) return false; // behind limb
            float cx = dot3(rel, globeRight);
            float cy = dot3(rel, globeUp);
            float ndcX = cx / (cz * aspect * kFovTanHalfY);
            float ndcY = -cy / (cz * kFovTanHalfY);
            outX = (ndcX * 0.5f + 0.5f) * viewW;
            outY = (ndcY * 0.5f + 0.5f) * viewH;
            return true;
        }
        float spanU = 1.0f / zoom;
        float spanV = spanU * (2.0f / aspect);
        float du = signedDeltaU(u, centerU);
        float dv = v - centerV;
        float ndcX = (du / (0.5f * spanU));
        float ndcY = (dv / (0.5f * spanV));
        outX = (ndcX * 0.5f + 0.5f) * viewW;
        outY = (ndcY * 0.5f + 0.5f) * viewH;
        return true;
    }

    void writeGlobeUniforms(WorldRenderUniforms& u) const {
        u.isGlobe = (mode == ProjectionMode::Globe3D) ? 1.0f : 0.0f;
        u.lensW2[1] = globeDistance();
        u.globeRight[0] = globeRight.x; u.globeRight[1] = globeRight.y; u.globeRight[2] = globeRight.z;
        u.globeUp[0]    = globeUp.x;    u.globeUp[1]    = globeUp.y;    u.globeUp[2]    = globeUp.z;
        u.globeFwd[0]   = globeFwd.x;   u.globeFwd[1]   = globeFwd.y;   u.globeFwd[2]   = globeFwd.z;
    }
};

} // namespace lithos
