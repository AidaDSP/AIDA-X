/*
 * AIDA-X Spatial Impulse Response Grid Loader and Trilinear Interpolator
 * Copyright (C) 2026 Massimo Pennazio <maxipenna@libero.it>
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Portable, standalone C++17 header-only implementation.
 *
 * Reference (swept-sine IR measurement technique):
 *   Angelo Farina, "Simultaneous Measurement of Impulse Response and Distortion
 *   with a Swept-Sine Technique", AES 108th Convention, Paris, Feb. 2000,
 *   Preprint 5093.
 *
 * Multi-position cabinet captures are interpolated trilinearly in the time
 * domain across (Distance, Position, Angle). Grids must be pre-time-aligned
 * across all coordinates (e.g. impulse peak locked at a fixed sample offset)
 * so that direct time-domain trilinear interpolation requires no
 * post-processing and introduces no phase-shift comb-filtering.
 *
 * Filename convention: <CabinetPrefix>_<MicName>_<XX>_<ZZ>_<Angle>.wav
 *   - XX    : 2-digit lateral cone position (00 = center/cap .. 14 = outer edge)
 *   - ZZ    : 2-digit mic distance from grille (00 = close .. 04 = far)
 *   - Angle : mic angle in degrees (e.g. 90.0, 45.0)
 */

#pragma once

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <dirent.h>
#include <map>
#include <set>
#include <string>
#include <tuple>
#include <vector>

#include "dr_wav.h"

class SpatialIRGrid
{
public:
    bool isLoaded() const noexcept { return active; }
    unsigned int getSampleRate() const noexcept { return sampleRate; }
    size_t getNumFrames() const noexcept { return numFrames; }
    const std::string& getMicName() const noexcept { return micName; }

    // Axes that have more than one value in the loaded set: bit 0 distance, bit 1 position, bit 2 angle
    unsigned int getAxisMask() const noexcept
    {
        return (distances.size() > 1 ? 1u : 0u) | (positions.size() > 1 ? 2u : 0u) | (angles.size() > 1 ? 4u : 0u);
    }

    void clear()
    {
        active = false;
        sampleRate = 0;
        numFrames = 0;
        micName.clear();
        positions.clear();
        distances.clear();
        angles.clear();
        cells.clear();
    }

    // Parse "<CabinetPrefix>_<MicName>_<XX>_<ZZ>_<Angle>.wav"
    static bool parseFilename(const std::string& basename,
                              std::string& outCabPrefix,
                              std::string& outMicName,
                              int& outPosX,
                              int& outDistZ,
                              float& outAngle)
    {
        const size_t dot = basename.rfind('.');
        if (dot == std::string::npos)
            return false;
        const std::string ext = basename.substr(dot);
        if (ext != ".wav" && ext != ".WAV")
            return false;

        const std::string stem = basename.substr(0, dot);
        const size_t uAngle = stem.rfind('_');
        if (uAngle == std::string::npos || uAngle == 0)
            return false;
        const size_t uDist = stem.rfind('_', uAngle - 1);
        if (uDist == std::string::npos || uDist == 0)
            return false;
        const size_t uPos = stem.rfind('_', uDist - 1);
        if (uPos == std::string::npos || uPos == 0)
            return false;
        const size_t uMic = stem.rfind('_', uPos - 1);
        if (uMic == std::string::npos)
            return false;

        const std::string posStr = stem.substr(uPos + 1, uDist - uPos - 1);
        const std::string distStr = stem.substr(uDist + 1, uAngle - uDist - 1);
        const std::string angStr = stem.substr(uAngle + 1);

        if (posStr.size() != 2 || distStr.size() != 2 || angStr.empty())
            return false;
        if (!std::isdigit(static_cast<unsigned char>(posStr[0])) ||
            !std::isdigit(static_cast<unsigned char>(posStr[1])) ||
            !std::isdigit(static_cast<unsigned char>(distStr[0])) ||
            !std::isdigit(static_cast<unsigned char>(distStr[1])))
            return false;

        try {
            outAngle = std::stof(angStr);
        } catch (...) {
            return false;
        }

        outCabPrefix = stem.substr(0, uMic);
        outMicName = stem.substr(uMic + 1, uPos - uMic - 1);
        outPosX = std::stoi(posStr);
        outDistZ = std::stoi(distStr);
        return true;
    }

