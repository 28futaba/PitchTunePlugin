/*
  ==============================================================================

    PluginEditor.cpp
    PitchTunePlugin
    Copyright (c) 2026 28futaba

    This file is part of PitchTunePlugin, licensed under GNU GPL v3.0 (or AGPL v3.0).

  ==============================================================================
*/

#include "PluginProcessor.h"
#include "PluginEditor.h"
#include <algorithm>
#include <cmath>

//==============================================================================
PitchTunePluginAudioProcessorEditor::PitchTunePluginAudioProcessorEditor (PitchTunePluginAudioProcessor& p)
    : juce::AudioProcessorEditor (&p),
      juce::AudioProcessorEditorARAExtension (&p),
      audioProcessor (p),
      pianoRoll (p)
{
    // Setup title label
    titleLabel.setText ("PitchTune", juce::dontSendNotification);
    titleLabel.setFont (juce::FontOptions ("Inter", 16.0f, juce::Font::bold));
    titleLabel.setColour (juce::Label::textColourId, juce::Colours::cyan);
    addAndMakeVisible (titleLabel);

    // Setup Pitch / Timing hybrid mode toggle buttons
    pitchModeButton.setButtonText ("Pitch");
    pitchModeButton.setConnectedEdges (juce::Button::ConnectedOnRight);
    pitchModeButton.onClick = [this] { setActiveEditMode (PianoRollComponent::EditMode::Pitch); };
    addAndMakeVisible (pitchModeButton);

    timingModeButton.setButtonText ("Timing");
    timingModeButton.setConnectedEdges (juce::Button::ConnectedOnLeft);
    timingModeButton.onClick = [this] { setActiveEditMode (PianoRollComponent::EditMode::Timing); };
    addAndMakeVisible (timingModeButton);

    // Setup editing hint label (updates dynamically per mode)
    hintLabel.setFont (juce::FontOptions ("Inter", 11.0f, juce::Font::plain));
    hintLabel.setColour (juce::Label::textColourId, juce::Colour (0xff9a9ab0));
    hintLabel.setJustificationType (juce::Justification::centredLeft);
    hintLabel.setMinimumHorizontalScale (0.5f);
    addAndMakeVisible (hintLabel);

    // Setup musical grid snap selector
    snapLabel.setText ("Snap:", juce::dontSendNotification);
    snapLabel.setFont (juce::FontOptions ("Inter", 12.0f, juce::Font::bold));
    snapLabel.setColour (juce::Label::textColourId, juce::Colour (0xffccccdd));
    snapLabel.setJustificationType (juce::Justification::centredRight);
    addAndMakeVisible (snapLabel);

    snapComboBox.addItem ("Off",  1);
    snapComboBox.addItem ("1/4",  2);
    snapComboBox.addItem ("1/8",  3);
    snapComboBox.addItem ("1/16", 4);

    const int initialSnapIdx = (audioProcessor.getSnapModeParameter() != nullptr)
                                   ? std::clamp (audioProcessor.getSnapModeParameter()->getIndex(), 0, 3)
                                   : 3;
    snapComboBox.setSelectedId (initialSnapIdx + 1, juce::dontSendNotification);
    pianoRoll.setSnapDivision (static_cast<PianoRollComponent::SnapDivision> (initialSnapIdx));

    snapComboBox.onChange = [this]
    {
        const int idx = std::clamp (snapComboBox.getSelectedId() - 1, 0, 3);
        if (auto* param = audioProcessor.getSnapModeParameter())
            *param = idx;
        pianoRoll.setSnapDivision (static_cast<PianoRollComponent::SnapDivision> (idx));
    };
    addAndMakeVisible (snapComboBox);

    // Setup intra-note pitch centering slider
    correctionLabel.setText ("Center:", juce::dontSendNotification);
    correctionLabel.setFont (juce::FontOptions ("Inter", 12.0f, juce::Font::bold));
    correctionLabel.setColour (juce::Label::textColourId, juce::Colour (0xffccccdd));
    correctionLabel.setJustificationType (juce::Justification::centredRight);
    addAndMakeVisible (correctionLabel);

    correctionSlider.setSliderStyle (juce::Slider::LinearHorizontal);
    correctionSlider.setTextBoxStyle (juce::Slider::TextBoxLeft, false, 44, 22);
    correctionSlider.setRange (0.0, 100.0, 1.0);
    correctionSlider.setTextValueSuffix ("%");

    const float initialPct = (audioProcessor.getCorrectionAmountParameter() != nullptr)
                                 ? audioProcessor.getCorrectionAmountParameter()->get()
                                 : 50.0f;
    correctionSlider.setValue (initialPct, juce::dontSendNotification);
    if (auto* docController = audioProcessor.getPitchDocumentController())
        docController->setPitchCorrectionAmount (initialPct / 100.0f);

    correctionSlider.onValueChange = [this]
    {
        const float pct = static_cast<float> (correctionSlider.getValue());
        if (auto* param = audioProcessor.getCorrectionAmountParameter())
            *param = pct;
        if (auto* docController = audioProcessor.getPitchDocumentController())
            docController->setPitchCorrectionAmount (pct / 100.0f);
        pianoRoll.repaint();
    };
    addAndMakeVisible (correctionSlider);

    // Setup force re-analyze button (discards edits and resets track analysis)
    analyzeButton.setButtonText ("Re-Analyze");
    analyzeButton.onClick = [this] 
    {
        if (auto* docController = audioProcessor.getPitchDocumentController())
        {
            docController->triggerAsyncAnalysis (true);
            pianoRoll.repaint();
        }
    };
    addAndMakeVisible (analyzeButton);

    // Configure scroll view with custom piano roll
    pianoRoll.setSize (3000, 61 * 18);
    viewport.setViewedComponent (&pianoRoll, false);
    viewport.setScrollBarsShown (true, true);
    addAndMakeVisible (viewport);

    setActiveEditMode (PianoRollComponent::EditMode::Pitch);

    // Enable plugin window resizing and center initial scroll around vocal middle C (C4)
    setResizable (true, true);
    setResizeLimits (660, 360, 2560, 1440);
    setSize (920, 540);

    const int c4Y = (61 - 1 - (60 - 36)) * 18;
    viewport.setViewPosition (0, std::max (0, c4Y - ((getHeight() - 40) / 2)));

    startTimerHz (30);
}

