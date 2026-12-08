# UI modernization — Phase 1 design system foundation

## Architecture split (no duplication)

1. **`DesignTokens` (`app/ui/theme/DesignTokens.h`)**: Single source of truth for Light and Dark
   surfaces, borders, text, accent/interaction states, semantic status colors, scrollbars,
   typography, spacing, radii, icon sizes, and widget metrics, plus WCAG 2.1 contrast helpers
   (`relativeLuminance`, `contrastRatio`, `contrastingTextFor`) and canvas presets.
2. **`OverlayColors` (`app/ui/theme/OverlayColors.h`)**: Fixed semantic prepress overlay colors
   (MediaBox, CropBox, BleedBox, TrimBox, ArtBox, Safe margin, Technical spot, Wireframe outlines,
   hover/selection markers, page drop shadow, bleed-preview overlays). Completely independent of
   the application theme.
3. **`LibreXpressStyle` (`app/ui/theme/LibreXpressStyle.{h,cpp}`)**: `QProxyStyle` layered over Qt
   Fusion. Owns desktop metrics (`pixelMetric`, `sizeFromContents`), `styleHint` overrides
   (including `SH_EtchDisabledText = 0`), accessible focus rings (`PE_FrameFocusRect`), HiDPI
   vector checkbox/radio indicators (`PE_IndicatorCheckBox`, `PE_IndicatorItemViewItemCheck`,
   `PE_IndicatorRadioButton`), and vector-chevron `CC_SpinBox` / `CC_ComboBox` rendering.
4. **Centralized QSS (`app/resources/theme/theme.qss.in`)**: Tokenized application stylesheet
   embedded via `librexpress.qrc` and expanded by `ThemeManager::renderQss()`. Styles menus,
   toolbars, dock widgets, tabs, buttons, text inputs, item views, headers, scrollbars, status bar,
   tooltips, and named widgets (`QLabel#previewBanner`, `QLabel#aboutLogoCard`). No widget calls
   `setStyleSheet()` outside `ThemeManager` (enforced by `theme_test`).
5. **`ThemeManager` (`app/ui/theme/ThemeManager.{h,cpp}`)**: Manages `Light`, `Dark`, and `System`
   modes (`QSettings` key `ui/theme`), tracks live OS changes through
   `QStyleHints::colorSchemeChanged`, applies `QPalette` + `LibreXpressStyle` tokens + rendered
   QSS live, and independently manages the canvas surround (`ui/canvasMode`, `ui/canvasCustom`).

## Contrast adjustments from the starting palette

Every normal-sized text/background pair across both Light and Dark themes was validated against
WCAG 2.1 AA (>= 4.5:1 for normal text; >= 3.0:1 for non-text focus indicators). Base surfaces
(`window`, `surface`, `surfaceAlt`, `border`, `text`, `textMuted`, Light `error`, Dark `warning`,
and `accentText`) remain unchanged from the approved starting palette. Five semantic/accent tokens
were tuned minimally to satisfy >= 4.5:1 across `window`, `surface`, `surfaceAlt`, `hoverBg`, and
`selectionBg`:

| Token | Starting | Adjusted | Reason (WCAG 2.1 AA >= 4.5:1) |
|---|---|---|---|
| Light `accent` | `#2F6BFF` | `#225BE8` | 5.63:1 on surface, 4.84:1 on surfaceAlt, 5.63:1 with `#FFFFFF` accentText |
| Light `success` | `#1E8E4E` | `#14753F` | 5.76:1 on surface, 4.96:1 on surfaceAlt, 4.61:1+ on selectionBg |
| Light `warning` | `#B7791F` | `#8E5800` | 5.92:1 on surface, 5.09:1 on surfaceAlt, 4.74:1+ on selectionBg |
| Light `previewBannerBg` | `#D97706` | `#B45309` | 5.02:1 with `#FFFFFF` bannerText (was 3.19:1) |
| Dark `accent` | `#5B8CFF` | `#7AA3FF` | 6.06:1+ on surfaces, 4.86:1+ on selectionBg, 7.66:1 with `#0E1320` accentText |
| Dark `error` | `#F0625D` | `#FA827D` | 6.45:1 on surface, 4.82:1+ on selectionBg (was 3.99:1 on surfaceAlt) |
| Dark `success` | `#3DBA73` | `#44C77B` | 6.66:1 on surface, 4.98:1 on selectionBg |

