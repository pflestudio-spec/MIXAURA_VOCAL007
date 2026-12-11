#pragma once
#include <JuceHeader.h>
#include "PluginProcessor.h"
#include "MeterGate.h"

/** Black & gold MixAura look: dragon-eye knobs, gold buttons and combo boxes. */
class MixAuraLook : public juce::LookAndFeel_V4
{
public:
    MixAuraLook();
    void drawRotarySlider (juce::Graphics&, int x, int y, int w, int h, float pos, float start, float end, juce::Slider&) override;
    void drawButtonBackground (juce::Graphics&, juce::Button&, const juce::Colour&, bool over, bool down) override;
    void drawComboBox (juce::Graphics&, int w, int h, bool down, int bx, int by, int bw, int bh, juce::ComboBox&) override;
    juce::Font getLabelFont (juce::Label&) override;
};

/** Level meter (IN / OUT) with peak hold and ceiling marker. */
class LevelMeter : public juce::Component
{
public:
    LevelMeter (juce::String title, bool isOutput) : name (std::move (title)), output (isOutput) {}
    void setLevel (float linearPeak, float ceilingDb, bool clipFlag);
    void paint (juce::Graphics&) override;

private:
    juce::String name;
    bool output;
    float levelDb = -60, holdDb = -60, ceiling = -24;
    int holdFrames = 0;
    bool clip = false;
    mixaura::MeterGate gate; // display-only silence detection

public:
    bool isResting() const noexcept { return levelDb <= -60.0f && holdDb <= -60.0f; }
    float shownLevelDb() const noexcept { return levelDb; }
};

struct LabeledKnob
{
    juce::Slider slider;
    juce::Label label;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachment;
};

class MixAuraEditor : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit MixAuraEditor (MixAuraProcessor&);
    ~MixAuraEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;

    /** Graphic-only visibility of the parameter controls (values, attachments and DSP stay intact). */
    void setParamsHidden (bool hidden);
    bool areParamsHidden() const noexcept { return paramsHidden; }
    bool isAnimating() const noexcept { return isTimerRunning(); }
    float getAnimationTime() const noexcept { return animationTime; }
    float getDragonOpacity() const noexcept { return dragonAlpha; }
    bool keyPressed (const juce::KeyPress&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void tickForTest() { timerCallback(); }

private:
    void timerCallback() override;
    void setupKnob (LabeledKnob&, const juce::String& paramId, const juce::String& text, bool small);
    void refreshPresetBox();
    void updatePanelVisibility();
    void updateLicenseControls (bool enabled);
    void openLicenseDialog();
    void submitLicense (const juce::String& email, const juce::String& code);
    void submitTrial (const juce::String& email, const juce::String& trialCode);
    void submitLicenseRequest (const juce::String& email);
    void validateStoredOwnerLicense();

    MixAuraProcessor& proc;
    MixAuraLook look;

    std::array<LabeledKnob, 15> mainKnobs;
    std::array<LabeledKnob, 18> eqKnobs;
    std::array<juce::Label, 6> eqBandLabels;
    std::array<LabeledKnob, 5> compKnobs;
    LabeledKnob wetDry, bpmKnob, ceilingKnob, magicKnob;

    juce::TextButton abButton { "A / B" }, prevButton { "<" }, nextButton { ">" };
    juce::TextButton paramsButton { "OCULTAR PARAMETROS" };
    juce::TextButton licenseButton { "LICENÇA" };
    juce::Label licenseStatusLabel;
    bool paramsHidden = false, lastLicenseAccess = false, lastControlsEnabled = false;
    juce::ToggleButton roarButton { "RUGIDO" };
    juce::Slider roarVol;
    juce::TooltipWindow tooltips { this, 600 };
    juce::ToggleButton syncButton { "SYNC DAW" };
    juce::ComboBox presetBox, qualityBox;
    juce::Label bpmLabel, grLabel, magicLabel;
    LevelMeter inMeter { "IN", false }, outMeter { "OUT", true };

    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> abAttach, syncAttach, roarAttach;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> roarVolAttach;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> qualityAttach;

    int lastProgram = -1;
    juce::Image dragonImage;
    float animationTime = 0.0f;
    double animStartMs = 0.0, lastFrameMs = 0.0;
    float dragonAlpha = 0.36f;
    juce::Image dragonScaled, sceneDim, sceneFull; // pre-composited background+dragon layers (built on resize) // pre-scaled to the window once per resize (cheap per-frame drawing)

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MixAuraEditor)
};