PitchTunePluginAudioProcessorEditor::~PitchTunePluginAudioProcessorEditor()
{
    stopTimer();
}

void PitchTunePluginAudioProcessorEditor::setActiveEditMode (PianoRollComponent::EditMode mode)
{
    pianoRoll.setEditMode (mode);

    const bool isPitch = (mode == PianoRollComponent::EditMode::Pitch);
    const juce::Colour activeBg (isPitch ? 0xff008fb3 : 0xff009973);
    const juce::Colour inactiveBg (0xff232332);

    pitchModeButton.setColour (juce::TextButton::buttonColourId, isPitch ? activeBg : inactiveBg);
    pitchModeButton.setColour (juce::TextButton::textColourOffId, isPitch ? juce::Colours::white : juce::Colour (0xff9a9ab0));

    timingModeButton.setColour (juce::TextButton::buttonColourId, ! isPitch ? activeBg : inactiveBg);
    timingModeButton.setColour (juce::TextButton::textColourOffId, ! isPitch ? juce::Colours::white : juce::Colour (0xff9a9ab0));

    if (isPitch)
    {
        hintLabel.setText ("Drag: Pitch | Edges: Stretch | Alt: Cents | R-Click: Split | Shift+R-Click: Merge | Dbl-Click: Reset",
                           juce::dontSendNotification);
    }
    else
    {
        hintLabel.setText ("Drag: Move Timing | Edges: Stretch | Alt: Free (No Snap) | R-Click: Split | Dbl-Click: Reset Timing",
                           juce::dontSendNotification);
    }

    pitchModeButton.repaint();
    timingModeButton.repaint();
}

//==============================================================================
void PitchTunePluginAudioProcessorEditor::paint (juce::Graphics& g)
{
    // Top bar header background
    g.fillAll (juce::Colour (0xff0d0d12));

    // Divider line between header and editor viewport
    g.setColour (juce::Colour (0xff2d2d3d));
    g.drawHorizontalLine (40, 0.0f, static_cast<float> (getWidth()));
}

void PitchTunePluginAudioProcessorEditor::resized()
{
    auto area = getLocalBounds();
    
    // Header layout
    auto headerArea = area.removeFromTop (40).reduced (10, 6);
    titleLabel.setBounds (headerArea.removeFromLeft (92));
    headerArea.removeFromLeft (6);
    pitchModeButton.setBounds (headerArea.removeFromLeft (56));
    timingModeButton.setBounds (headerArea.removeFromLeft (62));

    analyzeButton.setBounds (headerArea.removeFromRight (88));
    headerArea.removeFromRight (8);
    correctionSlider.setBounds (headerArea.removeFromRight (126));
    correctionLabel.setBounds (headerArea.removeFromRight (48));
    headerArea.removeFromRight (8);
    snapComboBox.setBounds (headerArea.removeFromRight (64));
    snapLabel.setBounds (headerArea.removeFromRight (38));

    headerArea.removeFromLeft (10);
    headerArea.removeFromRight (8);
    hintLabel.setVisible (headerArea.getWidth() >= 90);
    hintLabel.setBounds (headerArea);

    // Viewport layout (everything else)
    viewport.setBounds (area);
}

void PitchTunePluginAudioProcessorEditor::timerCallback()
{
    if (auto* param = audioProcessor.getCorrectionAmountParameter())
    {
        const float paramPct = param->get();
        if (! correctionSlider.isMouseButtonDown() && std::abs (correctionSlider.getValue() - paramPct) >= 0.5)
            correctionSlider.setValue (paramPct, juce::dontSendNotification);

        if (auto* docController = audioProcessor.getPitchDocumentController())
            docController->setPitchCorrectionAmount (paramPct / 100.0f);
    }

    if (auto* snapParam = audioProcessor.getSnapModeParameter())
    {
        const int idx = std::clamp (snapParam->getIndex(), 0, 3);
        if (snapComboBox.getSelectedId() != idx + 1)
        {
            snapComboBox.setSelectedId (idx + 1, juce::dontSendNotification);
            pianoRoll.setSnapDivision (static_cast<PianoRollComponent::SnapDivision> (idx));
        }
    }
}
