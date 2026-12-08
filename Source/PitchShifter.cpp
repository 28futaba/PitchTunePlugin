/*
  ==============================================================================

    PitchShifter.cpp
    PitchTunePlugin
    Copyright (c) 2026 28futaba

    This file is part of PitchTunePlugin, licensed under GNU GPL v3.0 (or AGPL v3.0).

  ==============================================================================
*/

#include "PitchShifter.h"
#include <cmath>
#include <algorithm>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

PitchShifter::PitchShifter()
{
    prepare (44100.0, 512);
}

PitchShifter::~PitchShifter()
{
}

void PitchShifter::prepare (double sampleRateIn, int maxBlockSize)
{
    (void) maxBlockSize;

    sampleRate = (sampleRateIn > 0.0 && std::isfinite (sampleRateIn)) ? sampleRateIn : 44100.0;
    bufferSize = std::max (16384, static_cast<int> (std::ceil (sampleRate * 0.25)) + 256);

    minDelaySamples = 16.0f;
    lowTriggerSamples = static_cast<float> (std::round (sampleRate * 0.014));
    centerDelaySamples = static_cast<float> (std::round (sampleRate * 0.031));
    highTriggerSamples = static_cast<float> (std::round (sampleRate * 0.048));
    minJumpSamples = std::max (64, static_cast<int> (std::round (sampleRate * 0.014)));
    maxJumpSamples = std::max (minJumpSamples + 64, static_cast<int> (std::round (sampleRate * 0.034)));
    xfadeLengthSamples = std::max (64, static_cast<int> (std::round (sampleRate * 0.010)));
    corrWindowSamples = std::max (64, static_cast<int> (std::round (sampleRate * 0.008)));

    delayBuffer.assign (static_cast<size_t> (bufferSize), 0.0f);
    writeIndex = 0;

    activeDelay = centerDelaySamples;
    incomingDelay = centerDelaySamples;
    isCrossfading = false;
    xfadePos = 0;
    activeXfadeLen = xfadeLengthSamples;
    recenteredForZeroShift = true;
    recentEnergy = 0.0f;

    pitchShiftSemitones = 0.0f;
    pitchShiftRatio = 1.0f;
}

void PitchShifter::setPitchShift (float semitones)
{
    if (! std::isfinite (semitones))
        semitones = 0.0f;

    pitchShiftSemitones = std::clamp (semitones, -12.0f, 12.0f);
    pitchShiftRatio = std::pow (2.0f, pitchShiftSemitones / 12.0f);
}

void PitchShifter::reset()
{
    std::fill (delayBuffer.begin(), delayBuffer.end(), 0.0f);
    writeIndex = 0;
    activeDelay = centerDelaySamples;
    incomingDelay = centerDelaySamples;
    isCrossfading = false;
    xfadePos = 0;
    activeXfadeLen = xfadeLengthSamples;
    recenteredForZeroShift = true;
    recentEnergy = 0.0f;
}

int PitchShifter::getLatencySamples() const noexcept
{
    return static_cast<int> (std::round (centerDelaySamples));
}

void PitchShifter::prime (const float* samples, int numSamples) noexcept
{
    if (delayBuffer.empty() || bufferSize <= 0)
        return;

    std::fill (delayBuffer.begin(), delayBuffer.end(), 0.0f);
    writeIndex = 0;
    activeDelay = centerDelaySamples;
    incomingDelay = centerDelaySamples;
    isCrossfading = false;
    xfadePos = 0;
    activeXfadeLen = xfadeLengthSamples;
    recenteredForZeroShift = true;
    recentEnergy = 0.0f;

    if (samples == nullptr || numSamples <= 0)
        return;

    const int startIdx = std::max (0, numSamples - bufferSize);
    for (int i = startIdx; i < numSamples; ++i)
    {
        const float s = samples[i];
        const float finiteSample = std::isfinite (s) ? s : 0.0f;
        delayBuffer[static_cast<size_t> (writeIndex)] = finiteSample;
        writeIndex = (writeIndex + 1) % bufferSize;
        recentEnergy = 0.995f * recentEnergy + 0.005f * (finiteSample * finiteSample);
    }
}