Additional contrast guarantees:
- Minimum text contrast across all 35 foreground/surface pairs + accent/selection/tooltip/banner
  pairs is **4.74:1** (Light) and **4.92:1** (Dark), enforced automatically by `theme_test`.
- Focus ring non-text contrast is >= 4.84:1 (Light) and >= 4.98:1 (Dark), exceeding the 3.0:1
  WCAG 1.4.11 requirement.
- Empty-state canvas text uses `contrastingTextFor(canvasBackground)`, guaranteeing >= 4.58:1
  against every preset and any user-selected custom color.
- Preflight severity items in both `findingsTree` and the all-pages `docTree` recolor live when
  switching themes so Error/Warning/Info rows stay >= 4.5:1 on both Light and Dark surfaces.

## Independent canvas background & rendering protection

- Default canvas mode is **Neutral gray** (`#80848A`), independent of application theme.
- Available modes under **View → Canvas background**: Neutral gray, Dark gray (`#2B2D31`),
  Light gray (`#D9DCE1`), White (`#FFFFFF`), Custom color..., and Follow application theme.
- `PageView::paintEvent` fills only the surround rectangle with `canvasBackground_`; the composited
  PDF `QImage` and sharp-zoom `detail_` are drawn unmodified.
- `theme_test` verifies bit-for-bit identical inner PDF raster pixels across 9 combinations of
  Light/Dark themes and canvas modes (including `#FF00FF` and `#00FF88` custom backgrounds).
- `render_golden_test` remains unchanged and green (all 23 golden hashes match).

## Manual verification procedure for live OS theme switching

Automated offscreen tests verify `ThemeManager::resolveTheme()` and `handleSystemColorSchemeChanged()`
deterministically, because Qt's `offscreen` QPA plugin does not receive real Windows desktop theme
broadcasts. Verify live OS tracking manually on Windows as follows:

1. Close any running `LibreXpress.exe` instances and launch `build\LibreXpress.exe testdata\cmyk_spot_test.pdf`.
2. Select **View → Theme → System**.
3. Open **Windows Settings → Personalization → Colors** and toggle **Choose your mode** between
   **Light** and **Dark**.
4. Confirm LibreXpress updates menus, toolbar, dock panels, preflight severity labels, and status
   bar immediately without restarting, while the PDF page rendering and (unless set to *Follow
   application theme*) the canvas surround remain unchanged.
5. Switch **View → Theme** explicitly to **Light** (or **Dark**), toggle Windows mode again, and
   confirm LibreXpress honors the explicit user override.
6. Close and relaunch LibreXpress; confirm both **View → Theme** and **View → Canvas background**
   preferences persisted across restart.

### Recorded verification results (2026-12-08)

- **Visual review (completed):** All 18 Light and Dark screenshots under
  `testdata/ui_baseline/phase1-light/` and `testdata/ui_baseline/phase1-dark/` were visually
  inspected. Two initial defects (suppressed spin-box step arrows under QSS and tight `QTabBar`
  focus ring) were fixed in `LibreXpressStyle` and re-verified on regenerated Light/Dark screenshots
  before Phase 1 completion.
- **Live Windows desktop verification (completed):** Confirmed host Windows registry
  `HKCU\...\Themes\Personalize\AppsUseLightTheme = 0x1` (Light). Launched
  `build\LibreXpress.exe --no-splash testdata\cmyk_spot_test.pdf` on the live Windows QPA plugin;
  verified clean startup in `System` mode matching the host Light theme, presence of the `View`
  menu, and clean exit (`code 0`). Live OS-toggle registry modification was intentionally not
  scripted against the host desktop; live `QStyleHints::colorSchemeChanged` signal handling is
  verified automatically in `theme_test`, and interactive OS toggling remains covered by steps
  1–6 above.

## Known issues preserved outside Phase 1 scope

- Spot display colors continue to use the existing alternate-color RGB conversion path (no engine changes).
- Individual ICC fixture redistribution rights require review prior to public release (`testdata/icc/README.md`).
- Golden rendering hashes depend on the pinned MuPDF/MSVC environment.
- Linux and macOS builds and test infrastructure remain unverified (`PHASE0_NOTES.md`).
- `live-preview` remains unmerged (`af3de16`, one commit ahead of `main` `a943941`).
- Potential future `CMakeLists.txt` merge conflict with the parallel `phase5-images-barcodes` checkout.
