/*
  ==============================================================================

    PianoRollComponent.cpp
    PitchTunePlugin
    Copyright (c) 2026 28futaba

    This file is part of PitchTunePlugin, licensed under GNU GPL v3.0 (or AGPL v3.0).

  ==============================================================================
*/

#include "PianoRollComponent.h"
#include <cmath>
#include <algorithm>

namespace
{
    constexpr float kEdgeHitZonePx = 7.0f;
    constexpr float kMinWidthForEdgeDragPx = 16.0f;
}

PianoRollComponent::PianoRollComponent (PitchTunePluginAudioProcessor& p)
    : processor (p)
{
    startTimerHz (30); // Refresh GUI at 30fps
}

PianoRollComponent::~PianoRollComponent()
{
    stopTimer();
   #if JUCE_WINDOWS
    tonePlayer.stop();
   #endif
}

void PianoRollComponent::setEditMode (EditMode mode)
{
    if (editMode != mode)
    {
        editMode = mode;
        repaint();
    }
}

void PianoRollComponent::setSnapDivision (SnapDivision div)
{
    if (snapDivision != div)
    {
        snapDivision = div;
        repaint();
    }
}

PianoRollComponent::MusicalGridInfo PianoRollComponent::getMusicalGridInfo() const noexcept
{
    MusicalGridInfo info;
    if (auto* doc = processor.getPitchDocumentController())
    {
        info.bpm = doc->getHostBpm();
        info.tsNum = doc->getHostTimeSigNumerator();
        info.tsDenom = doc->getHostTimeSigDenominator();
        info.gridOriginSec = doc->getHostGridOriginSeconds();
    }
    else
    {
        info.bpm = processor.getFallbackBpm();
        info.tsNum = processor.getFallbackTimeSigNumerator();
        info.tsDenom = processor.getFallbackTimeSigDenominator();
        info.gridOriginSec = processor.getFallbackGridOriginSeconds();
    }

    info.bpm = std::clamp (std::isfinite (info.bpm) ? info.bpm : 120.0, 20.0, 400.0);
    info.tsNum = std::clamp (info.tsNum, 1, 32);
    info.tsDenom = std::clamp (info.tsDenom, 1, 32);
    if (! std::isfinite (info.gridOriginSec))
        info.gridOriginSec = 0.0;

    info.quarterSec = 60.0 / info.bpm;
    info.beatSec = info.quarterSec * (4.0 / static_cast<double> (info.tsDenom));
    info.barSec = info.beatSec * static_cast<double> (info.tsNum);
    return info;
}

double PianoRollComponent::snapPlaybackTime (double playbackSec, bool bypassSnap) const noexcept
{
    if (bypassSnap || snapDivision == SnapDivision::Off)
        return playbackSec;

    const auto grid = getMusicalGridInfo();
    double stepSec = grid.quarterSec;
    if (snapDivision == SnapDivision::Eighth)
        stepSec = grid.quarterSec * 0.5;
    else if (snapDivision == SnapDivision::Sixteenth)
        stepSec = grid.quarterSec * 0.25;

    if (stepSec <= 1e-6)
        return playbackSec;

    return grid.gridOriginSec + std::round ((playbackSec - grid.gridOriginSec) / stepSec) * stepSec;
}

void PianoRollComponent::triggerAudition (int midiNote)
{
   #if JUCE_WINDOWS
    tonePlayer.playNote (midiNote);
   #endif
}

void PianoRollComponent::endAudition()
{
}

float PianoRollComponent::timeToX (double timeInSeconds) const noexcept
{
    return static_cast<float> (timeInSeconds) * pixelsPerSecond + keyboardWidth;
}

double PianoRollComponent::xToTime (float x) const noexcept
{
    return static_cast<double> (x - keyboardWidth) / pixelsPerSecond;
}

float PianoRollComponent::noteToY (int midiNote) const noexcept
{
    int noteOffset = midiNote - startNote;
    return static_cast<float> (numNotes - 1 - noteOffset) * noteHeight;
}

float PianoRollComponent::noteWithCentsToY (int midiNote, float centsOffset) const noexcept
{
    return noteToY (midiNote) - (centsOffset / 100.0f) * noteHeight;
}

float PianoRollComponent::pitchToY (float midiPitch) const noexcept
{
    float noteOffset = midiPitch - static_cast<float> (startNote);
    return (static_cast<float> (numNotes - 1) - noteOffset + 0.5f) * noteHeight;
}

int PianoRollComponent::yToNote (float y) const noexcept
{
    int row = static_cast<int> (y / noteHeight);
    return startNote + (numNotes - 1 - row);
}

