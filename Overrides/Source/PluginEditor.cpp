#include "PluginEditor.h"
#include "Presets.h"
#include "BinaryData.h"

namespace
{
const juce::Colour kGold (0xfff2c14e), kGoldDark (0xff8a5a10), kOrange (0xffff8a1f), kBg (0xff0a0705), kPanel (0xff15100c);
constexpr float kW = 1000.0f, kH = 700.0f; // restore original control layout

juce::Font font (float size, bool bold = true)
{
    return juce::Font (size, bold ? juce::Font::bold : juce::Font::plain);
}

const char* kMainIds[15] = { "clean", "clarity", "warmth", "air", "presence", "comp", "deess", "width",
                             "delay", "time", "reverb", "size", "bright", "intensity", "output" };
const char* kMainNames[15] = { "CLEAN", "CLARITY", "WARMTH", "AIR", "PRESENCE", "COMP", "DE-ESS", "WIDTH",
                               "DELAY", "TIME", "REVERB", "SIZE", "BRIGHT", "INTENSITY", "OUTPUT" };
const char* kCompIds[5] = { "ratio", "attack", "release", "knee", "makeup" };
const char* kCompNames[5] = { "RATIO", "ATTACK", "RELEASE", "KNEE", "MAKEUP" };

juce::var postMixAuraLicenseRequest (const juce::var& payload)
{
    const auto body = juce::JSON::toString (payload);
    const auto url = juce::URL ("https://jnsz5sed4b.zite.so/api/license.json").withPOSTData (body);
    const auto options = juce::URL::InputStreamOptions (juce::URL::ParameterHandling::inPostData)
                             .withConnectionTimeoutMs (10000)
                             .withNumRedirectsToFollow (3)
                             .withExtraHeaders ("Content-Type: application/json\r\n");
    if (auto stream = url.createInputStream (options))
        return juce::JSON::parse (stream->readEntireStreamAsString());
    return {};
}

juce::var makeLicensePayload (const juce::String& action, const juce::String& email,
                              const juce::String& device, const juce::String& credential,
                              bool isToken)
{
    auto* object = new juce::DynamicObject();
    object->setProperty ("action", action);
    object->setProperty ("productId", "mixaura-vocal-premium");
    object->setProperty ("email", email);
    object->setProperty ("deviceId", device);
    object->setProperty (isToken ? "token" : "code", credential);
    return juce::var (object);
}

juce::var makeTrialPayload (const juce::String& email, const juce::String& device, const juce::String& trialCode)
{
    auto* object = new juce::DynamicObject();
    object->setProperty ("action", "startTrial");
    object->setProperty ("productId", "mixaura-vocal-premium");
    object->setProperty ("email", email);
    object->setProperty ("deviceId", device);
    object->setProperty ("trialCode", trialCode);
    return juce::var (object);
}

juce::var makeRequestPayload (const juce::String& email, const juce::String& device)
{
    auto* object = new juce::DynamicObject();
    object->setProperty ("action", "request");
    object->setProperty ("productId", "mixaura-vocal-premium");
    object->setProperty ("email", email);
    object->setProperty ("deviceId", device);
    return juce::var (object);
}

} // namespace

// ================= Look and feel =================
MixAuraLook::MixAuraLook()
{
    setColour (juce::Slider::textBoxTextColourId, kGold);
    setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
    setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
    setColour (juce::Label::textColourId, juce::Colours::white.withAlpha (0.92f));
    setColour (juce::ComboBox::backgroundColourId, kPanel);
    setColour (juce::ComboBox::textColourId, juce::Colours::white);
    setColour (juce::ComboBox::outlineColourId, kGoldDark);
    setColour (juce::ComboBox::arrowColourId, kGold);
    setColour (juce::PopupMenu::backgroundColourId, juce::Colour (0xff120c08));
    setColour (juce::PopupMenu::highlightedBackgroundColourId, kGoldDark);
    setColour (juce::PopupMenu::textColourId, juce::Colours::white);
    setColour (juce::PopupMenu::headerTextColourId, kGold);
    setColour (juce::TextButton::textColourOffId, kGold);
    setColour (juce::TextButton::textColourOnId, juce::Colour (0xff1a0d03));
    setColour (juce::ToggleButton::textColourId, kGold);
    setColour (juce::ToggleButton::tickColourId, kOrange);
    setColour (juce::ToggleButton::tickDisabledColourId, kGoldDark);
}

juce::Font MixAuraLook::getLabelFont (juce::Label& l)
{
    // Value boxes under the knobs: font follows the box height so narrow boxes never truncate.
    if (dynamic_cast<juce::Slider*> (l.getParentComponent()) != nullptr)
        return font (juce::jlimit (8.0f, 15.0f, (float) l.getHeight() * 0.78f));
    return font (l.getFont().getHeight());
}