float PitchShifter::readDelayLineCubic (float delayInSamples) const noexcept
{
    if (delayBuffer.empty() || bufferSize <= 4 || ! std::isfinite (delayInSamples))
        return 0.0f;

    const float fBufSize = static_cast<float> (bufferSize);
    float readPos = std::fmod (static_cast<float> (writeIndex) - delayInSamples, fBufSize);
    if (readPos < 0.0f)
        readPos += fBufSize;

    int idx1 = static_cast<int> (std::floor (readPos));
    const float frac = std::clamp (readPos - static_cast<float> (idx1), 0.0f, 1.0f);
    idx1 %= bufferSize;
    if (idx1 < 0)
        idx1 += bufferSize;

    const int idx0 = (idx1 - 1 + bufferSize) % bufferSize;
    const int idx2 = (idx1 + 1) % bufferSize;
    const int idx3 = (idx1 + 2) % bufferSize;

    const float y0 = delayBuffer[static_cast<size_t> (idx0)];
    const float y1 = delayBuffer[static_cast<size_t> (idx1)];
    const float y2 = delayBuffer[static_cast<size_t> (idx2)];
    const float y3 = delayBuffer[static_cast<size_t> (idx3)];

    // Catmull-Rom cubic Hermite interpolation
    const float a0 = -0.5f * y0 + 1.5f * y1 - 1.5f * y2 + 0.5f * y3;
    const float a1 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3;
    const float a2 = -0.5f * y0 + 0.5f * y2;
    const float a3 = y1;

    const float out = ((a0 * frac + a1) * frac + a2) * frac + a3;
    return std::isfinite (out) ? out : 0.0f;
}

float PitchShifter::findBestAlignedDelay (float refDelay, float searchMinDelay, float searchMaxDelay) const noexcept
{
    const float maxAllowed = static_cast<float> (bufferSize - 16);
    const float clampedMin = std::clamp (searchMinDelay, minDelaySamples, maxAllowed);
    const float clampedMax = std::clamp (searchMaxDelay, clampedMin, maxAllowed);

    if (delayBuffer.empty() || bufferSize <= 32 || clampedMax <= clampedMin + 1.0f)
        return clampedMin;

    const int refBase = std::clamp (static_cast<int> (std::llround (refDelay)), 8, bufferSize - 16);
    const int minInt = static_cast<int> (std::ceil (clampedMin));
    const int maxInt = static_cast<int> (std::floor (clampedMax));
    if (maxInt <= minInt)
        return clampedMin;

    // Keep refDelay - k and candDelay - k >= 4 so cubic taps never wrap across writeIndex
    const int maxSafeCorr = std::min (refBase, minInt) - 4;
    const int corrLen = std::min (corrWindowSamples, maxSafeCorr);
    if (corrLen < 16)
        return std::clamp (0.5f * (clampedMin + clampedMax), minDelaySamples, maxAllowed);

    auto readAtIntDelay = [this] (int d) noexcept -> float
    {
        int idx = writeIndex - d;
        while (idx < 0)
            idx += bufferSize;
        if (idx >= bufferSize)
            idx %= bufferSize;
        return delayBuffer[static_cast<size_t> (idx)];
    };

    auto scoreCandidate = [&] (int candDelay, int stride) noexcept -> float
    {
        float dot = 0.0f;
        float refE = 0.0f;
        float candE = 0.0f;

        for (int k = 0; k < corrLen; k += stride)
        {
            const float r = readAtIntDelay (refBase - k);
            const float c = readAtIntDelay (candDelay - k);
            dot += r * c;
            refE += r * r;
            candE += c * c;
        }

        if (refE < 1e-8f)
            return 2.0f; // Sentinel for silent reference signal

        return dot / std::sqrt (refE * candE + 1e-12f);
    };

    float refCoarseEnergy = 0.0f;
    for (int k = 0; k < corrLen; k += 4)
    {
        const float r = readAtIntDelay (refBase - k);
        refCoarseEnergy += r * r;
    }

    if (refCoarseEnergy < 1e-8f)
        return std::clamp (0.5f * (clampedMin + clampedMax), minDelaySamples, maxAllowed);

    int bestCoarse = (minInt + maxInt) / 2;
    float bestCoarseScore = -2.0f;

    for (int cand = minInt; cand <= maxInt; cand += 4)
    {
        const float score = scoreCandidate (cand, 4);
        if (score > bestCoarseScore)
        {
            bestCoarseScore = score;
            bestCoarse = cand;
        }
    }

    const int fineStart = std::max (minInt, bestCoarse - 4);
    const int fineEnd = std::min (maxInt, bestCoarse + 4);
    int bestFine = bestCoarse;
    float bestFineScore = -2.0f;

    for (int cand = fineStart; cand <= fineEnd; ++cand)
    {
        const float score = scoreCandidate (cand, 2);
        if (score > bestFineScore)
        {
            bestFineScore = score;
            bestFine = cand;
        }
    }

    return std::clamp (static_cast<float> (bestFine), minDelaySamples, maxAllowed);
}