void PianoRollComponent::paint (juce::Graphics& g)
{
    // Draw background
    g.fillAll (juce::Colour (0xff181822));

    const auto clipBounds = g.getClipBounds();
    const float clipX1 = static_cast<float> (clipBounds.getX());
    const float clipX2 = static_cast<float> (clipBounds.getRight());

    // Draw Grid Rows (Notes background)
    for (int note = startNote; note < startNote + numNotes; ++note)
    {
        float y = noteToY (note);
        int noteInOctave = note % 12;
        bool isBlackKey = (noteInOctave == 1 || noteInOctave == 3 || noteInOctave == 6 || noteInOctave == 8 || noteInOctave == 10);
        
        g.setColour (isBlackKey ? juce::Colour (0xff1f1f2a) : juce::Colour (0xff252535));
        g.fillRect (keyboardWidth, y, static_cast<float> (getWidth()) - keyboardWidth, noteHeight);
        
        g.setColour (juce::Colour (0xff12121a));
        g.drawHorizontalLine (static_cast<int> (y + noteHeight - 1), keyboardWidth, static_cast<float> (getWidth()));
    }

    // Draw DAW-synced Musical Bar / Beat / Sub-beat Grid
    const auto grid = getMusicalGridInfo();
    const double minVisTime = std::max (0.0, xToTime (std::max (keyboardWidth, clipX1)) - grid.barSec);
    const double maxVisTime = std::max (minVisTime + 1.0, xToTime (clipX2) + grid.barSec);

    // Sub-beats (1/16 or 1/8 when wide enough to stay readable)
    double subStepSec = 0.0;
    if (snapDivision == SnapDivision::Sixteenth || (grid.quarterSec * 0.25 * pixelsPerSecond >= 16.0))
        subStepSec = grid.quarterSec * 0.25;
    else if (snapDivision == SnapDivision::Eighth || (grid.quarterSec * 0.5 * pixelsPerSecond >= 14.0))
        subStepSec = grid.quarterSec * 0.5;

    if (subStepSec > 1e-6 && (subStepSec * pixelsPerSecond) >= 10.0)
    {
        g.setColour (juce::Colour (0xff212130));
        const int64_t kStart = static_cast<int64_t> (std::floor ((minVisTime - grid.gridOriginSec) / subStepSec));
        const int64_t kEnd   = static_cast<int64_t> (std::ceil  ((maxVisTime - grid.gridOriginSec) / subStepSec));
        for (int64_t k = kStart; k <= kEnd; ++k)
        {
            const double t = grid.gridOriginSec + static_cast<double> (k) * subStepSec;
            if (t < 0.0)
                continue;
            const float x = timeToX (t);
            if (x >= keyboardWidth && x <= clipX2)
                g.drawVerticalLine (static_cast<int> (std::round (x)), 0.0f, static_cast<float> (getHeight()));
        }
    }

    // Beats
    if (grid.beatSec > 1e-6 && (grid.beatSec * pixelsPerSecond) >= 8.0)
    {
        g.setColour (juce::Colour (0xff2c2c3f));
        const int64_t bStart = static_cast<int64_t> (std::floor ((minVisTime - grid.gridOriginSec) / grid.beatSec));
        const int64_t bEnd   = static_cast<int64_t> (std::ceil  ((maxVisTime - grid.gridOriginSec) / grid.beatSec));
        for (int64_t b = bStart; b <= bEnd; ++b)
        {
            const double t = grid.gridOriginSec + static_cast<double> (b) * grid.beatSec;
            if (t < 0.0)
                continue;
            const float x = timeToX (t);
            if (x >= keyboardWidth && x <= clipX2)
                g.drawVerticalLine (static_cast<int> (std::round (x)), 0.0f, static_cast<float> (getHeight()));
        }
    }

    // Bars with bar numbers & BPM indicator on Bar 1
    if (grid.barSec > 1e-6)
    {
        const int64_t barStart = static_cast<int64_t> (std::floor ((minVisTime - grid.gridOriginSec) / grid.barSec));
        const int64_t barEnd   = static_cast<int64_t> (std::ceil  ((maxVisTime - grid.gridOriginSec) / grid.barSec));
        const int barLabelStep = ((grid.barSec * pixelsPerSecond) < 34.0) ? 2 : 1;

        for (int64_t bar = barStart; bar <= barEnd; ++bar)
        {
            const double t = grid.gridOriginSec + static_cast<double> (bar) * grid.barSec;
            if (t < -1e-4)
                continue;

            const float x = timeToX (t);
            if (x < keyboardWidth - 1.0f || x > clipX2 + 1.0f)
                continue;

            g.setColour (juce::Colour (0xff41415a));
            g.drawVerticalLine (static_cast<int> (std::round (x)), 0.0f, static_cast<float> (getHeight()));

            if (bar >= 0 && (bar % barLabelStep) == 0)
            {
                g.setColour (juce::Colour (0xff8888a6));
                g.setFont (juce::FontOptions ("Inter", 10.0f, juce::Font::bold));
                juce::String label = juce::String (bar + 1);
                if (bar == 0)
                    label += "  (" + juce::String (static_cast<int> (std::round (grid.bpm))) + " BPM " + juce::String (grid.tsNum) + "/" + juce::String (grid.tsDenom) + ")";
                g.drawText (label, static_cast<int> (x + 4), 2, 130, 13, juce::Justification::left, false);
            }
        }
    }

    bool anyAnalyzing = false;

    // Fetch and Draw Playback Regions & Notes from Document Controller (lock-free via versioned UI cache)
    if (auto* documentController = processor.getPitchDocumentController())
    {
        const float correctionAmount = documentController->getPitchCorrectionAmount();
        const auto activeRegions = documentController->getActivePitchRegions();

        for (auto cacheIt = regionNoteCache.begin(); cacheIt != regionNoteCache.end(); )
        {
            if (std::find (activeRegions.begin(), activeRegions.end(), cacheIt->first) == activeRegions.end())
                cacheIt = regionNoteCache.erase (cacheIt);
            else
                ++cacheIt;
        }

        for (auto* pitchRegion : activeRegions)
        {
            if (pitchRegion == nullptr)
                continue;

            if (! pitchRegion->isAnalysisCompleted())
            {
                anyAnalyzing = true;
                continue;
            }

            const double modStart = pitchRegion->getStartInAudioModificationTime();
            const double modEnd = pitchRegion->getEndInAudioModificationTime();
            const bool hasValidModRange = (modEnd > modStart + 1e-4);

            auto& cacheEntry = regionNoteCache[pitchRegion];
            const uint64_t currentVersion = pitchRegion->getNotesVersion();
            if (! cacheEntry.initialized || cacheEntry.version != currentVersion)
            {
                cacheEntry.notes = pitchRegion->getNotesCopy();
                cacheEntry.version = currentVersion;
                cacheEntry.initialized = true;
            }

            const auto& regionNotes = cacheEntry.notes;

            for (size_t noteIdx = 0; noteIdx < regionNotes.size(); ++noteIdx)
            {
                const auto& note = regionNotes[noteIdx];

                if (hasValidModRange && (note.editedEndTime <= modStart || note.editedStartTime >= modEnd))
                    continue;

                const double visStartSrc = hasValidModRange ? std::max (note.editedStartTime, modStart) : note.editedStartTime;
                const double visEndSrc   = hasValidModRange ? std::min (note.editedEndTime, modEnd)     : note.editedEndTime;

                const float x1 = timeToX (pitchRegion->sourceToPlaybackTime (visStartSrc));
                const float x2 = timeToX (pitchRegion->sourceToPlaybackTime (visEndSrc));

                const float origX1 = timeToX (pitchRegion->sourceToPlaybackTime (hasValidModRange ? std::max (note.startTime, modStart) : note.startTime));
                const float origX2 = timeToX (pitchRegion->sourceToPlaybackTime (hasValidModRange ? std::min (note.endTime, modEnd) : note.endTime));

                if (std::max (x2, origX2) < clipX1 || std::min (x1, origX1) > clipX2)
                    continue;

                const float yTarget = noteWithCentsToY (note.targetMidiNote, note.targetCentsOffset);
                const float yOrig = noteToY (note.originalMidiNote);
                const float w = std::max (4.0f, x2 - x1);
                const float origW = std::max (4.0f, origX2 - origX1);

                const bool pitchEdited = (note.targetMidiNote != note.originalMidiNote || std::abs (note.targetCentsOffset) >= 0.5f);
                const bool timingEdited = (std::abs (note.editedStartTime - note.startTime) > 0.002
                                           || std::abs (note.editedEndTime - note.endTime) > 0.002);

                // Draw original ghost block if pitch OR timing was edited
                if (pitchEdited || timingEdited)
                {
                    g.setColour (juce::Colour (0x28ffffff));
                    g.fillRoundedRectangle (origX1, yOrig + 1.0f, origW, noteHeight - 2.0f, 4.0f);
                    g.setColour (juce::Colour (0x55ffffff));
                    g.drawRoundedRectangle (origX1, yOrig + 1.0f, origW, noteHeight - 2.0f, 4.0f, 1.0f);
                }

                // Determine block accent color
                const bool isDraggingThis = (activeDragRegion == pitchRegion && activeDragNoteIndex == static_cast<int> (noteIdx));
                const bool isTimingDrag = isDraggingThis && (activeDragKind == DragKind::MoveTiming
                                                             || activeDragKind == DragKind::StretchLeft
                                                             || activeDragKind == DragKind::StretchRight);

                juce::Colour noteColor (0xff00a6ff);
                if (isTimingDrag)
                    noteColor = juce::Colour (0xff00e5a0);
                else if (isDraggingThis)
                    noteColor = juce::Colour (0xff00e6ff);
                else if (timingEdited)
                    noteColor = juce::Colour (0xff1ec2b4);

                g.setColour (noteColor.withAlpha (0.45f));
                g.fillRoundedRectangle (x1, yTarget + 1.0f, w, noteHeight - 2.0f, 4.0f);
                g.setColour (noteColor);
                g.drawRoundedRectangle (x1, yTarget + 1.0f, w, noteHeight - 2.0f, 4.0f, 1.5f);

                // Highlight left/right stretch edge handle when hovered or actively stretching
                const bool highlightLeft = (isDraggingThis && activeDragKind == DragKind::StretchLeft)
                                           || (hoveredRegion == pitchRegion && hoveredNoteIndex == static_cast<int> (noteIdx) && hoveredEdgeSide == -1);
                const bool highlightRight = (isDraggingThis && activeDragKind == DragKind::StretchRight)
                                            || (hoveredRegion == pitchRegion && hoveredNoteIndex == static_cast<int> (noteIdx) && hoveredEdgeSide == 1);

                if (highlightLeft)
                {
                    g.setColour (juce::Colour (0xff00ffcc));
                    g.fillRect (x1, yTarget + 1.0f, 3.0f, noteHeight - 2.0f);
                }
                else if (highlightRight)
                {
                    g.setColour (juce::Colour (0xff00ffcc));
                    g.fillRect (x1 + w - 3.0f, yTarget + 1.0f, 3.0f, noteHeight - 2.0f);
                }

                // Draw pitch curve stretched across [editedStartTime .. editedEndTime] matching audio
                if (! note.pitchCurve.empty())
                {
                    juce::Path pitchPath;
                    const double duration = note.editedEndTime - note.editedStartTime;
                    const double timeStep = (note.pitchCurve.size() > 1) ? (duration / static_cast<double> (note.pitchCurve.size() - 1)) : 0.0;
                    const double attackFade = std::min (0.045, std::max (0.0, duration * 0.30));
                    const double releaseFade = std::min (0.035, std::max (0.0, duration * 0.25));

                    g.setColour (juce::Colour (0xffffcc00).withAlpha (0.9f));
                    
                    const float semitoneShift = static_cast<float> (note.targetMidiNote - note.originalMidiNote)
                                                + (note.targetCentsOffset / 100.0f);

                    bool firstPoint = true;
                    for (size_t idx = 0; idx < note.pitchCurve.size(); ++idx)
                    {
                        float freq = note.pitchCurve[idx];
                        if (freq <= 0.0f)
                            continue;

                        double t = note.editedStartTime + (static_cast<double> (idx) * timeStep);
                        if (hasValidModRange && (t < modStart || t > modEnd))
                            continue;

                        float env = 1.0f;
                        if (attackFade > 1e-6 && (t - note.editedStartTime) < attackFade)
                        {
                            const double u = std::clamp ((t - note.editedStartTime) / attackFade, 0.0, 1.0);
                            env *= 0.5f * (1.0f - std::cos (juce::MathConstants<float>::pi * static_cast<float> (u)));
                        }
                        if (releaseFade > 1e-6 && (note.editedEndTime - t) < releaseFade)
                        {
                            const double u = std::clamp ((note.editedEndTime - t) / releaseFade, 0.0, 1.0);
                            env *= 0.5f * (1.0f - std::cos (juce::MathConstants<float>::pi * static_cast<float> (u)));
                        }

                        float px = timeToX (pitchRegion->sourceToPlaybackTime (t));
                        
                        // Calculate instantaneous MIDI note pitch matching computeNoteShiftAtEditedTime
                        float rawMidiPitch = 69.0f + 12.0f * std::log2 (freq / 440.0f);
                        float deviation = std::clamp (rawMidiPitch - static_cast<float> (note.originalMidiNote), -2.0f, 2.0f);
                        float correctedMidiPitch = rawMidiPitch + (semitoneShift - correctionAmount * deviation) * env;
                        float py = pitchToY (correctedMidiPitch);

                        if (firstPoint)
                        {
                            pitchPath.startNewSubPath (px, py);
                            firstPoint = false;
                        }
                        else
                        {
                            pitchPath.lineTo (px, py);
                        }
                    }
                    g.strokePath (pitchPath, juce::PathStrokeType (1.8f));
                }

                // Draw text label of note block
                g.setColour (juce::Colours::white);
                g.setFont (juce::FontOptions ("Inter", 11.0f, juce::Font::bold));
                
                float noteFreq = 440.0f * std::pow (2.0f, static_cast<float> (note.targetMidiNote - 69) / 12.0f);
                juce::String labelText = PitchTunePluginAudioProcessor::getNoteNameFromFrequency (noteFreq);
                const int roundedCents = static_cast<int> (std::round (note.targetCentsOffset));
                if (roundedCents != 0)
                    labelText += (roundedCents > 0 ? " +" : " ") + juce::String (roundedCents) + "c";

                g.drawText (labelText, static_cast<int> (x1 + 5), static_cast<int> (yTarget), static_cast<int> (w - 10), static_cast<int> (noteHeight), juce::Justification::left, true);
            }
        }
    }

    if (anyAnalyzing)
    {
        g.setColour (juce::Colour (0xcc121218));
        g.fillRoundedRectangle (keyboardWidth + 16.0f, 18.0f, 160.0f, 26.0f, 4.0f);
        g.setColour (juce::Colours::cyan);
        g.setFont (juce::FontOptions ("Inter", 12.0f, juce::Font::bold));
        g.drawText ("Analyzing audio...", static_cast<int> (keyboardWidth + 24), 18, 144, 26, juce::Justification::centredLeft);
    }

    // Draw DAW playhead / playback cursor
    double playheadSec = processor.getFallbackPlayheadSeconds();
    if (auto* documentController = processor.getPitchDocumentController())
        playheadSec = documentController->getPlayheadTimeSeconds();

    const float playheadX = timeToX (playheadSec);
    if (playheadX >= keyboardWidth && playheadX <= static_cast<float> (getWidth()))
    {
        g.setColour (juce::Colour (0xffff4455));
        g.drawVerticalLine (static_cast<int> (std::round (playheadX)), 0.0f, static_cast<float> (getHeight()));

        juce::Path marker;
        marker.addTriangle (playheadX - 5.0f, 0.0f, playheadX + 5.0f, 0.0f, playheadX, 8.0f);
        g.fillPath (marker);
    }

    // Draw Keyboard (Left margin overlay)
    g.setColour (juce::Colour (0xff121218));
    g.fillRect (0.0f, 0.0f, keyboardWidth, static_cast<float> (getHeight()));
    g.drawVerticalLine (static_cast<int> (keyboardWidth - 1), 0.0f, static_cast<float> (getHeight()));

    for (int note = startNote; note < startNote + numNotes; ++note)
    {
        float y = noteToY (note);
        int noteInOctave = note % 12;
        bool isBlackKey = (noteInOctave == 1 || noteInOctave == 3 || noteInOctave == 6 || noteInOctave == 8 || noteInOctave == 10);
        bool isPressed = (note == pressedKeyboardNote);

        if (isPressed)
            g.setColour (juce::Colour (0xff00d4ff));
        else
            g.setColour (isBlackKey ? juce::Colours::black : juce::Colours::white);
        g.fillRect (0.0f, y, keyboardWidth - 5.0f, noteHeight);
        
        g.setColour (isPressed ? juce::Colours::white : juce::Colour (0xff32323a));
        g.drawRect (0.0f, y, keyboardWidth - 5.0f, noteHeight, isPressed ? 1.5f : 0.5f);

        if (noteInOctave == 0 || isPressed)
        {
            g.setColour (isPressed ? juce::Colours::black : juce::Colours::darkgrey);
            g.setFont (juce::FontOptions ("Inter", 9.0f, juce::Font::bold));
            int octave = (note / 12) - 1;
            const char* noteNames[] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
            juce::String name = juce::String (noteNames[noteInOctave]) + juce::String (octave);
            g.drawText (name, 5, static_cast<int> (y), static_cast<int> (keyboardWidth - 15), static_cast<int> (noteHeight), juce::Justification::right, true);
        }
    }
}