void MixAuraLook::drawRotarySlider (juce::Graphics& g, int x, int y, int w, int h, float pos, float start, float end, juce::Slider&)
{
    const auto bounds = juce::Rectangle<int> (x, y, w, h).toFloat().reduced (4);
    const float r = std::min (bounds.getWidth(), bounds.getHeight()) / 2;
    const auto c = bounds.getCentre();
    const float angle = start + pos * (end - start);

    // spiky metal ring
    juce::Path spikes;
    const int teeth = 40;
    for (int i = 0; i <= teeth * 2; ++i)
    {
        const float a = juce::MathConstants<float>::twoPi * (float) i / (float) (teeth * 2);
        const float rr = (i % 2) ? r * 0.88f : r;
        const auto p = c.getPointOnCircumference (rr, a);
        i == 0 ? spikes.startNewSubPath (p) : spikes.lineTo (p);
    }
    spikes.closeSubPath();
    g.setGradientFill (juce::ColourGradient (juce::Colour (0xff6b5a4a), c.x - r, c.y - r, juce::Colour (0xff080504), c.x + r, c.y + r, false));
    g.fillPath (spikes);

    // value arc
    juce::Path track, value;
    track.addCentredArc (c.x, c.y, r * 0.84f, r * 0.84f, 0, start, end, true);
    value.addCentredArc (c.x, c.y, r * 0.84f, r * 0.84f, 0, start, angle, true);
    g.setColour (juce::Colour (0xff1a1008));
    g.strokePath (track, juce::PathStrokeType (r * 0.09f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    g.setColour (kGold);
    g.strokePath (value, juce::PathStrokeType (r * 0.09f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    // eye
    const float er = r * 0.66f;
    juce::ColourGradient iris (juce::Colour (0xffffe08a), c.x, c.y, juce::Colour (0xff4a1404), c.x + er, c.y, true);
    iris.addColour (0.45, juce::Colour (0xffff9a1f));
    iris.addColour (0.8, juce::Colour (0xffc2410c));
    g.setGradientFill (iris);
    g.fillEllipse (c.x - er, c.y - er, er * 2, er * 2);
    g.setColour (juce::Colour (0xff050201));
    g.drawEllipse (c.x - er, c.y - er, er * 2, er * 2, 2.0f);

    // slit pupil rotates with the value
    juce::Path pupil;
    pupil.addEllipse (-er * 0.14f, -er * 0.85f, er * 0.28f, er * 1.7f);
    g.setColour (juce::Colour (0xff050201));
    g.fillPath (pupil, juce::AffineTransform::rotation (angle).translated (c.x, c.y));
    const auto dot = c.getPointOnCircumference (er * 0.92f, angle);
    g.setColour (juce::Colour (0xfffff1c9));
    g.fillEllipse (dot.x - r * 0.06f, dot.y - r * 0.06f, r * 0.12f, r * 0.12f);
}

void MixAuraLook::drawButtonBackground (juce::Graphics& g, juce::Button& b, const juce::Colour&, bool over, bool down)
{
    const auto r = b.getLocalBounds().toFloat().reduced (1);
    const bool on = b.getToggleState();
    if (on) g.setGradientFill (juce::ColourGradient (juce::Colour (0xfff5b544), r.getX(), r.getY(), juce::Colour (0xffc46a10), r.getX(), r.getBottom(), false));
    else g.setGradientFill (juce::ColourGradient (juce::Colour (0xff2a1d12), r.getX(), r.getY(), juce::Colour (0xff0b0705), r.getX(), r.getBottom(), false));
    g.fillRoundedRectangle (r, 6);
    g.setColour (over || down ? kOrange : kGoldDark);
    g.drawRoundedRectangle (r, 6, 1.5f);
}

void MixAuraLook::drawComboBox (juce::Graphics& g, int w, int h, bool, int, int, int, int, juce::ComboBox&)
{
    const auto r = juce::Rectangle<float> (0, 0, (float) w, (float) h).reduced (1);
    g.setColour (kPanel);
    g.fillRoundedRectangle (r, 6);
    g.setColour (kGoldDark);
    g.drawRoundedRectangle (r, 6, 1.5f);
    juce::Path arrow;
    arrow.addTriangle ((float) w - 22, (float) h * 0.4f, (float) w - 10, (float) h * 0.4f, (float) w - 16, (float) h * 0.62f);
    g.setColour (kGold);
    g.fillPath (arrow);
}

// ================= Meter =================
void LevelMeter::setLevel (float linearPeak, float ceilingDb, bool clipFlag)
{
    // Silence detection affects only the display: below the gate the meter rests completely still.
    const float db = juce::jlimit (-60.0f, 6.0f, gate.process (linearPeak));
    const float prevLevel = levelDb, prevHold = holdDb, prevCeil = ceiling;
    const bool prevClip = clip;
    levelDb = db >= levelDb ? db : std::max (-60.0f, levelDb - 0.7f);
    if (db >= holdDb) { holdDb = db; holdFrames = 45; }
    else if (holdFrames > 0) --holdFrames;
    else holdDb = std::max (-60.0f, holdDb - 0.7f);
    ceiling = ceilingDb;
    clip = clipFlag;
    if (std::abs (levelDb - prevLevel) > 1.0e-4f || std::abs (holdDb - prevHold) > 1.0e-4f
        || std::abs (ceiling - prevCeil) > 1.0e-4f || clip != prevClip)
        repaint();
}

void LevelMeter::paint (juce::Graphics& g)
{
    auto r = getLocalBounds().toFloat();
    g.setColour (kPanel.withAlpha (0.9f));
    g.fillRoundedRectangle (r, 8);
    g.setColour (kGoldDark);
    g.drawRoundedRectangle (r.reduced (0.5f), 8, 1.2f);
    g.setColour (juce::Colours::white);
    g.setFont (font (r.getWidth() * 0.26f));
    g.drawText (name, r.removeFromTop (r.getWidth() * 0.45f), juce::Justification::centred);
    auto info = r.removeFromBottom (r.getWidth() * 0.7f);
    auto bar = r.reduced (r.getWidth() * 0.28f, 6);
    const auto yOf = [&] (float db) { return bar.getY() + bar.getHeight() * (db / -60.0f); };

    for (float y = bar.getBottom(); y > bar.getY(); y -= 4)
    {
        const float db = -60.0f * (y - bar.getY()) / bar.getHeight();
        const bool lit = levelDb > -60.0f && y >= yOf (std::min (0.0f, levelDb));
        const auto col = db > -6 ? juce::Colour (0xffff3020) : db > -18 ? juce::Colour (0xffffc828) : juce::Colour (0xff28dc46);
        g.setColour (col.withAlpha (lit ? 0.95f : 0.12f));
        g.fillRect (bar.getX(), y - 3, bar.getWidth(), 3.0f);
    }
    g.setColour (juce::Colours::white);
    g.fillRect (bar.getX(), yOf (std::min (0.0f, holdDb)), bar.getWidth(), 2.0f);
    if (output)
    {
        g.setColour (kGold);
        g.fillRect (bar.getX() - 4, yOf (ceiling), bar.getWidth() + 8, 1.5f);
    }
    g.setFont (font (11, false));
    g.setColour (kGold);
    g.drawText (holdDb <= -59.9f ? "-inf" : juce::String (holdDb, 1) + " dB", info.removeFromTop (info.getHeight() / 2), juce::Justification::centred);
    g.setColour (clip ? (output ? kOrange : juce::Colour (0xffff3020)) : juce::Colours::grey);
    g.drawText (output ? (clip ? "TRUE PK" : "TRUE PK") : (clip ? "CLIP!" : "OK"), info, juce::Justification::centred);
}

// ================= Editor =================
MixAuraEditor::MixAuraEditor (MixAuraProcessor& p) : AudioProcessorEditor (&p), proc (p)
{
    dragonImage = juce::ImageCache::getFromMemory (BinaryData::dragon_jpg, BinaryData::dragon_jpgSize);
    setLookAndFeel (&look);

    for (int i = 0; i < 15; ++i) setupKnob (mainKnobs[(size_t) i], kMainIds[i], kMainNames[i], false);
    for (int b = 0; b < 6; ++b)
    {
        const auto n = juce::String (b + 1);
        setupKnob (eqKnobs[(size_t) b * 3], "eq" + n + "f", "FREQ", true);
        setupKnob (eqKnobs[(size_t) b * 3 + 1], "eq" + n + "g", "GANHO", true);
        setupKnob (eqKnobs[(size_t) b * 3 + 2], "eq" + n + "q", "Q", true);
        eqBandLabels[(size_t) b].setText ("BANDA " + n, juce::dontSendNotification);
        eqBandLabels[(size_t) b].setJustificationType (juce::Justification::centred);
        eqBandLabels[(size_t) b].setFont (font (13.0f));
        eqBandLabels[(size_t) b].setColour (juce::Label::textColourId, kGold);
        addAndMakeVisible (eqBandLabels[(size_t) b]);
        for (int c = 0; c < 3; ++c)
        {
            auto& eq = eqKnobs[(size_t) b * 3u + (size_t) c];
            eq.slider.setSliderStyle (juce::Slider::LinearVertical);
            eq.slider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 48, 16);
        }
    }
    for (int i = 0; i < 5; ++i) setupKnob (compKnobs[(size_t) i], kCompIds[i], kCompNames[i], true);
    setupKnob (wetDry, "wetdry", "WET/DRY", true);
    setupKnob (bpmKnob, "bpm", "BPM MANUAL", true);
    setupKnob (ceilingKnob, "ceiling", "TETO", true);
    setupKnob (magicKnob, "magic", "", false);
    magicKnob.label.setVisible (false);

    abButton.setClickingTogglesState (true);
    abButton.setTooltip ("A = com MAGIC, B = sem MAGIC");
    addAndMakeVisible (abButton);
    abAttach = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (proc.apvts, "magicOn", abButton);
    addAndMakeVisible (syncButton);
    syncAttach = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (proc.apvts, "sync", syncButton);

    qualityBox.addItemList ({ "Eco", "Normal", "Alta" }, 1);
    addAndMakeVisible (qualityBox);
    qualityAttach = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (proc.apvts, "quality", qualityBox);

    refreshPresetBox();
    presetBox.onChange = [this] {
        const int idx = presetBox.getSelectedId() - 1;
        if (idx >= 0 && idx != proc.getCurrentProgram()) { proc.setCurrentProgram (idx); lastProgram = idx; }
    };
    addAndMakeVisible (presetBox);
    prevButton.onClick = [this] { presetBox.setSelectedId ((proc.getCurrentProgram() + kNumFactoryPresets - 1) % kNumFactoryPresets + 1); };
    nextButton.onClick = [this] { presetBox.setSelectedId ((proc.getCurrentProgram() + 1) % kNumFactoryPresets + 1); };
    addAndMakeVisible (prevButton);
    addAndMakeVisible (nextButton);

    // One button hides / shows every parameter control. Graphic only: nothing moves or resizes.
    paramsButton.setComponentID ("paramsToggle");
    paramsButton.setTooltip ("Oculta ou mostra os parametros. Os valores continuam ativos.");
    paramsButton.onClick = [this] { setParamsHidden (! paramsHidden); };
    addAndMakeVisible (paramsButton);

    licenseButton.setComponentID ("licenseButton");
    licenseButton.setTooltip ("Ativar uma licença comercial ou iniciar o teste grátis de 7 dias.");
    licenseButton.onClick = [this] { openLicenseDialog(); };
    addAndMakeVisible (licenseButton);
    licenseStatusLabel.setJustificationType (juce::Justification::centredRight);
    licenseStatusLabel.setColour (juce::Label::textColourId, kGold);
    licenseStatusLabel.setFont (font (10.0f));
    licenseStatusLabel.setText (proc.hasOwnerLicense() ? "LICENÇA SALVA — VALIDANDO..." : "TESTE GRÁTIS / ATIVAÇÃO", juce::dontSendNotification);
    addAndMakeVisible (licenseStatusLabel);

    roarButton.setComponentID ("roarToggle");
    roarButton.setTooltip (proc.roars.numLoaded() > 0
                               ? "Rugido ao trocar de preset (" + juce::String (proc.roars.numLoaded()) + " gravacao(oes) carregada(s))"
                               : "Nenhuma gravacao instalada em " + mixaura::RoarPlayer::defaultFolder().getFullPathName() + " (veja ROARS-LEIA-ME.txt)");
    addAndMakeVisible (roarButton);
    roarAttach = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (proc.apvts, "roarOn", roarButton);
    roarVol.setSliderStyle (juce::Slider::LinearHorizontal);
    roarVol.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
    roarVol.setPopupDisplayEnabled (true, true, this);
    roarVol.setTooltip ("Volume do rugido");
    roarVol.setComponentID ("roarVolume");
    addAndMakeVisible (roarVol);
    roarVolAttach = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (proc.apvts, "roarVol", roarVol);
    paramsHidden = (bool) proc.apvts.state.getProperty ("uiParamsHidden", false);

    for (auto* l : { &bpmLabel, &grLabel, &magicLabel })
    {
        l->setJustificationType (juce::Justification::centred);
        l->setColour (juce::Label::textColourId, kGold);
        addAndMakeVisible (*l);
    }
    addAndMakeVisible (inMeter);
    addAndMakeVisible (outMeter);

    setResizable (true, true);
    setResizeLimits (840, 525, 3840, 2400);
    getConstrainer()->setFixedAspectRatio (kW / kH);
    setSize ((int) kW, (int) kH);
    updatePanelVisibility();
    updateLicenseControls (false); // lock every audio control until the server validates access
    timerCallback();
    validateStoredOwnerLicense();
    setWantsKeyboardFocus (true);
    startTimerHz (30);
}

MixAuraEditor::~MixAuraEditor()
{
    stopTimer();
    setLookAndFeel (nullptr);
}

void MixAuraEditor::openLicenseDialog()
{
#if defined(MIXAURA_TRIAL_BUILD)
    auto* alert = new juce::AlertWindow ("MixAura Vocal Premium — VERSÃO TESTE",
                                         "Teste grátis de 7 dias. O acesso é validado online e o processamento é bloqueado ao expirar.",
                                         juce::MessageBoxIconType::NoIcon);
#else
    auto* alert = new juce::AlertWindow ("MixAura Vocal Premium — VERSÃO PARA USO COMERCIAL",
                                         "Proprietário: entre com seu Gmail e senha exclusiva. Compradores: usem a credencial comercial recebida após a compra.",
                                         juce::MessageBoxIconType::NoIcon);
#endif
    alert->addTextEditor ("email", proc.getOwnerLicenseEmail(), "Gmail / e-mail cadastrado");
    alert->addTextEditor ("code", "", "Senha de ativação / senha única de teste", true);
    alert->addButton ("Entrar / ativar", 1);
#if defined(MIXAURA_TRIAL_BUILD)
    alert->addButton ("Começar teste grátis de 7 dias", 2);
#else
    alert->addButton ("Solicitar licença comercial", 3);
#endif
    alert->addButton ("Cancelar", 0);
    juce::Component::SafePointer<MixAuraEditor> safeThis (this);
    alert->enterModalState (true, juce::ModalCallbackFunction::create ([safeThis, alert] (int result)
    {
        if (safeThis != nullptr)
        {
            if (result == 1)
                safeThis->submitLicense (alert->getTextEditorContents ("email"),
                                         alert->getTextEditorContents ("code"));
            else if (result == 2)
                safeThis->submitTrial (alert->getTextEditorContents ("email"),
                                                   alert->getTextEditorContents ("code"));
            else if (result == 3)
                safeThis->submitLicenseRequest (alert->getTextEditorContents ("email"));
        }
    }), true);
}

void MixAuraEditor::submitLicense (const juce::String& emailInput, const juce::String& codeInput)
{
    const auto email = emailInput.trim().toLowerCase();
    const auto code = codeInput; // Passwords are case-sensitive; preserve the exact credential.
    if (! juce::URL::isProbablyAnEmailAddress (email) || code.length() < 8)
    {
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Dados inválidos",
                                                 "Confira o Gmail e a chave de ativação.");
        return;
    }

    licenseStatusLabel.setText ("VALIDANDO LICENÇA...", juce::dontSendNotification);
    licenseButton.setEnabled (false);
    const auto device = juce::SystemStats::getUniqueDeviceID().substring (0, 160);
    juce::Component::SafePointer<MixAuraEditor> safeThis (this);
    juce::Thread::launch ([safeThis, email, code, device]
    {
        const auto response = postMixAuraLicenseRequest (makeLicensePayload ("activate", email, device, code, false));
        const bool ok = response.isObject() && (bool) response.getProperty ("ok", false)
                        && (response.getProperty ("type", {}).toString() == "owner"
                            || response.getProperty ("type", {}).toString() == "buyer");
        const auto token = response.getProperty ("token", {}).toString();
        const auto licenseType = response.getProperty ("type", {}).toString();
        const auto error = response.getProperty ("error", "O servidor não confirmou a licença.").toString();
        juce::MessageManager::callAsync ([safeThis, email, token, licenseType, ok, error]
        {
            if (safeThis == nullptr) return;
            safeThis->licenseButton.setEnabled (true);
            if (ok && token.length() >= 32)
            {
                safeThis->proc.setOwnerLicense (email, token);
                safeThis->proc.setLicenseAccess (true);
                safeThis->lastLicenseAccess = true;
                const bool isOwner = licenseType == "owner";
                safeThis->licenseStatusLabel.setText (isOwner ? "ACESSO DO PROPRIETÁRIO ATIVO" : "LICENÇA DO COMPRADOR ATIVA", juce::dontSendNotification);
                safeThis->licenseStatusLabel.setColour (juce::Label::textColourId, juce::Colour (0xff58d68d));
                safeThis->repaint();
                juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::NoIcon,
                                                         isOwner ? "Acesso de proprietário ativado" : "MixAura ativado",
                                                         isOwner ? "Você entrou como proprietário do MixAura neste computador."
                                                                 : "Sua licença comercial foi ativada neste computador.");
            }
            else
            {
                safeThis->licenseStatusLabel.setText ("LICENÇA NÃO VALIDADA", juce::dontSendNotification);
                juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Falha na ativação", error);
            }
        });
    });
}

void MixAuraEditor::submitLicenseRequest (const juce::String& emailInput)
{
    const auto email = emailInput.trim().toLowerCase();
    if (! juce::URL::isProbablyAnEmailAddress (email))
    {
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Gmail inválido",
                                                 "Informe um Gmail válido para solicitar uma licença comercial.");
        return;
    }

    licenseStatusLabel.setText ("ENVIANDO SOLICITAÇÃO...", juce::dontSendNotification);
    licenseButton.setEnabled (false);
    const auto device = juce::SystemStats::getUniqueDeviceID().substring (0, 160);
    juce::Component::SafePointer<MixAuraEditor> safeThis (this);
    juce::Thread::launch ([safeThis, email, device]
    {
        const auto response = postMixAuraLicenseRequest (makeRequestPayload (email, device));
        const bool ok = response.isObject() && (bool) response.getProperty ("ok", false)
                        && (bool) response.getProperty ("pendingApproval", false);
        const auto message = response.getProperty ("message",
            response.getProperty ("error", "Não foi possível registrar sua solicitação.")).toString();
        juce::MessageManager::callAsync ([safeThis, ok, message]
        {
            if (safeThis == nullptr) return;
            safeThis->licenseButton.setEnabled (true);
            safeThis->licenseStatusLabel.setText (ok ? "SOLICITAÇÃO COMERCIAL PENDENTE" : "SOLICITAÇÃO NÃO ENVIADA",
                                                   juce::dontSendNotification);
            safeThis->licenseStatusLabel.setColour (juce::Label::textColourId, ok ? juce::Colour (0xff58d68d) : kGold);
            juce::AlertWindow::showMessageBoxAsync (ok ? juce::MessageBoxIconType::NoIcon : juce::MessageBoxIconType::WarningIcon,
                                                     ok ? "Solicitação registrada" : "Solicitação não concluída", message);
        });
    });
}