void PitchShifter::process (const float* inputSamples, float* outputSamples, int numSamples)
{
    if (delayBuffer.empty() || bufferSize <= 32 || numSamples <= 0
        || inputSamples == nullptr || outputSamples == nullptr)
        return;

    const float maxDelay = static_cast<float> (bufferSize - 16);
    const float maxSearchUpper = static_cast<float> (bufferSize - 32);

    const bool nearZeroShift = (std::abs (pitchShiftSemitones) < 0.005f);
    if (! nearZeroShift)
        recenteredForZeroShift = false;

    const float effectiveRatio = nearZeroShift ? 1.0f : pitchShiftRatio;
    float delayDelta = 1.0f - effectiveRatio;
    if (! std::isfinite (delayDelta))
        delayDelta = 0.0f;

    if (! std::isfinite (activeDelay))
        activeDelay = centerDelaySamples;
    if (! std::isfinite (incomingDelay))
        incomingDelay = centerDelaySamples;

    for (int i = 0; i < numSamples; ++i)
    {
        // Must preserve raw input before overwriting outputSamples (in-place buffer safety)
        const float rawIn = inputSamples[i];
        const float inSample = std::isfinite (rawIn) ? rawIn : 0.0f;
        recentEnergy = 0.995f * recentEnergy + 0.005f * (inSample * inSample);

        if (! isCrossfading)
        {
            if (delayDelta < 0.0f && activeDelay <= lowTriggerSamples)
            {
                // Shifting pitch UP: delay is shrinking, jump backward in delay
                const float dynMinJump = std::max (
                    static_cast<float> (minJumpSamples),
                    (-delayDelta) * static_cast<float> (xfadeLengthSamples) + 0.004f * static_cast<float> (sampleRate));
                const float sMin = std::min (maxSearchUpper, activeDelay + dynMinJump);
                const float sMax = std::min (maxSearchUpper, activeDelay + static_cast<float> (maxJumpSamples));
                incomingDelay = findBestAlignedDelay (activeDelay, sMin, std::max (sMin, sMax));
                isCrossfading = true;
                xfadePos = 0;
                activeXfadeLen = std::max (32, xfadeLengthSamples);
            }
            else if (delayDelta > 0.0f && activeDelay >= highTriggerSamples)
            {
                // Shifting pitch DOWN: delay is growing, jump forward in delay
                const float sMin = std::max (lowTriggerSamples, activeDelay - static_cast<float> (maxJumpSamples));
                const float sMax = std::max (sMin, activeDelay - static_cast<float> (minJumpSamples));
                incomingDelay = findBestAlignedDelay (activeDelay, sMin, sMax);
                isCrossfading = true;
                xfadePos = 0;
                activeXfadeLen = std::max (32, xfadeLengthSamples);
            }
            else if (nearZeroShift && ! recenteredForZeroShift)
            {
                if (recentEnergy < 1e-6f && std::abs (activeDelay - centerDelaySamples) > 1.0f)
                {
                    activeDelay = centerDelaySamples;
                    incomingDelay = centerDelaySamples;
                    recenteredForZeroShift = true;
                }
                else if (std::abs (activeDelay - centerDelaySamples) > 0.004f * static_cast<float> (sampleRate))
                {
                    const float halfSpan = 0.010f * static_cast<float> (sampleRate);
                    const float sMin = std::max (lowTriggerSamples, centerDelaySamples - halfSpan);
                    const float sMax = std::min (highTriggerSamples, centerDelaySamples + halfSpan);
                    incomingDelay = findBestAlignedDelay (activeDelay, sMin, std::max (sMin, sMax));
                    isCrossfading = true;
                    xfadePos = 0;
                    activeXfadeLen = std::max (32, xfadeLengthSamples);
                    recenteredForZeroShift = true;
                }
                else
                {
                    recenteredForZeroShift = true;
                }
            }
        }

        float outSample = 0.0f;

        if (isCrossfading)
        {
            const float outActive = readDelayLineCubic (activeDelay);
            const float outIncoming = readDelayLineCubic (incomingDelay);
            const float t = static_cast<float> (xfadePos) / static_cast<float> (std::max (1, activeXfadeLen));
            const float wIn = 0.5f * (1.0f - std::cos (static_cast<float> (M_PI) * t));
            outSample = (1.0f - wIn) * outActive + wIn * outIncoming;

            activeDelay = std::clamp (activeDelay + delayDelta, minDelaySamples, maxDelay);
            incomingDelay = std::clamp (incomingDelay + delayDelta, minDelaySamples, maxDelay);

            if (++xfadePos >= activeXfadeLen)
            {
                activeDelay = incomingDelay;
                isCrossfading = false;
                xfadePos = 0;
            }
        }
        else
        {
            outSample = readDelayLineCubic (activeDelay);
            activeDelay = std::clamp (activeDelay + delayDelta, minDelaySamples, maxDelay);
        }

        outputSamples[i] = std::isfinite (outSample) ? outSample : 0.0f;

        delayBuffer[static_cast<size_t> (writeIndex)] = inSample;
        writeIndex = (writeIndex + 1) % bufferSize;
    }
}