void PianoRollComponent::resized()
{
}

void PianoRollComponent::timerCallback()
{
    double maxDurationSec = 25.0;
    if (auto* documentController = processor.getPitchDocumentController())
    {
        for (auto* pitchRegion : documentController->getActivePitchRegions())
        {
            if (pitchRegion != nullptr)
                maxDurationSec = std::max (maxDurationSec, pitchRegion->getMaxTimelineSeconds() + 2.0);
        }
    }

    auto* vp = findParentComponentOfClass<juce::Viewport>();
    const int minViewportWidth = (vp != nullptr) ? std::max (800, vp->getWidth()) : 1200;
    const int requiredWidth = std::max (minViewportWidth, static_cast<int> (std::ceil (timeToX (maxDurationSec))));
    if (std::abs (requiredWidth - getWidth()) > 10 && getHeight() > 0)
        setSize (requiredWidth, getHeight());

    repaint();
}

void PianoRollComponent::mouseMove (const juce::MouseEvent& event)
{
    PitchTunePluginPlaybackRegion* foundRegion = nullptr;
    int foundNoteIdx = -1;
    int foundSide = -2;

    if (event.x >= keyboardWidth)
    {
        if (auto* documentController = processor.getPitchDocumentController())
        {
            for (auto* pitchRegion : documentController->getActivePitchRegions())
            {
                if (pitchRegion == nullptr || ! pitchRegion->isAnalysisCompleted())
                    continue;

                auto cacheIt = regionNoteCache.find (pitchRegion);
                if (cacheIt == regionNoteCache.end() || ! cacheIt->second.initialized)
                    continue;

                const auto& cachedNotes = cacheIt->second.notes;
                for (size_t noteIdx = 0; noteIdx < cachedNotes.size(); ++noteIdx)
                {
                    const auto& note = cachedNotes[noteIdx];
                    const float x1 = timeToX (pitchRegion->sourceToPlaybackTime (note.editedStartTime));
                    const float x2 = timeToX (pitchRegion->sourceToPlaybackTime (note.editedEndTime));
                    const float yTarget = noteWithCentsToY (note.targetMidiNote, note.targetCentsOffset);

                    if (event.x >= x1 - 3.0f && event.x <= x2 + 3.0f
                        && event.y >= yTarget && event.y <= yTarget + noteHeight)
                    {
                        foundRegion = pitchRegion;
                        foundNoteIdx = static_cast<int> (noteIdx);

                        const float width = x2 - x1;
                        if (width >= kMinWidthForEdgeDragPx && event.x <= x1 + kEdgeHitZonePx)
                            foundSide = -1;
                        else if (width >= kMinWidthForEdgeDragPx && event.x >= x2 - kEdgeHitZonePx)
                            foundSide = 1;
                        else
                            foundSide = 0;
                        break;
                    }
                }

                if (foundRegion != nullptr)
                    break;
            }
        }
    }

    if (foundSide == -1 || foundSide == 1)
        setMouseCursor (juce::MouseCursor::LeftRightResizeCursor);
    else if (foundSide == 0 && editMode == EditMode::Timing)
        setMouseCursor (juce::MouseCursor::DraggingHandCursor);
    else if (foundSide == 0)
        setMouseCursor (juce::MouseCursor::UpDownResizeCursor);
    else
        setMouseCursor (juce::MouseCursor::NormalCursor);

    if (foundRegion != hoveredRegion || foundNoteIdx != hoveredNoteIndex || foundSide != hoveredEdgeSide)
    {
        hoveredRegion = foundRegion;
        hoveredNoteIndex = foundNoteIdx;
        hoveredEdgeSide = foundSide;
        repaint();
    }
}