void MixAuraEditor::submitTrial (const juce::String& emailInput, const juce::String& trialCodeInput)
{
    const auto email = emailInput.trim().toLowerCase();
    const auto trialCode = trialCodeInput;
    if (! juce::URL::isProbablyAnEmailAddress (email) || trialCode.length() < 8)
    {
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Dados inválidos",
                                                 "Informe um Gmail válido e a senha compartilhada de teste.");
        return;
    }

    licenseStatusLabel.setText ("INICIANDO TESTE GRÁTIS...", juce::dontSendNotification);
    licenseButton.setEnabled (false);
    const auto device = juce::SystemStats::getUniqueDeviceID().substring (0, 160);
    juce::Component::SafePointer<MixAuraEditor> safeThis (this);
    juce::Thread::launch ([safeThis, email, device, trialCode]
    {
        const auto response = postMixAuraLicenseRequest (makeTrialPayload (email, device, trialCode));
        const bool ok = response.isObject() && (bool) response.getProperty ("ok", false)
                        && response.getProperty ("type", {}).toString() == "trial";
        const auto token = response.getProperty ("token", {}).toString();
        const auto remainingMs = response.getProperty ("remainingMs", 0).toString().getLargeIntValue();
        const auto error = response.getProperty ("error", "O servidor não confirmou o teste grátis.").toString();
        juce::MessageManager::callAsync ([safeThis, email, token, remainingMs, ok, error]
        {
            if (safeThis == nullptr) return;
            safeThis->licenseButton.setEnabled (true);
            if (ok && token.length() >= 32 && remainingMs > 0)
            {
                safeThis->proc.setOwnerLicense (email, token);
                safeThis->proc.setTrialLicenseAccess (remainingMs);
                safeThis->lastLicenseAccess = true;
                safeThis->licenseStatusLabel.setText ("TESTE GRÁTIS ATIVO — 7 DIAS", juce::dontSendNotification);
                safeThis->licenseStatusLabel.setColour (juce::Label::textColourId, juce::Colour (0xff58d68d));
                safeThis->repaint();
                juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::NoIcon, "Teste grátis ativado",
                                                         "Todos os recursos estão liberados por 7 dias neste computador.");
            }
            else
            {
                safeThis->proc.setLicenseAccess (false);
                safeThis->lastLicenseAccess = false;
                safeThis->licenseStatusLabel.setText ("TESTE NÃO ATIVADO", juce::dontSendNotification);
                juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Não foi possível iniciar o teste", error);
            }
        });
    });
}