//==============================================================================
// AraTimePitchEngine Implementation (Single-Pass Integrated Pitch + Timing WSOLA)
//==============================================================================

AraTimePitchEngine::AraTimePitchEngine()
{
    prepare (44100.0, 44100.0);
}

void AraTimePitchEngine::prepare (double playbackSampleRate, double sourceSampleRate) noexcept
{
    playbackRate = (playbackSampleRate > 0.0 && std::isfinite (playbackSampleRate)) ? playbackSampleRate : 44100.0;
    sourceRate = (sourceSampleRate > 0.0 && std::isfinite (sourceSampleRate)) ? sourceSampleRate : playbackRate;
    rateRatio = sourceRate / playbackRate;

    maxDriftSrc = 0.017 * sourceRate;
    minJumpSrc = 0.014 * sourceRate;
    searchSpanSrc = 0.020 * sourceRate;
    corrWindowSrc = std::max (64, static_cast<int> (std::round (0.008 * sourceRate)));
    xfadeLenPlayback = std::max (64, static_cast<int> (std::round (0.010 * playbackRate)));
    activeXfadeLen = xfadeLenPlayback;
}

void AraTimePitchEngine::reset (double initialSourceSamplePos) noexcept
{
    const double safePos = std::isfinite (initialSourceSamplePos) ? initialSourceSamplePos : 0.0;
    activeSrcPos = safePos;
    incomingSrcPos = safePos;
    isCrossfading = false;
    xfadePos = 0;
    activeXfadeLen = xfadeLenPlayback;
    recenteredForIdle = true;
    recentEnergy = 0.0f;
    initialized = true;
}