void PianoRollComponent::mouseDown (const juce::MouseEvent& event)
{
    if (event.x < keyboardWidth)
    {
        int clickedNote = yToNote (static_cast<float> (event.y));
        if (clickedNote >= startNote && clickedNote < startNote + numNotes)
        {
            isPressingKeyboard = true;
            pressedKeyboardNote = clickedNote;
            triggerAudition (clickedNote);
            repaint();
        }
        return;
    }

    const double clickedPlaybackTime = xToTime (static_cast<float> (event.x));

    activeDragKind = DragKind::None;
    activeDragNoteIndex = -1;
    activeDragRegion = nullptr;
    dragCoupleLeftLegato = false;
    dragCoupleRightLegato = false;

    if (auto* documentController = processor.getPitchDocumentController())
    {
        for (auto* pitchRegion : documentController->getActivePitchRegions())
        {
            if (pitchRegion == nullptr || ! pitchRegion->isAnalysisCompleted())
                continue;

            const double regionStart = pitchRegion->getStartInPlaybackTime();
            const double regionEnd = pitchRegion->getEndInPlaybackTime();
            if (regionEnd > regionStart + 1e-4 && (clickedPlaybackTime < regionStart - 0.05 || clickedPlaybackTime > regionEnd + 0.05))
                continue;

            const double clickedSourceTime = pitchRegion->playbackToSourceTime (clickedPlaybackTime);

            int matchedNoteIdx = -1;
            int matchedNoteMidi = -1;
            float matchedNoteCents = 0.0f;
            double matchedEditedStart = 0.0;
            double matchedEditedEnd = 0.0;
            bool coupleLeft = false;
            bool coupleRight = false;
            float matchedX1 = 0.0f;
            float matchedX2 = 0.0f;

            {
                const juce::SpinLock::ScopedLockType sl (pitchRegion->getNotesLock());

                for (size_t noteIdx = 0; noteIdx < pitchRegion->notes.size(); ++noteIdx)
                {
                    const auto& note = pitchRegion->notes[noteIdx];
                    const float x1 = timeToX (pitchRegion->sourceToPlaybackTime (note.editedStartTime));
                    const float x2 = timeToX (pitchRegion->sourceToPlaybackTime (note.editedEndTime));
                    const float yTarget = noteWithCentsToY (note.targetMidiNote, note.targetCentsOffset);

                    if (event.x >= x1 - 3.0f && event.x <= x2 + 3.0f
                        && event.y >= yTarget && event.y <= yTarget + noteHeight)
                    {
                        matchedNoteIdx = static_cast<int> (noteIdx);
                        matchedNoteMidi = note.targetMidiNote;
                        matchedNoteCents = note.targetCentsOffset;
                        matchedEditedStart = note.editedStartTime;
                        matchedEditedEnd = note.editedEndTime;
                        matchedX1 = x1;
                        matchedX2 = x2;

                        if (noteIdx > 0)
                        {
                            const auto& prev = pitchRegion->notes[noteIdx - 1];
                            coupleLeft = ((note.startTime - prev.endTime) < 0.005)
                                         && (std::abs (note.editedStartTime - prev.editedEndTime) < 0.005);
                        }
                        if (noteIdx + 1 < pitchRegion->notes.size())
                        {
                            const auto& next = pitchRegion->notes[noteIdx + 1];
                            coupleRight = ((next.startTime - note.endTime) < 0.005)
                                          && (std::abs (next.editedStartTime - note.editedEndTime) < 0.005);
                        }
                        break;
                    }
                }
            }

            if (matchedNoteIdx >= 0)
            {
                if (event.mods.isPopupMenu())
                {
                    const bool changed = event.mods.isShiftDown()
                                             ? pitchRegion->mergeNoteWithAdjacent (static_cast<size_t> (matchedNoteIdx), clickedSourceTime)
                                             : pitchRegion->splitNoteAtTime (static_cast<size_t> (matchedNoteIdx), clickedSourceTime);
                    if (changed)
                    {
                        documentController->cacheRegionNotes (pitchRegion);
                        repaint();
                    }
                    return;
                }

                const float width = matchedX2 - matchedX1;
                if (width >= kMinWidthForEdgeDragPx && event.x <= matchedX1 + kEdgeHitZonePx)
                    activeDragKind = DragKind::StretchLeft;
                else if (width >= kMinWidthForEdgeDragPx && event.x >= matchedX2 - kEdgeHitZonePx)
                    activeDragKind = DragKind::StretchRight;
                else if (editMode == EditMode::Timing)
                    activeDragKind = DragKind::MoveTiming;
                else
                    activeDragKind = DragKind::Pitch;

                activeDragNoteIndex = matchedNoteIdx;
                activeDragRegion = pitchRegion;
                initialDragNoteMidi = matchedNoteMidi;
                initialDragNoteCents = matchedNoteCents;
                initialDragEditedStart = matchedEditedStart;
                initialDragEditedEnd = matchedEditedEnd;
                dragCoupleLeftLegato = coupleLeft;
                dragCoupleRightLegato = coupleRight;
                dragStartPos = event.getPosition();

                if (activeDragKind == DragKind::Pitch)
                    triggerAudition (matchedNoteMidi);

                repaint();
                return;
            }
        }
    }
}