void MixAuraEditor::validateStoredOwnerLicense()
{
    if (! proc.hasOwnerLicense()) return;
    const auto email = proc.getOwnerLicenseEmail();
    const auto token = proc.getOwnerLicenseToken();
    const auto device = juce::SystemStats::getUniqueDeviceID().substring (0, 160);
    juce::Component::SafePointer<MixAuraEditor> safeThis (this);
    juce::Thread::launch ([safeThis, email, token, device]
    {
        const auto response = postMixAuraLicenseRequest (makeLicensePayload ("validate", email, device, token, true));
        const auto type = response.getProperty ("type", {}).toString();
        const bool ok = response.isObject() && (bool) response.getProperty ("ok", false)
                        && (bool) response.getProperty ("active", false)
                        && (type == "owner" || type == "buyer" || type == "trial");
        const auto remainingMs = response.getProperty ("remainingMs", 0).toString().getLargeIntValue();
        const auto error = response.getProperty ("error", "Licença não validada.").toString();
        juce::MessageManager::callAsync ([safeThis, ok, type, remainingMs, error]
        {
            if (safeThis == nullptr) return;
            if (ok && type == "trial")
                safeThis->proc.setTrialLicenseAccess (remainingMs);
            else
                safeThis->proc.setLicenseAccess (ok);
            safeThis->lastLicenseAccess = ok && (type != "trial" || remainingMs > 0);
            const auto status = ! ok ? (error.containsIgnoreCase ("7 dias") || error.containsIgnoreCase ("terminou")
                                         ? "TESTE EXPIRADO — LICENÇA NECESSÁRIA" : "LICENÇA NÃO VALIDADA")
                                : (type == "trial" ? "TESTE GRÁTIS ATIVO" : "LICENÇA COMERCIAL ATIVA");
            safeThis->licenseStatusLabel.setText (status, juce::dontSendNotification);
            safeThis->licenseStatusLabel.setColour (juce::Label::textColourId,
                                                       ok ? juce::Colour (0xff58d68d) : kGold);
        });
    });
}