void AraTimePitchEngine::invalidate() noexcept
{
    initialized = false;
    isCrossfading = false;
    xfadePos = 0;
    recenteredForIdle = true;
    recentEnergy = 0.0f;
}

double AraTimePitchEngine::getMinActiveSourcePos() const noexcept
{
    if (! initialized)
        return 0.0;
    return isCrossfading ? std::min (activeSrcPos, incomingSrcPos) : activeSrcPos;
}

double AraTimePitchEngine::getMaxActiveSourcePos() const noexcept
{
    if (! initialized)
        return 0.0;
    return isCrossfading ? std::max (activeSrcPos, incomingSrcPos) : activeSrcPos;
}

void AraTimePitchEngine::setInitialSmoothedShift (float semitones) noexcept
{
    smoothedShiftSemitones = std::isfinite (semitones) ? std::clamp (semitones, -12.0f, 12.0f) : 0.0f;
}

float AraTimePitchEngine::readWindowCubic (const float* channelData,
                                           int64_t windowStartSample,
                                           int windowNumSamples,
                                           double samplePos) noexcept
{
    if (channelData == nullptr || windowNumSamples <= 0 || ! std::isfinite (samplePos))
        return 0.0f;

    const double relPos = samplePos - static_cast<double> (windowStartSample);
    if (relPos < 0.0 || relPos >= static_cast<double> (windowNumSamples))
        return 0.0f;

    const int i1 = static_cast<int> (std::floor (relPos));
    const float frac = std::clamp (static_cast<float> (relPos - static_cast<double> (i1)), 0.0f, 1.0f);

    auto getSample = [channelData, windowNumSamples] (int idx) noexcept -> float
    {
        if (idx < 0 || idx >= windowNumSamples)
            return 0.0f;
        return channelData[idx];
    };

    const float y0 = getSample (i1 - 1);
    const float y1 = getSample (i1);
    const float y2 = getSample (i1 + 1);
    const float y3 = getSample (i1 + 2);

    const float a0 = -0.5f * y0 + 1.5f * y1 - 1.5f * y2 + 0.5f * y3;
    const float a1 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3;
    const float a2 = -0.5f * y0 + 0.5f * y2;
    const float a3 = y1;

    const float out = ((a0 * frac + a1) * frac + a2) * frac + a3;
    return std::isfinite (out) ? out : 0.0f;
}