void PianoRollComponent::mouseDrag (const juce::MouseEvent& event)
{
    if (isPressingKeyboard)
    {
        int draggedNote = yToNote (static_cast<float> (event.y));
        draggedNote = std::clamp (draggedNote, startNote, startNote + numNotes - 1);
        if (draggedNote != pressedKeyboardNote)
        {
            pressedKeyboardNote = draggedNote;
            triggerAudition (draggedNote);
            repaint();
        }
        return;
    }

    if (activeDragRegion == nullptr || activeDragNoteIndex < 0 || activeDragKind == DragKind::None)
        return;

    bool regionStillValid = false;
    if (auto* documentController = processor.getPitchDocumentController())
    {
        for (auto* r : documentController->getActivePitchRegions())
        {
            if (r == activeDragRegion)
            {
                regionStillValid = true;
                break;
            }
        }
    }

    if (! regionStillValid)
    {
        activeDragKind = DragKind::None;
        activeDragNoteIndex = -1;
        activeDragRegion = nullptr;
        return;
    }

    if (activeDragKind == DragKind::Pitch)
    {
        // Vertical pitch / Alt+fine-cents drag
        float deltaY = static_cast<float> (event.y - dragStartPos.y);
        int newMidiNote = initialDragNoteMidi;
        float newCents = initialDragNoteCents;

        if (event.mods.isAltDown())
        {
            const float startTotalSemitones = static_cast<float> (initialDragNoteMidi) + (initialDragNoteCents / 100.0f);
            const float deltaSemitones = -(deltaY / noteHeight) * 0.5f;
            const float clampedSemitones = std::clamp (startTotalSemitones + deltaSemitones,
                                                       static_cast<float> (startNote),
                                                       static_cast<float> (startNote + numNotes - 1));
            newMidiNote = static_cast<int> (std::round (clampedSemitones));
            newCents = std::round ((clampedSemitones - static_cast<float> (newMidiNote)) * 100.0f);
        }
        else
        {
            int semitoneDelta = -static_cast<int> (std::round (deltaY / noteHeight));
            newMidiNote = std::clamp (initialDragNoteMidi + semitoneDelta, startNote, startNote + numNotes - 1);
            newCents = initialDragNoteCents;
        }

        bool changed = false;
        bool midiChanged = false;
        {
            const juce::SpinLock::ScopedLockType sl (activeDragRegion->getNotesLock());
            if (static_cast<size_t> (activeDragNoteIndex) < activeDragRegion->notes.size())
            {
                auto& note = activeDragRegion->notes[static_cast<size_t> (activeDragNoteIndex)];
                if (note.targetMidiNote != newMidiNote || std::abs (note.targetCentsOffset - newCents) >= 0.5f)
                {
                    midiChanged = (note.targetMidiNote != newMidiNote);
                    note.targetMidiNote = newMidiNote;
                    note.targetCentsOffset = newCents;
                    activeDragRegion->incrementNotesVersion();
                    changed = true;
                }
            }
            else
            {
                activeDragKind = DragKind::None;
                activeDragNoteIndex = -1;
                activeDragRegion = nullptr;
            }
        }

        if (changed)
        {
            if (midiChanged)
                triggerAudition (newMidiNote);
            repaint();
        }
        return;
    }

    // Horizontal timing edit (MoveTiming / StretchLeft / StretchRight)
    const double deltaPlaybackSec = static_cast<double> (event.x - dragStartPos.x) / static_cast<double> (pixelsPerSecond);
    const bool bypassSnap = event.mods.isAltDown();

    bool timingChanged = false;
    if (activeDragKind == DragKind::MoveTiming)
    {
        const double initStartPb = activeDragRegion->sourceToPlaybackTime (initialDragEditedStart);
        const double targetStartPb = snapPlaybackTime (initStartPb + deltaPlaybackSec, bypassSnap);
        const double targetStartSrc = activeDragRegion->playbackToSourceTime (targetStartPb);

        timingChanged = activeDragRegion->setNoteTiming (static_cast<size_t> (activeDragNoteIndex),
                                                         PitchTunePluginPlaybackRegion::TimingEditMode::Move,
                                                         targetStartSrc,
                                                         0.0,
                                                         dragCoupleLeftLegato,
                                                         dragCoupleRightLegato);
    }
    else if (activeDragKind == DragKind::StretchLeft)
    {
        const double initStartPb = activeDragRegion->sourceToPlaybackTime (initialDragEditedStart);
        const double targetStartPb = snapPlaybackTime (initStartPb + deltaPlaybackSec, bypassSnap);
        const double targetStartSrc = activeDragRegion->playbackToSourceTime (targetStartPb);

        timingChanged = activeDragRegion->setNoteTiming (static_cast<size_t> (activeDragNoteIndex),
                                                         PitchTunePluginPlaybackRegion::TimingEditMode::StretchLeft,
                                                         targetStartSrc,
                                                         0.0,
                                                         dragCoupleLeftLegato,
                                                         false);
    }
    else if (activeDragKind == DragKind::StretchRight)
    {
        const double initEndPb = activeDragRegion->sourceToPlaybackTime (initialDragEditedEnd);
        const double targetEndPb = snapPlaybackTime (initEndPb + deltaPlaybackSec, bypassSnap);
        const double targetEndSrc = activeDragRegion->playbackToSourceTime (targetEndPb);

        timingChanged = activeDragRegion->setNoteTiming (static_cast<size_t> (activeDragNoteIndex),
                                                         PitchTunePluginPlaybackRegion::TimingEditMode::StretchRight,
                                                         targetEndSrc,
                                                         0.0,
                                                         false,
                                                         dragCoupleRightLegato);
    }

    if (timingChanged)
        repaint();
}