void MixAuraEditor::refreshPresetBox()
{
    presetBox.clear (juce::dontSendNotification);
    juce::String lastCat;
    for (int i = 0; i < kNumFactoryPresets; ++i)
    {
        const juce::String cat (kFactoryPresets[i].category);
        if (cat != lastCat) { presetBox.addSectionHeading (cat); lastCat = cat; }
        presetBox.addItem (juce::String::fromUTF8 (kFactoryPresets[i].name), i + 1);
    }
    presetBox.setSelectedId (proc.getCurrentProgram() + 1, juce::dontSendNotification);
    lastProgram = proc.getCurrentProgram();
}

void MixAuraEditor::setParamsHidden (bool hidden)
{
    paramsHidden = hidden;
    proc.apvts.state.setProperty ("uiParamsHidden", hidden, nullptr); // remembered with the project
    updatePanelVisibility();
    repaint();
}

bool MixAuraEditor::keyPressed (const juce::KeyPress& key)
{
    const auto ch = juce::CharacterFunctions::toLowerCase (key.getTextCharacter());
    const int kc = key.getKeyCode();
    if (ch == 'h' || kc == 'h' || kc == 'H' || (paramsHidden && key == juce::KeyPress::escapeKey)) { setParamsHidden (! paramsHidden); return true; }
    return false;
}