    // Scan the parent directory of `filepath` and return all sibling mic names for the same cabinet.
    static std::vector<std::string> discoverMics(const char* filepath)
    {
        std::vector<std::string> mics;
        if (filepath == nullptr || filepath[0] == '\0')
            return mics;

        const std::string fullpath(filepath);
        const size_t slash = fullpath.find_last_of("/\\");
        if (slash == std::string::npos)
            return mics;

        const std::string dir = fullpath.substr(0, slash);
        const std::string base = fullpath.substr(slash + 1);

        std::string cabPrefix, pickedMic;
        int px = 0, dz = 0;
        float ang = 0.f;
        if (!parseFilename(base, cabPrefix, pickedMic, px, dz, ang))
            return mics;

        DIR* d = opendir(dir.c_str());
        if (d == nullptr)
            return mics;

        std::set<std::string> micSet;
        while (struct dirent* ent = readdir(d))
        {
            std::string cp, mn;
            int x = 0, z = 0;
            float a = 0.f;
            if (parseFilename(ent->d_name, cp, mn, x, z, a) && cp == cabPrefix)
                micSet.insert(mn);
        }
        closedir(d);

        mics.assign(micSet.begin(), micSet.end());
        return mics;
    }

    bool loadForMic(const char* filepath,
                    const std::string& targetMic,
                    float& outInitDistNorm,
                    float& outInitPosNorm,
                    float& outInitAngleNorm)
    {
        clear();
        if (filepath == nullptr || filepath[0] == '\0')
            return false;

        const std::string fullpath(filepath);
        const size_t slash = fullpath.find_last_of("/\\");
        if (slash == std::string::npos)
            return false;

        const std::string dir = fullpath.substr(0, slash);
        const std::string base = fullpath.substr(slash + 1);

        std::string cabPrefix, pickedMic;
        int pickedPos = 0, pickedDist = 0;
        float pickedAngle = 0.f;
        if (!parseFilename(base, cabPrefix, pickedMic, pickedPos, pickedDist, pickedAngle))
            return false;

        const std::string wantedMic = targetMic.empty() ? pickedMic : targetMic;

        DIR* d = opendir(dir.c_str());
        if (d == nullptr)
            return false;

        struct Candidate { int pos; int dist; int angleKey; std::string path; };
        std::vector<Candidate> candidates;
        std::set<int> posSet, distSet, angSet;

        while (struct dirent* ent = readdir(d))
        {
            std::string cp, mn;
            int cx = 0, cz = 0;
            float ca = 0.f;
            if (parseFilename(ent->d_name, cp, mn, cx, cz, ca) && cp == cabPrefix && mn == wantedMic)
            {
                const int angKey = static_cast<int>(std::lround(ca * 10.0f));
                candidates.push_back({ cx, cz, angKey, dir + "/" + ent->d_name });
                posSet.insert(cx);
                distSet.insert(cz);
                angSet.insert(angKey);
            }
        }
        closedir(d);

        if (candidates.size() < 2)
            return false;

        positions.assign(posSet.begin(), posSet.end());
        distances.assign(distSet.begin(), distSet.end());
        angles.assign(angSet.begin(), angSet.end());
        micName = wantedMic;

        for (const auto& c : candidates)
        {
            uint ch = 0;
            uint sr = 0;
            drwav_uint64 frames = 0;
            float* raw = drwav_open_file_and_read_pcm_frames_f32(c.path.c_str(), &ch, &sr, &frames, nullptr);
            if (raw == nullptr || frames == 0)
            {
                if (raw != nullptr) drwav_free(raw, nullptr);
                continue;
            }

            std::vector<float> mono(static_cast<size_t>(frames));
            if (ch > 1)
            {
                for (drwav_uint64 i = 0; i < frames; ++i)
                    mono[static_cast<size_t>(i)] = raw[static_cast<size_t>(i) * ch];
            }
            else
            {
                std::memcpy(mono.data(), raw, static_cast<size_t>(frames) * sizeof(float));
            }
            drwav_free(raw, nullptr);

            if (sampleRate == 0)
            {
                sampleRate = sr;
                numFrames = mono.size();
            }
            else if (mono.size() != numFrames)
            {
                mono.resize(numFrames, 0.0f);
            }

            cells[{ c.pos, c.dist, c.angleKey }] = std::move(mono);
        }

        if (cells.size() < 2 || numFrames == 0)
        {
            clear();
            return false;
        }

        auto normOf = [](const std::vector<int>& axis, int val) -> float {
            if (axis.size() <= 1) return 0.5f;
            auto it = std::find(axis.begin(), axis.end(), val);
            if (it == axis.end()) return 0.5f;
            return static_cast<float>(std::distance(axis.begin(), it)) / static_cast<float>(axis.size() - 1);
        };

        outInitPosNorm = normOf(positions, pickedPos);
        outInitDistNorm = normOf(distances, pickedDist);
        outInitAngleNorm = normOf(angles, static_cast<int>(std::lround(pickedAngle * 10.0f)));

        active = true;
        return true;
    }