void PianoRollComponent::mouseUp (const juce::MouseEvent& event)
{
    juce::ignoreUnused (event);

    if (isPressingKeyboard)
    {
        isPressingKeyboard = false;
        pressedKeyboardNote = -1;
        endAudition();
        repaint();
    }

    if (activeDragRegion != nullptr && activeDragNoteIndex >= 0)
    {
        if (auto* documentController = processor.getPitchDocumentController())
        {
            for (auto* r : documentController->getActivePitchRegions())
            {
                if (r == activeDragRegion)
                {
                    documentController->cacheRegionNotes (activeDragRegion);
                    break;
                }
            }
        }

        activeDragKind = DragKind::None;
        activeDragNoteIndex = -1;
        activeDragRegion = nullptr;
        dragCoupleLeftLegato = false;
        dragCoupleRightLegato = false;
        endAudition();
        repaint();
    }
}

void PianoRollComponent::mouseExit (const juce::MouseEvent& event)
{
    juce::ignoreUnused (event);

    if (isPressingKeyboard)
    {
        isPressingKeyboard = false;
        pressedKeyboardNote = -1;
        endAudition();
    }

    if (hoveredRegion != nullptr || hoveredNoteIndex != -1 || hoveredEdgeSide != -2)
    {
        hoveredRegion = nullptr;
        hoveredNoteIndex = -1;
        hoveredEdgeSide = -2;
        setMouseCursor (juce::MouseCursor::NormalCursor);
        repaint();
    }
}