void MixAuraEditor::mouseDoubleClick (const juce::MouseEvent&)
{
    if (paramsHidden) setParamsHidden (false); // in dragon-only mode the whole window is the "show controls" area
}

void MixAuraEditor::updateLicenseControls (bool enabled)
{
    for (auto& k : mainKnobs) k.slider.setEnabled (enabled);
    for (auto& k : eqKnobs) k.slider.setEnabled (enabled);
    for (auto& k : compKnobs) k.slider.setEnabled (enabled);
    for (auto* k : { &wetDry, &bpmKnob, &ceilingKnob, &magicKnob }) k->slider.setEnabled (enabled);
    for (auto* c : { (juce::Component*) &abButton, (juce::Component*) &prevButton,
                     (juce::Component*) &nextButton, (juce::Component*) &presetBox,
                     (juce::Component*) &qualityBox, (juce::Component*) &syncButton,
                     (juce::Component*) &roarButton, (juce::Component*) &roarVol })
        c->setEnabled (enabled);

    // The license entry and the show/hide control must remain usable while locked.
    licenseButton.setEnabled (true);
    paramsButton.setEnabled (true);
}

void MixAuraEditor::updatePanelVisibility()
{
    paramsButton.setButtonText (paramsHidden ? "MOSTRAR PARAMETROS" : "OCULTAR PARAMETROS");
    paramsButton.setToggleState (paramsHidden, juce::dontSendNotification);
    const auto show = [this] (int) { return ! paramsHidden; };
    for (auto& k : mainKnobs) { k.slider.setVisible (show (0)); k.label.setVisible (show (0)); }
    magicKnob.slider.setVisible (show (0));
    magicLabel.setVisible (show (0));
    abButton.setVisible (show (0));
    for (auto& k : eqKnobs) { k.slider.setVisible (show (1)); k.label.setVisible (show (1)); }
    for (auto& l : eqBandLabels) l.setVisible (show (1));
    for (auto& k : compKnobs) { k.slider.setVisible (show (2)); k.label.setVisible (show (2)); }
    wetDry.slider.setVisible (show (2)); wetDry.label.setVisible (show (2));
    grLabel.setVisible (show (3));
    // Keep the show/hide control available in both modes; only the other header controls disappear.
    for (juce::Component* c : { (juce::Component*) &inMeter, (juce::Component*) &outMeter, (juce::Component*) &presetBox,
                                (juce::Component*) &prevButton, (juce::Component*) &nextButton, (juce::Component*) &qualityBox,
                                (juce::Component*) &roarButton, (juce::Component*) &roarVol })
        c->setVisible (! paramsHidden);
    paramsButton.setVisible (true);
    paramsButton.toFront (false);
    licenseButton.setVisible (true);
    licenseStatusLabel.setVisible (true);
    licenseButton.toFront (false);
    for (auto* c : getChildren())
        if (dynamic_cast<juce::ResizableCornerComponent*> (c) != nullptr) c->setVisible (! paramsHidden); // host resize grip
    if (paramsHidden && isShowing()) grabKeyboardFocus();
    ceilingKnob.slider.setVisible (show (4)); ceilingKnob.label.setVisible (show (4));
    bpmKnob.slider.setVisible (show (4)); bpmKnob.label.setVisible (show (4));
    syncButton.setVisible (show (4)); bpmLabel.setVisible (show (4));
}

void MixAuraEditor::setupKnob (LabeledKnob& k, const juce::String& paramId, const juce::String& text, bool small)
{
    k.slider.setComponentID (paramId);
    k.slider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
    k.slider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, small ? 70 : 84, small ? 16 : 18);
    k.slider.setRotaryParameters (juce::MathConstants<float>::pi * 1.25f, juce::MathConstants<float>::pi * 2.75f, true);
    k.slider.setPopupDisplayEnabled (false, false, nullptr);
    k.label.setText (text, juce::dontSendNotification);
    k.label.setJustificationType (juce::Justification::centred);
    k.label.setFont (font (small ? 12.0f : 15.0f));
    addAndMakeVisible (k.slider);
    addAndMakeVisible (k.label);
    k.attachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (proc.apvts, paramId, k.slider);
}

void MixAuraEditor::timerCallback()
{
    const bool licenseOk = proc.hasValidLicense();
    if (licenseOk != lastControlsEnabled)
    {
        updateLicenseControls (licenseOk);
        lastControlsEnabled = licenseOk;
    }
    if (lastLicenseAccess && ! licenseOk)
    {
        licenseStatusLabel.setText (proc.isTrialLicense() ? "TESTE GRÁTIS EXPIRADO" : "LICENÇA BLOQUEADA",
                                    juce::dontSendNotification);
        licenseStatusLabel.setColour (juce::Label::textColourId, kGold);
        lastLicenseAccess = false;
    }
    const double now = juce::Time::getMillisecondCounterHiRes();
    if (animStartMs <= 0.0) animStartMs = lastFrameMs = now;
    const float dt = (float) juce::jlimit (0.0, 0.1, (now - lastFrameMs) * 0.001);
    lastFrameMs = now;
    animationTime = (float) ((now - animStartMs) * 0.001); // wall-clock time: no speed-up/slow-down from timer jitter
    const float target = paramsHidden ? 1.0f : 0.36f;
    dragonAlpha += (target - dragonAlpha) * (1.0f - std::exp (-dt / 0.25f));
    repaint();
    const float ceil = proc.apvts.getRawParameterValue ("ceiling")->load();
    inMeter.setLevel (proc.inPeak.exchange (0.0f), ceil, proc.inputClipped.exchange (false));
    outMeter.setLevel (proc.outTruePeak.exchange (0.0f), ceil, proc.grLimiter.load() < -0.5f);

    bpmLabel.setText (juce::String (proc.currentBpm.load(), 1) + " BPM" + (proc.bpmFromHost.load() ? " (DAW)" : " (manual)"), juce::dontSendNotification);
    grLabel.setText ("Comp      " + juce::String (proc.grComp.load(), 1) + " dB\nDe-ess    " + juce::String (proc.grDeess.load(), 1)
                         + " dB\nMagic     " + juce::String (proc.grMagic.load(), 1) + " dB\nLimiter   " + juce::String (proc.grLimiter.load(), 1) + " dB",
                     juce::dontSendNotification);
    const bool on = proc.apvts.getRawParameterValue ("magicOn")->load() > 0.5f;
    magicLabel.setText ("MAGIC " + juce::String (on ? (int) proc.apvts.getRawParameterValue ("magic")->load() : 0) + "%  " + (on ? "[A]" : "[B]"), juce::dontSendNotification);

    if (proc.getCurrentProgram() != lastProgram)
    {
        lastProgram = proc.getCurrentProgram();
        presetBox.setSelectedId (lastProgram + 1, juce::dontSendNotification);
    }
}