    // Trilinear interpolation over (Distance, Position, Angle) in [0, 1]^3.
    void interpolate(float distNorm, float posNorm, float angleNorm, std::vector<float>& out) const
    {
        out.assign(numFrames, 0.0f);
        if (!active || numFrames == 0 || distances.empty() || positions.empty() || angles.empty())
            return;

        auto axisCoord = [](const std::vector<int>& axis, float norm, size_t& i0, size_t& i1, float& t) {
            norm = std::max(0.0f, std::min(1.0f, norm));
            if (axis.size() <= 1) {
                i0 = i1 = 0;
                t = 0.0f;
                return;
            }
            const float f = norm * static_cast<float>(axis.size() - 1);
            i0 = static_cast<size_t>(f);
            i1 = std::min(i0 + 1, axis.size() - 1);
            t = f - static_cast<float>(i0);
        };

        size_t id0 = 0, id1 = 0, ip0 = 0, ip1 = 0, ia0 = 0, ia1 = 0;
        float wd = 0.f, wp = 0.f, wa = 0.f;
        axisCoord(distances, distNorm, id0, id1, wd);
        axisCoord(positions, posNorm, ip0, ip1, wp);
        axisCoord(angles, angleNorm, ia0, ia1, wa);

        const float dw[2] = { 1.0f - wd, wd };
        const float pw[2] = { 1.0f - wp, wp };
        const float aw[2] = { 1.0f - wa, wa };
        const size_t di[2] = { id0, id1 };
        const size_t pi[2] = { ip0, ip1 };
        const size_t ai[2] = { ia0, ia1 };

        float totalWeight = 0.0f;
        for (int a = 0; a < 2; ++a)
        {
            if (aw[a] <= 0.0f) continue;
            for (int d = 0; d < 2; ++d)
            {
                if (dw[d] <= 0.0f) continue;
                for (int p = 0; p < 2; ++p)
                {
                    const float w = aw[a] * dw[d] * pw[p];
                    if (w <= 0.0f) continue;

                    const auto key = std::make_tuple(positions[pi[p]], distances[di[d]], angles[ai[a]]);
                    auto it = cells.find(key);
                    if (it == cells.end()) continue;

                    const auto& ir = it->second;
                    totalWeight += w;
                    for (size_t i = 0; i < numFrames; ++i)
                        out[i] += w * ir[i];
                }
            }
        }

        if (totalWeight > 0.0f && std::abs(totalWeight - 1.0f) > 1e-5f)
        {
            const float inv = 1.0f / totalWeight;
            for (size_t i = 0; i < numFrames; ++i)
                out[i] *= inv;
        }
        else if (totalWeight == 0.0f && !cells.empty())
        {
            out = cells.begin()->second;
        }
    }

private:
    bool active = false;
    unsigned int sampleRate = 0;
    size_t numFrames = 0;
    std::string micName;
    std::vector<int> positions;
    std::vector<int> distances;
    std::vector<int> angles;
    std::map<std::tuple<int, int, int>, std::vector<float>> cells;
};