void PianoRollComponent::mouseDoubleClick (const juce::MouseEvent& event)
{
    if (event.x < keyboardWidth)
        return;

    if (auto* documentController = processor.getPitchDocumentController())
    {
        for (auto* pitchRegion : documentController->getActivePitchRegions())
        {
            if (pitchRegion == nullptr || ! pitchRegion->isAnalysisCompleted())
                continue;

            int matchedIdx = -1;
            {
                const juce::SpinLock::ScopedLockType sl (pitchRegion->getNotesLock());
                for (size_t noteIdx = 0; noteIdx < pitchRegion->notes.size(); ++noteIdx)
                {
                    const auto& note = pitchRegion->notes[noteIdx];
                    const float x1 = timeToX (pitchRegion->sourceToPlaybackTime (note.editedStartTime));
                    const float x2 = timeToX (pitchRegion->sourceToPlaybackTime (note.editedEndTime));
                    const float yTarget = noteWithCentsToY (note.targetMidiNote, note.targetCentsOffset);

                    if (event.x >= x1 - 3.0f && event.x <= x2 + 3.0f
                        && event.y >= yTarget && event.y <= yTarget + noteHeight)
                    {
                        matchedIdx = static_cast<int> (noteIdx);
                        break;
                    }
                }
            }

            if (matchedIdx >= 0)
            {
                bool changed = false;
                int auditionMidi = -1;

                if (editMode == EditMode::Timing)
                {
                    changed = pitchRegion->resetNoteTiming (static_cast<size_t> (matchedIdx));
                    if (! changed)
                        changed = pitchRegion->resetNotePitch (static_cast<size_t> (matchedIdx), auditionMidi);
                }
                else
                {
                    changed = pitchRegion->resetNotePitch (static_cast<size_t> (matchedIdx), auditionMidi);
                    if (! changed)
                        changed = pitchRegion->resetNoteTiming (static_cast<size_t> (matchedIdx));
                }

                activeDragKind = DragKind::None;
                activeDragNoteIndex = -1;
                activeDragRegion = nullptr;

                if (changed)
                {
                    if (auditionMidi >= 0)
                        triggerAudition (auditionMidi);
                    documentController->cacheRegionNotes (pitchRegion);
                    repaint();
                }
                return;
            }
        }
    }
}