void MixAuraEditor::paint (juce::Graphics& g)
{
    const float k = (float) getWidth() / kW;
    auto S = [k] (float x, float y, float w, float h) { return juce::Rectangle<float> (x * k, y * k, w * k, h * k); };

    if (sceneDim.isValid()) g.fillAll (kBg); // edges only; the baked scene covers the window
    else
    {
        g.setGradientFill (juce::ColourGradient (juce::Colour (0xff1c0d05), (float) getWidth() / 2, 0, kBg, (float) getWidth() / 2, (float) getHeight() * 0.6f, true));
        g.fillAll();
    }

    // Dragon: one smooth, slow, clock-driven motion (no jitter). It is a 2D illustration, animated as a whole:
    // breathing (rise/fall anchored at the chest), slow weight shift, living eyes and a fire glow that follows the breath.
    if (dragonScaled.isValid())
    {
        const float t = animationTime, W = (float) getWidth(), H = (float) getHeight();
        constexpr float twoPi = juce::MathConstants<float>::twoPi;
        const float breath = 0.5f - 0.5f * std::cos (twoPi * t / 4.8f);                    // 0..1, 4.8 s cycle
        const float sway   = std::sin (twoPi * t / 13.0f) * 0.6f + std::sin (twoPi * t / 29.0f) * 0.4f; // slow, non-repeating
        const float iw = (float) dragonScaled.getWidth(), ih = (float) dragonScaled.getHeight();
        const float pivotX = W * 0.5f, pivotY = H;                                          // chest/ground pivot
        const auto xf = juce::AffineTransform::translation ((W - iw) * 0.5f, (H - ih) * 0.5f)
                            .scaled (1.0f + 0.007f * breath, 1.0f + 0.011f * breath, pivotX, pivotY)
                            .rotated (0.0028f * sway, pivotX, pivotY)
                            .translated (0.0f, -2.0f * breath);
        g.setImageResamplingQuality (juce::Graphics::mediumResamplingQuality);
        // opaque pre-composited layers: one transformed blit per frame (two only during the 0.25 s fade)
        const float mix = juce::jlimit (0.0f, 1.0f, (dragonAlpha - 0.36f) / 0.64f);
        if (mix < 0.995f) g.drawImageTransformed (sceneDim, xf);
        if (mix > 0.005f) { g.setOpacity (mix); g.drawImageTransformed (sceneFull, xf); g.setOpacity (1.0f); }

        auto atImage = [&] (float nx, float ny) { juce::Point<float> p (nx * iw, ny * ih); return p.transformedBy (xf); };
        // living eyes: slow independent glow + rare soft blink
        const float blinkPhase = std::fmod (t, 7.3f);
        const float blink = blinkPhase < 0.22f ? std::sin (blinkPhase / 0.22f * juce::MathConstants<float>::pi) : 0.0f;
        const float eyeGlow = (0.30f + 0.18f * (0.5f + 0.5f * std::sin (twoPi * t / 3.1f))) * (1.0f - 0.8f * blink) * dragonAlpha;
        const float er = ih * 0.035f;
        for (auto e : { atImage (0.456f, 0.217f), atImage (0.544f, 0.217f) })
        {
            g.setGradientFill (juce::ColourGradient (juce::Colour (0xffffb347).withAlpha (eyeGlow), e.x, e.y,
                                                     juce::Colour (0x00ff6a00), e.x + er, e.y, true));
            g.fillEllipse (e.x - er, e.y - er, er * 2.0f, er * 2.0f);
        }
        // throat fire breathes with the body
        const auto m = atImage (0.497f, 0.42f);
        const float mr = ih * 0.09f;
        g.setGradientFill (juce::ColourGradient (juce::Colour (0xffff7a1a).withAlpha ((0.10f + 0.16f * breath) * dragonAlpha), m.x, m.y,
                                                 juce::Colour (0x00ff4000), m.x + mr, m.y, true));
        g.fillEllipse (m.x - mr, m.y - mr, mr * 2.0f, mr * 2.0f);

        // embers: slow upward drift, soft fade-in/out (no flicker)
        for (int i = 0; i < 40; ++i)
        {
            const float seed = (float) i * 17.173f;
            const float rnd = std::abs (std::sin (seed * 2.31f) * 43758.5f);
            const float fx = rnd - std::floor (rnd);
            const float cycle = std::fmod (t * (0.035f + 0.006f * (float) (i % 7)) + fx * 3.7f, 1.0f);
            const float x = (0.06f + 0.88f * fx) * W + std::sin (t * 0.35f + seed) * 14.0f;
            const float y = (1.0f - cycle) * H;
            const float radius = 1.2f + 1.4f * (float) (i % 3) * 0.5f;
            const float alpha = 0.55f * std::sin (cycle * juce::MathConstants<float>::pi) * (0.4f + 0.6f * dragonAlpha);
            g.setColour (juce::Colour (0xffffa33a).withAlpha (alpha));
            g.fillEllipse (x - radius, y - radius, radius * 2.0f, radius * 2.0f);
        }
    }

    if (! sceneDim.isValid())
    {
        g.setGradientFill (juce::ColourGradient (juce::Colour (0x00000000), 0, (float) getHeight() * 0.7f, juce::Colour (0x40ff5a00), 0, (float) getHeight(), false));
        g.fillRect (getLocalBounds());
    }
    g.setColour (kGoldDark);
    g.drawRoundedRectangle (S (3, 3, kW - 6, kH - 6), 12 * k, 2.0f);

    if (paramsHidden) return; // dragon-only mode: nothing but the dragon and its scene

    g.setGradientFill (juce::ColourGradient (juce::Colour (0xfffff6d6), 0, 6 * k, kGoldDark, 0, 42 * k, false));
    g.setFont (font (34 * k));
    g.drawText ("MIX AURA", S (14, 4, 300, 38), juce::Justification::centredLeft);
    g.setColour (kGold);
    g.setFont (font (12 * k));
    g.drawText ("VOCAL  -  PREMIUM", S (17, 41, 300, 15), juce::Justification::centredLeft);

    if (! paramsHidden)
    {
        const auto mc = S (430, 70, 140, 140).getCentre();
        g.setGradientFill (juce::ColourGradient (juce::Colour (0x80ff8a1f), mc.x, mc.y, juce::Colour (0x00ff8a1f), mc.x + 95 * k, mc.y, true));
        g.fillEllipse (mc.x - 95 * k, mc.y - 95 * k, 190 * k, 190 * k);
    }
}