double AraTimePitchEngine::findBestAlignedSourcePos (const float* refChannelData,
                                                     int64_t windowStartSample,
                                                     int windowNumSamples,
                                                     double refPos,
                                                     double searchMinPos,
                                                     double searchMaxPos) const noexcept
{
    if (refChannelData == nullptr || windowNumSamples <= 32 || ! std::isfinite (refPos))
        return 0.5 * (searchMinPos + searchMaxPos);

    const double safeMinD = static_cast<double> (windowStartSample + 4);
    const double safeMaxD = static_cast<double> (windowStartSample + static_cast<int64_t> (windowNumSamples)
                                                 - static_cast<int64_t> (corrWindowSrc) - 4);
    if (safeMaxD <= safeMinD + 1.0)
        return std::clamp (0.5 * (searchMinPos + searchMaxPos),
                           static_cast<double> (windowStartSample),
                           static_cast<double> (windowStartSample + std::max (0, windowNumSamples - 1)));

    const double clampedMin = std::clamp (searchMinPos, safeMinD, safeMaxD);
    const double clampedMax = std::clamp (searchMaxPos, clampedMin, safeMaxD);
    if (clampedMax <= clampedMin + 1.0)
        return clampedMin;

    const int64_t refInt = static_cast<int64_t> (std::floor (refPos));
    const double refFrac = refPos - static_cast<double> (refInt);
    const int64_t availRef = (windowStartSample + static_cast<int64_t> (windowNumSamples)) - refInt - 2;
    const int corrLen = static_cast<int> (std::min<int64_t> (corrWindowSrc, availRef));

    if (refInt < windowStartSample || corrLen < 16)
        return std::clamp (0.5 * (clampedMin + clampedMax), safeMinD, safeMaxD);

    const int64_t minInt = static_cast<int64_t> (std::ceil (clampedMin));
    const int64_t maxInt = static_cast<int64_t> (std::floor (clampedMax));
    if (maxInt <= minInt)
        return clampedMin;

    const int64_t refRel = refInt - windowStartSample;

    float refCoarseEnergy = 0.0f;
    for (int k = 0; k < corrLen; k += 4)
    {
        const float r = refChannelData[refRel + k];
        refCoarseEnergy += r * r;
    }

    if (refCoarseEnergy < 1e-8f)
        return std::clamp (0.5 * (clampedMin + clampedMax), safeMinD, safeMaxD);

    auto scoreCandidate = [&] (int64_t candInt, int stride) noexcept -> float
    {
        const int64_t candRel = candInt - windowStartSample;
        float dot = 0.0f;
        float refE = 0.0f;
        float candE = 0.0f;

        for (int k = 0; k < corrLen; k += stride)
        {
            const float r = refChannelData[refRel + k];
            const float c = refChannelData[candRel + k];
            dot += r * c;
            refE += r * r;
            candE += c * c;
        }

        if (refE < 1e-8f)
            return 2.0f;

        return dot / std::sqrt (refE * candE + 1e-12f);
    };

    int64_t bestCoarse = (minInt + maxInt) / 2;
    float bestCoarseScore = -2.0f;

    for (int64_t cand = minInt; cand <= maxInt; cand += 4)
    {
        const float score = scoreCandidate (cand, 4);
        if (score > bestCoarseScore)
        {
            bestCoarseScore = score;
            bestCoarse = cand;
        }
    }

    const int64_t fineStart = std::max (minInt, bestCoarse - 4);
    const int64_t fineEnd = std::min (maxInt, bestCoarse + 4);
    int64_t bestFine = bestCoarse;
    float bestFineScore = -2.0f;

    for (int64_t cand = fineStart; cand <= fineEnd; ++cand)
    {
        const float score = scoreCandidate (cand, 2);
        if (score > bestFineScore)
        {
            bestFineScore = score;
            bestFine = cand;
        }
    }

    return std::clamp (static_cast<double> (bestFine) + refFrac, safeMinD, safeMaxD);
}