void PianoRollComponent::mouseWheelMove (const juce::MouseEvent& event, const juce::MouseWheelDetails& wheel)
{
    if (event.mods.isCtrlDown() || event.mods.isCommandDown())
    {
        const float deltaY = wheel.deltaY;
        if (std::abs (deltaY) < 1e-4f)
            return;

        const double anchorTimeSec = std::max (0.0, xToTime (static_cast<float> (event.x)));
        auto* vp = findParentComponentOfClass<juce::Viewport>();
        const float mouseOffsetInViewport = static_cast<float> (event.x - (vp != nullptr ? vp->getViewPositionX() : 0));

        const float zoomFactor = std::pow (1.18f, deltaY * 2.5f);
        pixelsPerSecond = std::clamp (pixelsPerSecond * zoomFactor, 30.0f, 600.0f);

        double maxDurationSec = 25.0;
        if (auto* documentController = processor.getPitchDocumentController())
        {
            for (auto* pitchRegion : documentController->getActivePitchRegions())
            {
                if (pitchRegion != nullptr)
                    maxDurationSec = std::max (maxDurationSec, pitchRegion->getMaxTimelineSeconds() + 2.0);
            }
        }

        const int minViewportWidth = (vp != nullptr) ? std::max (800, vp->getWidth()) : 1200;
        const int requiredWidth = std::max (minViewportWidth, static_cast<int> (std::ceil (timeToX (maxDurationSec))));
        if (getHeight() > 0)
            setSize (requiredWidth, getHeight());

        if (vp != nullptr)
        {
            const int newViewX = std::max (0, static_cast<int> (std::round (timeToX (anchorTimeSec) - mouseOffsetInViewport)));
            vp->setViewPosition (newViewX, vp->getViewPositionY());
        }

        repaint();
        return;
    }

    juce::Component::mouseWheelMove (event, wheel);
}
