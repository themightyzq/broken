#include "PluginEditor.h"

#ifndef BROKEN_VERSION
 #define BROKEN_VERSION "dev" // defined by CMake for the plugin target
#endif

namespace broken
{
// the size the user last dragged the window to, stored on the APVTS state tree so it
// rides along with getStateInformation and comes back on reopen
static const juce::Identifier kEditorWidth ("editorWidth");

void BrokenEditor::Logo::paint (juce::Graphics& g)
{
    auto* lnf = dynamic_cast<ui::BrokenLookAndFeel*> (&getLookAndFeel());
    const juce::Font f = lnf != nullptr ? lnf->silkFont (19.0f, true).withExtraKerningFactor (0.42f)
                                        : juce::Font (juce::FontOptions (16.0f, juce::Font::bold));
    g.setFont (f);
    g.setColour (ui::colour::logoBright);
    const float baseline = ((float) getHeight() + f.getAscent() - f.getDescent()) * 0.5f;
    float x = 0.0f;
    auto width = [&f] (const juce::String& t) { return juce::GlyphArrangement::getStringWidth (f, t); };

    g.drawSingleLineText ("BRO", (int) x, (int) baseline);
    x += width ("BRO");
    {
        // the K, flipped about its own centre so it reads backwards
        const float kw = width ("K");
        juce::Graphics::ScopedSaveState ss (g);
        g.addTransform (juce::AffineTransform::scale (-1.0f, 1.0f, x + kw * 0.5f, baseline));
        g.drawSingleLineText ("K", (int) x, (int) baseline);
        x += kw;
    }
    g.drawSingleLineText ("EN", (int) x, (int) baseline);

}

zqsfx::ui::AboutInfo BrokenEditor::makeAboutInfo()
{
    zqsfx::ui::AboutInfo info;
    info.productName = productName();
    info.version     = BROKEN_VERSION;
    // The old overlay's own lines (the version, licence and company rows are the House box's).
    info.credits     = { "A sample mangler in the spirit of vintage sample-mangling hardware, "
                         "as heard all over early-90s industrial records.",
                         "Knobs: CC0 designs from the g200kg KnobGallery (SolurOathLabs, dh96, C. Anders).",
                         "Fonts: Barlow Condensed, VT323, IBM Plex Mono (SIL OFL).",
                         "Built with JUCE." };
    info.sourceUrl   = "https://github.com/themightyzq/broken";
    info.processor   = &proc;   // the "Delay:" row, read live (Broken FX: its fixed input-stage delay)
    info.productId   = updateProductId();
    return info;
}

void BrokenEditor::showAboutBox()
{
    if (updateNotice != nullptr)
        updateNotice->refresh();
    // Hosted on the editor, not on `content`: Content::resized() brings the grime to the
    // front, which would paint over a box living inside it. The box covers the whole window.
    zqsfx::ui::AboutBox::show (*this, makeAboutInfo(), &logo);
}

void BrokenEditor::childrenChanged()
{
    // AboutBox::show adds the box to this editor, which lands here; so does every other child
    // change, which this re-checks harmlessly. Each box is also watched (adding twice is a
    // no-op), so its removal is heard even when the window is not on screen.
    if (tearingDown)
        return;
    for (auto* c : getChildren())
        if (dynamic_cast<zqsfx::ui::AboutBox*> (c) != nullptr)
            c->addComponentListener (this);
    updatePanelAccessibility();
}

void BrokenEditor::componentParentHierarchyChanged (juce::Component& c)
{
    if (c.getParentComponent() != this) // an About box left the editor (close())
        c.removeComponentListener (this);
    updatePanelAccessibility();
}

void BrokenEditor::updatePanelAccessibility()
{
    if (tearingDown)
        return;
    bool aboutOpen = false;
    for (auto* c : getChildren())
        aboutOpen = aboutOpen || dynamic_cast<zqsfx::ui::AboutBox*> (c) != nullptr;
    content.setAccessible (! aboutOpen);
}

void BrokenEditor::Content::paint (juce::Graphics& g)
{
    g.setGradientFill (broken::ui::gradients::chassis (getLocalBounds().toFloat()));
    g.fillAll();
    g.setColour (ui::colour::ruleTitle);
    g.drawLine (0.0f, (float) headerH, (float) getWidth(), (float) headerH, 1.0f);

}

void BrokenEditor::Grime::paint (juce::Graphics& g)
{
    const int w = getWidth(), h = getHeight();
    if (w <= 0 || h <= 0) return;
    if (! cache.isValid() || cache.getWidth() != w || cache.getHeight() != h)
    {
        // Bake once per size. JUCE has no CSS "overlay" blend; a pre-baked low-alpha
        // noise field reads the same at this opacity (deliberate approximation of the
        // reference). Seeded, so the grime pattern is stable across repaints.
        cache = juce::Image (juce::Image::ARGB, w, h, true);
        juce::Graphics ig (cache);
        juce::Random rng (0xB2073); // fixed seed: the grime never shifts between repaints
        for (int i = 0; i < w * h / 48; ++i)
        {
            const int px = rng.nextInt (w), py = rng.nextInt (h);
            const bool bright = rng.nextBool();
            ig.setColour ((bright ? juce::Colours::white : juce::Colours::black)
                              .withAlpha (0.01f + rng.nextFloat() * 0.03f));
            ig.fillRect (px, py, 1 + rng.nextInt (2), 1);
        }
        // vignette
        juce::ColourGradient vig (juce::Colours::transparentBlack, (float) w * 0.5f, (float) h * 0.45f,
                                  juce::Colours::black.withAlpha (0.18f), 0.0f, 0.0f, true);
        ig.setGradientFill (vig);
        ig.fillRect (0, 0, w, h);
        // two corner blotches
        for (auto c : { juce::Point<float> (w * 0.06f, h * 0.94f), juce::Point<float> (w * 0.96f, h * 0.08f) })
        {
            juce::ColourGradient b (juce::Colours::black.withAlpha (0.12f), c.x, c.y,
                                    juce::Colours::transparentBlack, c.x + w * 0.12f, c.y + w * 0.12f, true);
            ig.setGradientFill (b);
            ig.fillEllipse (c.x - w * 0.12f, c.y - w * 0.12f, w * 0.24f, w * 0.24f);
        }
        // four slot-head screws, random slot angles (seeded)
        for (auto p : { juce::Point<float> (10.0f, 10.0f), { (float) w - 10.0f, 10.0f },
                        { 10.0f, (float) h - 10.0f }, { (float) w - 10.0f, (float) h - 10.0f } })
        {
            const float r = 6.0f;
            juce::ColourGradient steel (juce::Colour (0xff9aa0a4), p.x - 2, p.y - 2,
                                        juce::Colour (0xff3c4043), p.x + r, p.y + r, true);
            ig.setGradientFill (steel);
            ig.fillEllipse (p.x - r, p.y - r, r * 2, r * 2);
            ig.setColour (juce::Colours::black.withAlpha (0.8f));
            ig.drawEllipse (p.x - r, p.y - r, r * 2, r * 2, 1.0f);
            const float a = rng.nextFloat() * juce::MathConstants<float>::pi;
            ig.drawLine (p.x - std::cos (a) * (r - 1.5f), p.y - std::sin (a) * (r - 1.5f),
                         p.x + std::cos (a) * (r - 1.5f), p.y + std::sin (a) * (r - 1.5f), 1.6f);
        }
    }
    g.drawImageAt (cache, 0, 0);
}

void BrokenEditor::Content::resized()
{
    if (owner == nullptr) return;
    auto area = getLocalBounds();

    auto top = area.removeFromTop (headerH);
    // House header: wordmark left, preset bar centred, ZQ SFX mark right
    owner->title.setBounds (top.removeFromLeft (150).withTrimmedLeft (14));
    auto markArea = top.removeFromRight (logoH + 28); // mark plus clear space each side
    owner->logo.setBounds (markArea.withSizeKeepingCentre (logoH, logoH).translated (-10, 0)); // clear of the corner screw
    auto bar = getLocalBounds().removeFromTop (headerH).reduced (6, 4);
    const int barW = juce::jmin (620, top.getWidth() - 12);
    owner->presetBar.setBounds (bar.withSizeKeepingCentre (barW, bar.getHeight()));

    area.removeFromTop (4);
    owner->mangleView.setBounds (area.removeFromTop (mangleH));
    area.removeFromTop (4);
    owner->editView.setBounds (area.removeFromTop (editH));

    // grime paints over EVERYTHING in the content (it never takes the mouse)
    owner->grime.setBounds (getLocalBounds());
    owner->grime.setVisible (true);
    owner->grime.toFront (false);
    owner->logo.toFront (false); // the ZQ SFX mark never wears the grime (style guide section 5)
}

BrokenEditor::BrokenEditor (BrokenProcessor& p)
    : AudioProcessorEditor (p),
      proc (p),
      tooltipWindow (this, 500),
      presetBar (p),
      mangleView (p),
      editView (p)
{
    setLookAndFeel (&lookAndFeel);


    content.owner = this;
    content.addAndMakeVisible (title);
    title.setTooltip ("About " + juce::String (productName()) + juce::String::fromUTF8 (" \xe2\x80\x94 version, delay, licence, credits."));
    title.setMouseCursor (juce::MouseCursor::PointingHandCursor);
    title.onClick = [this] { showAboutBox(); };
    logo.onClick = [this] { showAboutBox(); };
    content.addAndMakeVisible (logo);
    // House Update notice: reads the Hub's version file at most once a day, in the background,
    // and badges the mark when a newer version exists. Never downloads or installs anything.
    // Tests switch it off with ZQSFX_UPDATE_URL=off and ZQSFX_UPDATE_SETTINGS_DIR.
    updateNotice = std::make_unique<zqsfx::ui::UpdateNotice> (logo, updateProductId(), BROKEN_VERSION);
    content.addChildComponent (grime);   // made visible + sized in Content::resized
    content.addAndMakeVisible (presetBar);
    content.addAndMakeVisible (mangleView);
    content.addAndMakeVisible (editView);   // no toggle: both are always visible now
    addAndMakeVisible (content);

    // Uniform scaling keeps every block's internal layout in design coordinates, so the
    // aspect ratio is locked; the alternative is maintaining a layout per size.
    constrainer.setFixedAspectRatio ((double) designW / (double) designH);
    // Minimum = 0.65x of the design size (988x666): the workspace rule that editors stay usable on a
    // 13-inch laptop (1512x982) needs a real shrink floor, not the 100% (no-shrink) floor
    // this constant briefly held. That 100% floor existed because the six module on/off
    // switches (wsLight/modLight/fltLight/resLight/invLight/dlyLight, MangleView.h) were
    // sized to exactly geom::minHitTargetPx (22px) in design coordinates, with zero margin
    // -- shrinking at all would have put them under the house 22px accessibility floor.
    // Resolved the other way instead: MangleView.h's layoutModuleColumn now gives each
    // switch a 34px-design hit box (ceil(22 / 0.65) = 33.85, rounded up) while the drawn
    // LED itself stays its original small size, centred -- so at this 0.65x floor the
    // switches land at 34*0.65 = 22.1 screen px, back at (just over) the floor. The
    // next-smallest control, geom::knobS (the POS/LEN/IN TRIM/SPREAD/ADSR/BEND dials,
    // 40px), lands at 40*0.65 = 26px, comfortably clear. The controls that USED to drop
    // below 22px at this floor (the 33px-design Combo dropdowns, the 24-26px TextToggle
    // buttons, the SAW/SQUARE/FLAT curve buttons, the preset bar's `<`/`>` step buttons)
    // were fixed afterwards in 2fcd156 (see the CHANGELOG entry "v0.35.1 follow-up: 22 px
    // hit targets at the 0.65x floor"): they keep their drawn size but are wrapped in
    // HitPad (ui/HitPad.h), which pads the clickable area. Every Button/ComboBox/Slider/
    // HitPad now meets 22px at the 0.65x floor, verified by the
    // `broken_ui_snapshot --hit-audit` / `broken_fx_ui_snapshot --hit-audit` gates.
    // Maximum = 2x the design size: growing has no accessibility downside, so this is a
    // generous but otherwise arbitrary ceiling. Text stays >= 9 pt on screen at every size
    // in this range (BrokenLookAndFeel.h raises any font the scale would draw smaller;
    // gated by `broken_ui_snapshot --text-audit`), and a fresh instance opens at
    // defaultWidth(), not at the design size (PluginEditor.h).
    // The 988x666 the comment above walks through is 0.65x of the INSTRUMENT's own
    // 1520x1024 design size; computing it from designW/designH keeps that same floor
    // ratio (and the same reasoning) for the FX build's smaller design size too, instead
    // of hardcoding the instrument's numbers into a file both builds share.
    constrainer.setSizeLimits (juce::roundToInt (designW * 0.65), juce::roundToInt (designH * 0.65),
                               designW * 2, designH * 2);
    setConstrainer (&constrainer);
    setResizable (true, true);
    // AudioProcessorEditor::setResizeLimits() is deliberately NOT used here: once a custom
    // constrainer has been installed via setConstrainer() (above), JUCE's own
    // setResizeLimits() hits `jassertfalse` and returns without changing anything
    // (juce_AudioProcessorEditor.cpp: "if you've set up a custom constrainer then these
    // settings won't have any effect") -- calling it after this point would assert in
    // debug builds and silently do nothing in release. constrainer.setSizeLimits() above
    // is the real mechanism in effect.

    // Restore the user's last window width, clamped to the (now 0.65x-2x) resize range.
    // A fresh instance opens at defaultWidth() (fits a 13-inch laptop, see PluginEditor.h),
    // not at the 1520 px design width, which hosts showed at about 1500 px wide.
    int w = defaultWidth();
    if (auto v = proc.apvts.state.getProperty (kEditorWidth); ! v.isVoid())
        w = juce::jlimit (juce::roundToInt (designW * 0.65), designW * 2, (int) v);
    setSize (w, juce::roundToInt ((double) w * designH / designW));

    zqsfx::ui::enableFocusRings (*this);
    // typed values read in the units each knob's readout shows ("50 %", "10.3 kHz")
    ui::installReadoutParsers (*this);
}

BrokenEditor::~BrokenEditor()
{
    // A box still open is deleted by the Component destructor after this one has run; it
    // must not call back into this half-destroyed editor (tearingDown stops childrenChanged,
    // which JUCE still sends while the members go, from re-attaching it).
    tearingDown = true;
    for (auto* c : getChildren())
        c->removeComponentListener (this);
    updateNotice.reset();
    setConstrainer (nullptr);
    setLookAndFeel (nullptr);
}

void BrokenEditor::paint (juce::Graphics& g)
{
    g.fillAll (ui::colour::bg); // behind the scaled content, for any rounding sliver
}

void BrokenEditor::resized()
{
    const double scale = (double) getWidth() / (double) designW;
    content.setTransform (juce::AffineTransform::scale ((float) scale));
    content.setBounds (0, 0, designW, designH); // always design size; the transform sizes it

    proc.apvts.state.setProperty (kEditorWidth, getWidth(), nullptr);
}
} // namespace broken