void AraTimePitchEngine::processBlock (const float* const* sourceWindowChannels,
                                       int numSourceChannels,
                                       int64_t windowStartSample,
                                       int windowNumSamples,
                                       float* const* outChannels,
                                       int outStartOffset,
                                       int numOutChannels,
                                       int numSamples,
                                       const double* targetSourceSamples,
                                       const float* targetPitchSemitones,
                                       float pitchSmoothCoeff,
                                       int& fadeInSamplesRemaining,
                                       int fadeInTotalSamples) noexcept
{
    if (sourceWindowChannels == nullptr || outChannels == nullptr
        || targetSourceSamples == nullptr || targetPitchSemitones == nullptr
        || numSourceChannels <= 0 || numOutChannels <= 0 || numSamples <= 0 || windowNumSamples <= 0)
        return;

    const float* refChannel = sourceWindowChannels[0];
    if (refChannel == nullptr)
        return;

    const bool isMonoSource = (numSourceChannels == 1);

    for (int i = 0; i < numSamples; ++i)
    {
        float targetShift = targetPitchSemitones[i];
        if (! std::isfinite (targetShift))
            targetShift = 0.0f;
        targetShift = std::clamp (targetShift, -12.0f, 12.0f);

        smoothedShiftSemitones = pitchSmoothCoeff * smoothedShiftSemitones + (1.0f - pitchSmoothCoeff) * targetShift;
        if (! std::isfinite (smoothedShiftSemitones))
            smoothedShiftSemitones = 0.0f;

        const bool nearZeroShift = (std::abs (smoothedShiftSemitones) < 0.005f);
        const double pitchRatio = nearZeroShift ? 1.0 : std::pow (2.0, static_cast<double> (smoothedShiftSemitones) / 12.0);
        const double readStep = pitchRatio * rateRatio;

        const double targetPos = std::isfinite (targetSourceSamples[i]) ? targetSourceSamples[i] : 0.0;
        double targetStep = rateRatio;
        if (i + 1 < numSamples && std::isfinite (targetSourceSamples[i + 1]))
            targetStep = targetSourceSamples[i + 1] - targetPos;
        else if (i > 0 && std::isfinite (targetSourceSamples[i - 1]))
            targetStep = targetPos - targetSourceSamples[i - 1];

        if (! initialized)
        {
            activeSrcPos = targetPos;
            incomingSrcPos = targetPos;
            isCrossfading = false;
            xfadePos = 0;
            recenteredForIdle = true;
            initialized = true;
        }

        const double drift = activeSrcPos - targetPos;
        const double driftRate = readStep - targetStep;
        const bool nearIdle = (std::abs (driftRate) < 0.002 * rateRatio);
        if (! nearIdle)
            recenteredForIdle = false;

        if (! isCrossfading)
        {
            if (std::abs (drift) > 0.060 * sourceRate)
            {
                // Live timing drag or large discontinuity: crossfade cleanly onto target position
                const double halfSpan = 0.010 * sourceRate;
                incomingSrcPos = findBestAlignedSourcePos (refChannel, windowStartSample, windowNumSamples,
                                                           activeSrcPos, targetPos - halfSpan, targetPos + halfSpan);
                isCrossfading = true;
                xfadePos = 0;
                activeXfadeLen = std::max (32, xfadeLenPlayback);
                recenteredForIdle = true;
            }
            else if (drift >= maxDriftSrc && driftRate > 0.0)
            {
                // Read cursor ahead of warped timeline: jump backward to phase-locked waveform match
                const double xfadeAdvance = driftRate * static_cast<double> (xfadeLenPlayback);
                const double sMax = activeSrcPos - std::max (minJumpSrc, xfadeAdvance + 0.004 * sourceRate);
                const double sMin = sMax - searchSpanSrc;
                incomingSrcPos = findBestAlignedSourcePos (refChannel, windowStartSample, windowNumSamples,
                                                           activeSrcPos, sMin, sMax);
                isCrossfading = true;
                xfadePos = 0;
                activeXfadeLen = std::max (32, xfadeLenPlayback);
            }
            else if (drift <= -maxDriftSrc && driftRate < 0.0)
            {
                // Read cursor behind warped timeline: jump forward to phase-locked waveform match
                const double xfadeRetreat = (-driftRate) * static_cast<double> (xfadeLenPlayback);
                const double sMin = activeSrcPos + std::max (minJumpSrc, xfadeRetreat + 0.004 * sourceRate);
                const double sMax = sMin + searchSpanSrc;
                incomingSrcPos = findBestAlignedSourcePos (refChannel, windowStartSample, windowNumSamples,
                                                           activeSrcPos, sMin, sMax);
                isCrossfading = true;
                xfadePos = 0;
                activeXfadeLen = std::max (32, xfadeLenPlayback);
            }
            else if (nearIdle && ! recenteredForIdle)
            {
                if (recentEnergy < 1e-6f && std::abs (drift) > 1.0)
                {
                    activeSrcPos = targetPos;
                    incomingSrcPos = targetPos;
                    recenteredForIdle = true;
                }
                else if (std::abs (drift) > 0.004 * sourceRate)
                {
                    const double halfSpan = 0.010 * sourceRate;
                    incomingSrcPos = findBestAlignedSourcePos (refChannel, windowStartSample, windowNumSamples,
                                                               activeSrcPos, targetPos - halfSpan, targetPos + halfSpan);
                    isCrossfading = true;
                    xfadePos = 0;
                    activeXfadeLen = std::max (32, xfadeLenPlayback);
                    recenteredForIdle = true;
                }
                else
                {
                    recenteredForIdle = true;
                }
            }
        }

        float fadeGain = 1.0f;
        if (fadeInSamplesRemaining > 0)
        {
            const int elapsed = fadeInTotalSamples - fadeInSamplesRemaining;
            const float progress = static_cast<float> (elapsed + 1) / static_cast<float> (std::max (1, fadeInTotalSamples));
            fadeGain = 0.5f * (1.0f - std::cos (static_cast<float> (M_PI) * std::clamp (progress, 0.0f, 1.0f)));
            --fadeInSamplesRemaining;
        }

        float wIn = 0.0f;
        if (isCrossfading)
        {
            const float t = static_cast<float> (xfadePos) / static_cast<float> (std::max (1, activeXfadeLen));
            wIn = 0.5f * (1.0f - std::cos (static_cast<float> (M_PI) * t));
        }

        if (isMonoSource)
        {
            float sampleOut = 0.0f;
            if (isCrossfading)
            {
                const float a = readWindowCubic (refChannel, windowStartSample, windowNumSamples, activeSrcPos);
                const float b = readWindowCubic (refChannel, windowStartSample, windowNumSamples, incomingSrcPos);
                sampleOut = (1.0f - wIn) * a + wIn * b;
            }
            else
            {
                sampleOut = readWindowCubic (refChannel, windowStartSample, windowNumSamples, activeSrcPos);
            }

            if (! std::isfinite (sampleOut))
                sampleOut = 0.0f;

            recentEnergy = 0.995f * recentEnergy + 0.005f * (sampleOut * sampleOut);
            const float scaledOut = sampleOut * fadeGain;

            for (int ch = 0; ch < numOutChannels; ++ch)
            {
                if (outChannels[ch] != nullptr)
                    outChannels[ch][outStartOffset + i] += scaledOut;
            }
        }
        else
        {
            for (int ch = 0; ch < numOutChannels; ++ch)
            {
                const int srcCh = std::min (ch, numSourceChannels - 1);
                const float* srcPtr = sourceWindowChannels[srcCh];
                float sampleOut = 0.0f;

                if (isCrossfading)
                {
                    const float a = readWindowCubic (srcPtr, windowStartSample, windowNumSamples, activeSrcPos);
                    const float b = readWindowCubic (srcPtr, windowStartSample, windowNumSamples, incomingSrcPos);
                    sampleOut = (1.0f - wIn) * a + wIn * b;
                }
                else
                {
                    sampleOut = readWindowCubic (srcPtr, windowStartSample, windowNumSamples, activeSrcPos);
                }

                if (! std::isfinite (sampleOut))
                    sampleOut = 0.0f;

                if (ch == 0)
                    recentEnergy = 0.995f * recentEnergy + 0.005f * (sampleOut * sampleOut);

                if (outChannels[ch] != nullptr)
                    outChannels[ch][outStartOffset + i] += sampleOut * fadeGain;
            }
        }

        activeSrcPos += readStep;
        if (isCrossfading)
        {
            incomingSrcPos += readStep;
            if (++xfadePos >= activeXfadeLen)
            {
                activeSrcPos = incomingSrcPos;
                isCrossfading = false;
                xfadePos = 0;
            }
        }
    }
}
