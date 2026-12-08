/*
  ==============================================================================

    PitchShifter.h
    PitchTunePlugin
    Copyright (c) 2026 28futaba

    This file is part of PitchTunePlugin, licensed under GNU GPL v3.0 (or AGPL v3.0).

  ==============================================================================
*/

#pragma once

#include <cstdint>
#include <vector>

/**
    A real-time monophonic pitch shifter using WSOLA-style waveform-aligned
    crossfading, Catmull-Rom cubic interpolation, and stationary zero-shift parking.
    Used in non-ARA real-time fallback mode.
*/
class PitchShifter
{
public:
    PitchShifter();
    ~PitchShifter();

    /** Prepares the buffer and parameters for processing. */
    void prepare (double sampleRate, int maxBlockSize);

    /** Sets the target pitch shift in semitones (e.g. +1.0 for a half step up, -2.0 for a whole step down). */
    void setPitchShift (float semitones);

    /** Processes a block of samples (mono). */
    void process (const float* inputSamples, float* outputSamples, int numSamples);

    /** Resets the internal state. */
    void reset();

    /** Returns the constant center-tap delay latency in samples (~31ms). */
    int getLatencySamples() const noexcept;

    /** Resets the delay line and pre-fills it with lookahead samples. */
    void prime (const float* samples, int numSamples) noexcept;

private:
    float readDelayLineCubic (float delayInSamples) const noexcept;
    float findBestAlignedDelay (float refDelay, float searchMinDelay, float searchMaxDelay) const noexcept;

    double sampleRate { 44100.0 };
    float pitchShiftSemitones { 0.0f };
    float pitchShiftRatio { 1.0f };

    // Circular delay buffer
    std::vector<float> delayBuffer;
    int bufferSize { 16384 };
    int writeIndex { 0 };

    // WSOLA geometry (in samples, scaled to sampleRate in prepare())
    float minDelaySamples { 16.0f };
    float lowTriggerSamples { 617.0f };
    float centerDelaySamples { 1367.0f };
    float highTriggerSamples { 2117.0f };
    int minJumpSamples { 617 };
    int maxJumpSamples { 1499 };
    int xfadeLengthSamples { 441 };
    int corrWindowSamples { 353 };

    // Active tap and WSOLA crossfade state
    float activeDelay { 1367.0f };
    float incomingDelay { 1367.0f };
    bool isCrossfading { false };
    int xfadePos { 0 };
    int activeXfadeLen { 441 };
    bool recenteredForZeroShift { true };
    float recentEnergy { 0.0f };
};

//==============================================================================
/**
    Single-pass ARA 2.0 integrated pitch + time-warp WSOLA engine.
    Reads directly from a local source sample window around the warped timeline
    position using 4-point Catmull-Rom cubic interpolation and normalized
    cross-correlation WSOLA crossfades, achieving:
      - Simultaneous pitch shifting, time stretching/sliding, and sample-rate conversion in 1 pass
      - Exact 0 ms output latency (no lookahead delay line required)
      - 100% stereo L/R phase lock via shared tap positions
      - Bit-clean single-tap stationary playback on unedited or slid-only regions
*/
class AraTimePitchEngine
{
public:
    AraTimePitchEngine();
    ~AraTimePitchEngine() = default;

    /** Configures playback and audio-source sample rates. */
    void prepare (double playbackSampleRate, double sourceSampleRate) noexcept;

    /** Resets tap state cleanly to start playback at initialSourceSamplePos. */
    void reset (double initialSourceSamplePos = 0.0) noexcept;

    /** Marks the engine uninitialized so the next block snaps cleanly to target position. */
    void invalidate() noexcept;

    bool isInitialized() const noexcept { return initialized; }
    double getCurrentSourcePos() const noexcept { return activeSrcPos; }
    double getMinActiveSourcePos() const noexcept;
    double getMaxActiveSourcePos() const noexcept;
    void setInitialSmoothedShift (float semitones) noexcept;

    /**
        Renders numSamples output frames, adding into outChannels[ch][outStartOffset..outStartOffset+numSamples-1].
        targetSourceSamples[0..numSamples-1] holds the warped source sample index for each output sample.
        targetPitchSemitones[0..numSamples-1] holds the target pitch shift in semitones.
    */
    void processBlock (const float* const* sourceWindowChannels,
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
                       int fadeInTotalSamples) noexcept;

private:
    static float readWindowCubic (const float* channelData,
                                  int64_t windowStartSample,
                                  int windowNumSamples,
                                  double samplePos) noexcept;

    double findBestAlignedSourcePos (const float* refChannelData,
                                     int64_t windowStartSample,
                                     int windowNumSamples,
                                     double refPos,
                                     double searchMinPos,
                                     double searchMaxPos) const noexcept;

    double playbackRate { 44100.0 };
    double sourceRate { 44100.0 };
    double rateRatio { 1.0 };

    // WSOLA geometry (in source samples, crossfade in playback samples)
    double maxDriftSrc { 750.0 };
    double minJumpSrc { 617.0 };
    double searchSpanSrc { 882.0 };
    int corrWindowSrc { 353 };
    int xfadeLenPlayback { 441 };

    // Shared stereo-locked tap state
    bool initialized { false };
    double activeSrcPos { 0.0 };
    double incomingSrcPos { 0.0 };
    bool isCrossfading { false };
    int xfadePos { 0 };
    int activeXfadeLen { 441 };
    bool recenteredForIdle { true };
    float smoothedShiftSemitones { 0.0f };
    float recentEnergy { 0.0f };
};
