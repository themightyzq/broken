#pragma once
// Broken GUI: ONE industrial-dark panel showing everything at once (v0.22). It used to
// be a fixed 980x560 window with a MANGLE/EDIT toggle, so half the instrument was always
// hidden - you could not watch a filter envelope while turning the knob that feeds it.
//
// Everything now lays out at a fixed DESIGN size inside `content`, which is then SCALED to
// whatever size the user drags the window to. That keeps every existing layout calculation
// in design coordinates (nothing needed re-tuning) at the cost of a locked aspect ratio.
// See docs/PANEL.md for the control spec this implements.

#include "PluginProcessor.h"
#include "ui/Theme.h"
#include "ui/BrokenLookAndFeel.h"
#include "ui/PresetBar.h"
#include "ui/MangleView.h"
#include "ui/EditView.h"
#include "ui/ReadoutParse.h"

namespace broken
{
class BrokenEditor : public juce::AudioProcessorEditor,
                     private juce::ComponentListener
{
public:
    explicit BrokenEditor (BrokenProcessor&);
    ~BrokenEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;

    // design coordinates: header + MANGLE + EDIT, everything visible together.
    // Matches ClaudeDesign/design_handoff_broken_ui/README.md's Layout section (1520 wide,
    // 18px side padding, 10px gaps, top row 300|620|1fr, bottom row 3 equal columns +
    // MODULE TRIMS/TIME) — see MangleView/EditView::resized() for the grid math.
#if BROKEN_FX
    // Compact-but-capable FX window: PLAY (MangleView) and ENVELOPES (EditView) are
    // hidden (they never fire in an effect -- no notes, ever), but item 4/item 5 give FX
    // back a sample slot (waveform + WINDOW pos/len knobs in SOURCE) and its TAPE block,
    // and item 2 gives FX back OSCILLATOR (the Table mod source reads its shape) sharing
    // EditView's top row with WAVESHAPER two-up instead of three-up.
    // SOURCE widens back to the instrument's own 300 (MangleView::resized) so the
    // waveform display has the same room it has in the instrument; designW grows by the
    // same 100 px so MANGLE (620) and OUTPUT (544) keep their tuned widths unchanged:
    // designW = 1520 (was 1420 when SOURCE was still narrowed to 200).
    // mangleH = 500 (was 460): the new SOURCE column's content (waveform 150 + WINDOW row
    // + PITCH/FINE row + TUNE + IN TRIM + tuner, see MangleView::layoutSourceFX) needs
    // ~487 px minimum; MANGLE's own content still only needs ~440 (unchanged -- its
    // `extra` calc absorbs the slack), and TAPE (playTapeRowH=350) + a 10px gap + OUTPUT's
    // ~101px minimum only needs ~461, both comfortably under 500.
    static constexpr int designW      = 1520;
    static constexpr int headerH      = 48;
    static constexpr int mangleH      = 500;
    static constexpr int editH        = 415;
    static constexpr int designH      = headerH + mangleH + editH + 16;
#else
    static constexpr int designW      = 1520;
    static constexpr int headerH      = 48;    // logo + stamp + preset bar
    static constexpr int mangleH      = 545;   // SOURCE column needs this much (top row)
    static constexpr int editH        = 415;   // ENVELOPES/OSCILLATOR/WAVESHAPER row + MODULE TRIMS/TIME row
    static constexpr int designH      = headerH + mangleH + editH + 16;
#endif

    // Default (fresh instance) window: the design size scaled down to fit inside
    // defaultMaxW x defaultMaxH, so it fits a 13-inch laptop screen with room for the
    // host's own window chrome (2026-10-01; it used to open at the full 1520 px design
    // width). Instrument: 1158 x 780 (0.76x); FX: 1211 x 780 (0.80x). The user's own size
    // is saved with the session and wins on reopen; the resize range stays 0.65x-2x.
    static constexpr int defaultMaxW = 1280;
    static constexpr int defaultMaxH = 780;
    static int defaultWidth()
    {
        const double s = juce::jmin (1.0, (double) defaultMaxW / designW, (double) defaultMaxH / designH);
        return juce::roundToInt (designW * s);
    }

    static constexpr int logoH = 37;

    static const char* productName() noexcept
    {
#if BROKEN_FX
        return "Broken FX";
#else
        return "Broken";
#endif
    }
    // The product's key in the Hub's version file (ZQSFX_AudioTools/installer/products.txt).
    static const char* updateProductId() noexcept
    {
#if BROKEN_FX
        return "brokenfx";
#else
        return "broken";
#endif
    }

    // What the House About box shows; public so the snapshot tool's --house-audit can check it.
    zqsfx::ui::AboutInfo makeAboutInfo();
    void showAboutBox();
    // The About box covers the whole window, but a screen reader could still reach and turn
    // the knobs under it (AT-128). While one is a child of the editor, the panel beneath is
    // taken out of the accessibility tree; it comes back when the box closes. JUCE only calls
    // childrenChanged for a removal while the window is on screen, so the editor also listens
    // to the box itself and hears it leave in any case (componentParentHierarchyChanged).
    void childrenChanged() override;
    bool isPanelAccessible() const noexcept { return content.isAccessible(); }
private:
    void componentParentHierarchyChanged (juce::Component&) override;
    void updatePanelAccessibility();
    // Set first thing in the destructor: while the members are destroyed, JUCE still calls
    // childrenChanged on a window that is on screen, which must not re-attach the listener.
    bool tearingDown = false;
public:
    zqsfx::ui::LogoMark& getLogo() noexcept { return logo; }
    zqsfx::ui::UpdateNotice* getUpdateNotice() noexcept { return updateNotice.get(); }

private:
    // Holds the whole panel at the design size; the transform on THIS is what scales.
    struct Content : juce::Component
    {
        void paint (juce::Graphics& g) override;
        void resized() override;
        BrokenEditor* owner = nullptr;
    };

    BrokenProcessor& proc;
    ui::BrokenLookAndFeel lookAndFeel;
    juce::TooltipWindow tooltipWindow;

    Content content;
    // Grime: noise + vignette + corner blotches + slot-head screws, baked once per size
    // into an image and composited last. Purely cosmetic; never intercepts the mouse.
    struct Grime : juce::Component
    {
        Grime() { setInterceptsMouseClicks (false, false); }
        void paint (juce::Graphics& g) override;
        void resized() override { cache = {}; }
        juce::Image cache;
    };
    Grime grime;
    // "BROKEN" with the K drawn mirrored (the user's nod to the album lettering). Font is
    // the panel's system bold for now; a custom face is the user's to supply.
    struct Logo : juce::Component, juce::SettableTooltipClient
    {
        void paint (juce::Graphics& g) override;
        void mouseUp (const juce::MouseEvent& e) override
        {
            if (onClick && e.mouseWasClicked()) onClick();
        }
        std::function<void()> onClick; // opens the House About box (was the v0.34 overlay)
    };
    Logo title;

    ui::PresetBar presetBar;

    ui::MangleView mangleView;
    ui::EditView editView;

    // The ZQ SFX mark, far right of the header (House header: name left, preset bar centre,
    // mark right; style guide section 5). It opens the House About box and carries the
    // Update notice's "!" badge. 37 design px tall: 24 px on screen at the 0.65x size floor.
    zqsfx::ui::LogoMark logo { productName() };
    std::unique_ptr<zqsfx::ui::UpdateNotice> updateNotice; // after logo: destroyed first

    juce::ComponentBoundsConstrainer constrainer;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (BrokenEditor)
};
} // namespace broken