void MixAuraEditor::resized()
{
    if (dragonImage.isValid() && getHeight() > 0)
    {   // pre-scale once (high quality); each frame then only applies a ~1% transform
        const int h = getHeight(), w = juce::roundToInt ((float) h * (float) dragonImage.getWidth() / (float) dragonImage.getHeight());
        dragonScaled = dragonImage.rescaled (w, h, juce::Graphics::highResamplingQuality);
        const float ox = (float) (w - getWidth()) * 0.5f;
        auto bake = [&] (float alpha) {
            juce::Image img (juce::Image::RGB, w, h, false);
            juce::Graphics g (img);
            g.setGradientFill (juce::ColourGradient (juce::Colour (0xff1c0d05), ox + (float) getWidth() / 2, 0, kBg, ox + (float) getWidth() / 2, (float) h * 0.6f, true));
            g.fillAll();
            g.setOpacity (alpha);
            g.drawImageAt (dragonScaled, 0, 0);
            g.setOpacity (1.0f);
            g.setGradientFill (juce::ColourGradient (juce::Colour (0x00000000), 0, (float) h * 0.7f, juce::Colour (0x40ff5a00), 0, (float) h, false));
            g.fillAll();
            return img;
        };
        sceneDim = bake (0.36f);
        sceneFull = bake (1.0f);
    }
    const float k = (float) getWidth() / kW;
    auto S = [k] (float x, float y, float w, float h) { return juce::Rectangle<float> (x * k, y * k, w * k, h * k).toNearestInt(); };
    auto place = [&] (LabeledKnob& kn, float x, float y, float w, float h, float labelH) {
        kn.label.setBounds (S (x, y, w, labelH));
        kn.label.setFont (font (labelH * 0.78f * k));
        kn.slider.setBounds (S (x, y + labelH, w, h - labelH));
        kn.slider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, (int) (w * k), (int) (16 * k));
    };

    // Original control positions and sizes are preserved. These small tabs only
    // toggle visibility; they never move, resize, or animate the controls.
    prevButton.setBounds (S (500, 12, 30, 30));
    presetBox.setBounds (S (534, 12, 280, 30));
    nextButton.setBounds (S (818, 12, 30, 30));
    qualityBox.setBounds (S (856, 12, 132, 30));
    syncButton.setBounds (S (500, 46, 110, 24));
    bpmLabel.setBounds (S (610, 46, 238, 24));
    bpmLabel.setFont (font (13 * k));

    paramsButton.setBounds (S (856, 46, 132, 24));
    licenseStatusLabel.setBounds (S (610, 72, 238, 22));
    licenseButton.setBounds (S (856, 72, 74, 22));
    roarButton.setBounds (S (322, 14, 88, 26));
    roarVol.setBounds (S (410, 16, 86, 22));

    inMeter.setBounds (S (10, 76, 56, 400));
    outMeter.setBounds (S (934, 76, 56, 400));

    magicKnob.slider.setBounds (S (430, 70, 140, 140));
    magicKnob.slider.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
    magicLabel.setBounds (S (400, 208, 200, 20));
    magicLabel.setFont (font (14 * k));
    abButton.setBounds (S (455, 230, 90, 26));

    place (ceilingKnob, 90, 100, 140, 150, 18);
    place (bpmKnob, 232, 100, 140, 150, 18);
    grLabel.setBounds (S (622, 100, 294, 148));
    grLabel.setFont (font (14 * k, false));
    grLabel.setMinimumHorizontalScale (0.6f);

    const float w1 = 840.0f / 8, w2 = 840.0f / 7;
    for (int i = 0; i < 8; ++i) place (mainKnobs[(size_t) i], 80 + i * w1, 284, w1, 94, 17);
    for (int i = 0; i < 6; ++i) place (mainKnobs[(size_t) i + 8], 80 + i * w2, 378, w2, 94, 17);
    // OUTPUT is intentionally larger and slightly taller for precise gain adjustment.
    place (mainKnobs[14], 800, 370, 140, 112, 17);

    // Bottom: EQ 6 bands (2 rows x 3) on the left, compressor + wet/dry on the right. No overlaps.
    const float bw = 584.0f / 3.0f;
    for (int b = 0; b < 6; ++b)
    {
        const float x = 72.0f + (float) (b % 3) * bw, y = 488.0f + (float) (b / 3) * 102.0f;
        eqBandLabels[(size_t) b].setBounds (S (x, y, bw - 8, 16));
        eqBandLabels[(size_t) b].setFont (font (12 * k));
        const float sw = (bw - 20.0f) / 3.0f;
        for (int c = 0; c < 3; ++c)
        {
            auto& eq = eqKnobs[(size_t) b * 3u + (size_t) c];
            eq.label.setBounds (S (x + c * (sw + 6.0f), y + 16, sw, 13));
            eq.label.setFont (font (10.5f * k));
            eq.slider.setBounds (S (x + c * (sw + 6.0f), y + 29, sw, 70));
            eq.slider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, (int) (sw * k), (int) (14 * k));
        }
    }
    const float cw = 264.0f / 3;
    for (int i = 0; i < 5; ++i)
        place (compKnobs[(size_t) i], 664 + (i % 3) * cw, 490 + (i / 3) * 100, cw, 98, 15);
    place (wetDry, 664 + 2 * cw, 590, cw, 98, 15);
}
