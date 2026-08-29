#include <Arduino.h>
#include <EInkDisplay.h>
#include <Epub.h>
#include <FsBridge.h>
#include <GfxRenderer.h>
#include <InputManager.h>
#include <Jbig2ToBmpConverter.h>
#include <JpegToBmpConverter.h>  // v2.0.63: warmup() pre-allocates JPEGDEC+arena from setup()

#include <functional>  // std::function — used by dev-harness rm-tree lambda recursion
#include <LittleFS.h>  // Must be before SdFat includes to avoid FILE_READ/FILE_WRITE redefinition
#include <SDCardManager.h>
#ifdef XTENIA_DEV_HARNESS
#include <XteniaDevHarness.h>
#endif
#include <SPI.h>
#include <builtinFonts/reader_2b.h>
#include <builtinFonts/reader_bold_2b.h>
#include <builtinFonts/reader_italic_2b.h>
// XSmall font (12pt)
#include <builtinFonts/reader_xsmall_bold_2b.h>
#include <builtinFonts/reader_xsmall_italic_2b.h>
#include <builtinFonts/reader_xsmall_regular_2b.h>
#include <driver/gpio.h>
#include <esp_system.h>
// Medium font (16pt)
#include <builtinFonts/reader_medium_2b.h>
#include <builtinFonts/reader_medium_bold_2b.h>
#include <builtinFonts/reader_medium_italic_2b.h>
// Large font (18pt)
#include <Logging.h>
#include <builtinFonts/reader_large_2b.h>
#include <builtinFonts/reader_large_bold_2b.h>
#include <builtinFonts/reader_large_italic_2b.h>
#include <builtinFonts/reader_xlarge_2b.h>
#include <builtinFonts/small14.h>
#include <builtinFonts/ui_12.h>
#include <builtinFonts/ui_bold_12.h>
// Embedded JetBrains Mono NL (OFL 1.1; see scripts/jetbrains/OFL.txt).
// Sizes 4 / 10 / 11 / 12 / 13 — regular only.  Removes per-glyph SD I/O
// from cold-render paths and survives SD failures.  Bold/italic styles
// degrade to fakeBold (multi-pass regular draw); see TextBlock::render.
#include <builtinFonts/jetbrains_mono_4_2b.h>
#include <builtinFonts/jetbrains_mono_5_2b.h>
#include <builtinFonts/jetbrains_mono_10_2b.h>
#include <builtinFonts/jetbrains_mono_11_2b.h>
#include <builtinFonts/jetbrains_mono_12_2b.h>
#include <builtinFonts/jetbrains_mono_13_2b.h>
// PT Mono (ParaType, OFL 1.1) — geometric monospace optimised for Cyrillic.
// IBM Plex Mono (IBM, OFL 1.1) — humanist monospace.
#include <builtinFonts/ibm_plex_mono_4_2b.h>
#include <builtinFonts/ibm_plex_mono_5_2b.h>
#include <builtinFonts/ibm_plex_mono_10_2b.h>
#include <builtinFonts/ibm_plex_mono_11_2b.h>
#include <builtinFonts/ibm_plex_mono_12_2b.h>
#include <builtinFonts/ibm_plex_mono_13_2b.h>
// Literata (Type Network for Google Fonts, OFL 1.1) — serif designed for
// e-ink reading.  Used as the body font in the Literata builtin theme.
#include <builtinFonts/literata_4_2b.h>
#include <builtinFonts/literata_5_2b.h>
#include <builtinFonts/literata_10_2b.h>
#include <builtinFonts/literata_11_2b.h>
#include <builtinFonts/literata_12_2b.h>
#include <builtinFonts/literata_13_2b.h>
// Body reader sizes — regular + bold + italic per size.
#include <builtinFonts/literata_14_bold_2b.h>
#include <builtinFonts/literata_14_italic_2b.h>
#include <builtinFonts/literata_14_regular_2b.h>
#include <builtinFonts/literata_16_bold_2b.h>
#include <builtinFonts/literata_16_italic_2b.h>
#include <builtinFonts/literata_16_regular_2b.h>
#include <builtinFonts/literata_18_bold_2b.h>
#include <builtinFonts/literata_18_italic_2b.h>
#include <builtinFonts/literata_18_regular_2b.h>

#include "Battery.h"
#include "FontManager.h"
#include "MappedInputManager.h"
#include "ThemeManager.h"
#include "config.h"
#include "content/ContentTypes.h"
#include "ui/Elements.h"

#define TAG "MAIN"

// New refactored core system
#include "core/BootMode.h"
#include "core/CrashDebug.h"
#include "core/Clock.h"
#include "core/Core.h"
#include "core/StateMachine.h"
#include "images/SnapixLogo.h"
#include "states/AppLauncherState.h"
#include "states/CalibreSyncState.h"
#include "states/ErrorState.h"
#include "states/FileListState.h"
#include "states/HomeState.h"
#include "states/NetworkState.h"
#include "states/ReaderState.h"
#include "states/SettingsState.h"
#include "states/SleepState.h"
#include "states/StartupState.h"
#include "ui/views/BootSleepViews.h"

#define SPI_FQ 40000000
// Display SPI pins (custom pins for XteinkX4, not hardware SPI defaults)
#define EPD_SCLK 8   // SPI Clock
#define EPD_MOSI 10  // SPI MOSI (Master Out Slave In)
#define EPD_CS 21    // Chip Select
#define EPD_DC 4     // Data/Command
#define EPD_RST 5    // Reset
#define EPD_BUSY 6   // Busy

#define UART0_RXD 20  // Used for USB connection detection

#define SD_SPI_MISO 7

#define SERIAL_INIT_DELAY_MS 10
// Не держим загрузку ради подключения host-side terminal: CDC может открыться и позже,
// а длинное ожидание здесь напрямую ухудшает boot-to-UI latency.
#define SERIAL_READY_TIMEOUT_MS 150

EInkDisplay einkDisplay(EPD_SCLK, EPD_MOSI, EPD_CS, EPD_DC, EPD_RST, EPD_BUSY);
InputManager inputManager;
MappedInputManager mappedInputManager(inputManager);
GfxRenderer renderer(einkDisplay);

// Extern references for driver wrappers
EInkDisplay& display = einkDisplay;
MappedInputManager& mappedInput = mappedInputManager;

// Core system
namespace snapix {
Core core;
}

static void serviceInputDuringDisplayWait() {
  inputManager.update();
  snapix::core.input.poll();
}

// State instances (pre-allocated, no heap per transition)
static snapix::StartupState startupState;
static snapix::HomeState homeState(renderer);
static snapix::FileListState fileListState(renderer);
static snapix::ReaderState readerState(renderer);
static snapix::SettingsState settingsState(renderer);
static snapix::NetworkState networkState(renderer);
static snapix::CalibreSyncState calibreSyncState(renderer);
static snapix::AppLauncherState appLauncherState(renderer);
static snapix::SleepState sleepState(renderer);
static snapix::ErrorState errorState(renderer);
static snapix::StateMachine stateMachine;

RTC_DATA_ATTR uint16_t rtcPowerButtonDurationMs = 400;

// Always-needed fonts (UI, status bar)
EpdFont smallFont(&small14);
EpdFontFamily smallFontFamily(&smallFont);

EpdFont ui12Font(&ui_12);
EpdFont uiBold12Font(&ui_bold_12);
EpdFontFamily uiFontFamily(&ui12Font, &uiBold12Font);

// Embedded JetBrains Mono — single style each, bold/italic via fakeBold
// (TextBlock::render multi-pass).  Lazy-init via static locals so unused
// sizes do not allocate EpdFont objects.
static EpdFontFamily& jetbrainsMono4Family() {
  static EpdFont r(&jetbrains_mono_4_2b);
  static EpdFontFamily f(&r);
  return f;
}
static EpdFontFamily& jetbrainsMono5Family() {
  static EpdFont r(&jetbrains_mono_5_2b);
  static EpdFontFamily f(&r);
  return f;
}
static EpdFontFamily& jetbrainsMono10Family() {
  static EpdFont r(&jetbrains_mono_10_2b);
  static EpdFontFamily f(&r);
  return f;
}
static EpdFontFamily& jetbrainsMono11Family() {
  static EpdFont r(&jetbrains_mono_11_2b);
  static EpdFontFamily f(&r);
  return f;
}
static EpdFontFamily& jetbrainsMono12Family() {
  static EpdFont r(&jetbrains_mono_12_2b);
  static EpdFontFamily f(&r);
  return f;
}
static EpdFontFamily& jetbrainsMono13Family() {
  static EpdFont r(&jetbrains_mono_13_2b);
  static EpdFontFamily f(&r);
  return f;
}


static EpdFontFamily& ibmPlexMono4Family() {
  static EpdFont r(&ibm_plex_mono_4_2b);
  static EpdFontFamily f(&r);
  return f;
}
static EpdFontFamily& ibmPlexMono5Family() {
  static EpdFont r(&ibm_plex_mono_5_2b);
  static EpdFontFamily f(&r);
  return f;
}
static EpdFontFamily& ibmPlexMono10Family() {
  static EpdFont r(&ibm_plex_mono_10_2b);
  static EpdFontFamily f(&r);
  return f;
}
static EpdFontFamily& ibmPlexMono11Family() {
  static EpdFont r(&ibm_plex_mono_11_2b);
  static EpdFontFamily f(&r);
  return f;
}
static EpdFontFamily& ibmPlexMono12Family() {
  static EpdFont r(&ibm_plex_mono_12_2b);
  static EpdFontFamily f(&r);
  return f;
}
static EpdFontFamily& ibmPlexMono13Family() {
  static EpdFont r(&ibm_plex_mono_13_2b);
  static EpdFontFamily f(&r);
  return f;
}

static EpdFontFamily& literata4Family() {
  static EpdFont r(&literata_4_2b);
  static EpdFontFamily f(&r);
  return f;
}
static EpdFontFamily& literata5Family() {
  static EpdFont r(&literata_5_2b);
  static EpdFontFamily f(&r);
  return f;
}
static EpdFontFamily& literata10Family() {
  static EpdFont r(&literata_10_2b);
  static EpdFontFamily f(&r);
  return f;
}
static EpdFontFamily& literata11Family() {
  static EpdFont r(&literata_11_2b);
  static EpdFontFamily f(&r);
  return f;
}
static EpdFontFamily& literata12Family() {
  static EpdFont r(&literata_12_2b);
  static EpdFontFamily f(&r);
  return f;
}
static EpdFontFamily& literata13Family() {
  static EpdFont r(&literata_13_2b);
  static EpdFontFamily f(&r);
  return f;
}
// Body-size Literata families (regular + bold + italic; bold-italic falls
// back to bold to keep within the OTA partition).  Lazy via function-local
// static so each EpdFont is only instantiated when the family is first used.
static EpdFontFamily& literata14Family() {
  static EpdFont r(&literata_14_regular_2b), b(&literata_14_bold_2b), i(&literata_14_italic_2b);
  static EpdFontFamily f(&r, &b, &i, &b);
  return f;
}
static EpdFontFamily& literata16Family() {
  static EpdFont r(&literata_16_regular_2b), b(&literata_16_bold_2b), i(&literata_16_italic_2b);
  static EpdFontFamily f(&r, &b, &i, &b);
  return f;
}
static EpdFontFamily& literata18Family() {
  static EpdFont r(&literata_18_regular_2b), b(&literata_18_bold_2b), i(&literata_18_italic_2b);
  static EpdFontFamily f(&r, &b, &i, &b);
  return f;
}

// Reader font families — lazily constructed via static locals so only the
// active size allocates EpdFont objects (~520 bytes each × 3 per size).
// In READER mode this saves ~4.5KB by not instantiating unused sizes.
static EpdFontFamily& readerFontFamilyXSmall() {
  static EpdFont r(&reader_xsmall_regular_2b), b(&reader_xsmall_bold_2b), i(&reader_xsmall_italic_2b);
  static EpdFontFamily f(&r, &b, &i, &b);
  return f;
}
static EpdFontFamily& readerFontFamilySmall() {
  static EpdFont r(&reader_2b), b(&reader_bold_2b), i(&reader_italic_2b);
  static EpdFontFamily f(&r, &b, &i, &b);
  return f;
}
static EpdFontFamily& readerFontFamilyMedium() {
  static EpdFont r(&reader_medium_2b), b(&reader_medium_bold_2b), i(&reader_medium_italic_2b);
  static EpdFontFamily f(&r, &b, &i, &b);
  return f;
}
static EpdFontFamily& readerFontFamilyXLarge() {
  // XLarge ships regular only (Lexend Deca 20pt). Bold and italic re-use
  // the regular bitmap — emphasis becomes invisible at XLarge but the
  // typeface is consistent across sizes for the body text.
  static EpdFont r(&reader_xlarge_2b);
  static EpdFontFamily f(&r, &r, &r);
  return f;
}
static EpdFontFamily& readerFontFamilyLarge() {
  static EpdFont r(&reader_large_2b), b(&reader_large_bold_2b), i(&reader_large_italic_2b);
  static EpdFontFamily f(&r, &b, &i, &b);
  return f;
}

bool isUsbConnected() { return digitalRead(UART0_RXD) == HIGH; }

struct WakeupInfo {
  esp_reset_reason_t resetReason;
  bool isPowerButton;
};

static bool wokeFromPowerButtonSleep = false;

WakeupInfo getWakeupInfo() {
  const bool usbConnected = isUsbConnected();
  const auto wakeupCause = esp_sleep_get_wakeup_cause();
  const auto resetReason = esp_reset_reason();

  // Without USB: power button triggers a full power-on reset (not GPIO wakeup)
  // With USB: power button wakes from deep sleep via GPIO
  const bool isPowerButton =
      (!usbConnected && wakeupCause == ESP_SLEEP_WAKEUP_UNDEFINED && resetReason == ESP_RST_POWERON) ||
      (usbConnected && wakeupCause == ESP_SLEEP_WAKEUP_GPIO && resetReason == ESP_RST_DEEPSLEEP);

  return {resetReason, isPowerButton};
}

// Verify long press on wake-up from deep sleep
void verifyWakeupLongPress(esp_reset_reason_t resetReason) {
  if (resetReason == ESP_RST_SW) {
    LOG_DBG(TAG, "Skipping wakeup verification (software restart)");
    return;
  }

  // Fast path for short press mode - skip verification entirely.
  // Uses settings directly (not RTC variable) so it works even after a full power cycle
  // where RTC memory is lost. Needed because inputManager.isPressed() may take up to
  // ~500ms to return the correct state after wake-up.
  if (snapix::core.settings.shortPwrBtn == snapix::Settings::PowerSleep) {
    LOG_DBG(TAG, "Skipping wakeup verification (short press mode)");
    return;
  }

  // Give the user up to 1000ms to start holding the power button, and must hold for the configured duration
  const auto start = millis();
  bool abort = false;
  const uint16_t requiredPressDuration = snapix::core.settings.getPowerButtonDuration();

  inputManager.update();
  // Verify the user has actually pressed
  while (!inputManager.isPressed(InputManager::BTN_POWER) && millis() - start < 1000) {
    delay(10);  // only wait 10ms each iteration to not delay too much in case of short configured duration.
    inputManager.update();
  }

  if (inputManager.isPressed(InputManager::BTN_POWER)) {
    do {
      delay(10);
      inputManager.update();
    } while (inputManager.isPressed(InputManager::BTN_POWER) && inputManager.getHeldTime() < requiredPressDuration);
    abort = inputManager.getHeldTime() < requiredPressDuration;
  } else {
    abort = true;
  }

  if (abort) {
    // Button released too early. Returning to sleep.
    // IMPORTANT: Re-arm the wakeup trigger before sleeping again
    esp_deep_sleep_enable_gpio_wakeup(1ULL << InputManager::POWER_BUTTON_PIN, ESP_GPIO_WAKEUP_GPIO_LOW);
    disableGpioPullsForSleep();
    esp_deep_sleep_start();
  }
}

bool verifyManagedSleepWakeLongPress() {
  // Always require a deliberate long press to wake from managed sleep,
  // regardless of the short power-button action configured for runtime use.
  const uint16_t requiredPressDuration =
      snapix::core.settings.getPowerButtonDuration() < 400 ? 400 : snapix::core.settings.getPowerButtonDuration();
  const auto start = millis();

  inputManager.update();
  while (!inputManager.isPressed(InputManager::BTN_POWER) && millis() - start < 1000) {
    delay(10);
    inputManager.update();
  }

  if (!inputManager.isPressed(InputManager::BTN_POWER)) {
    return false;
  }

  do {
    delay(10);
    inputManager.update();
  } while (inputManager.isPressed(InputManager::BTN_POWER) && inputManager.getHeldTime() < requiredPressDuration);

  return inputManager.getHeldTime() >= requiredPressDuration;
}

bool waitForPowerRelease(const unsigned long timeoutMs = 0) {
  const unsigned long startedAt = millis();
  inputManager.update();
  while (inputManager.isPressed(InputManager::BTN_POWER)) {
    if (timeoutMs > 0 && millis() - startedAt >= timeoutMs) {
      LOG_INF(TAG, "Timed out waiting for power button release");
      return false;
    }
    delay(50);
    inputManager.update();
  }
  return true;
}

// Register only the reader font for the active size (saves ~4.5KB in READER mode)
void setupReaderFontForSize(snapix::Settings::FontSize fontSize) {
  switch (fontSize) {
    case snapix::Settings::FontXSmall:
      renderer.insertFont(READER_FONT_ID_XSMALL, readerFontFamilyXSmall());
      break;
    case snapix::Settings::FontMedium:
      renderer.insertFont(READER_FONT_ID_MEDIUM, readerFontFamilyMedium());
      break;
    case snapix::Settings::FontLarge:
      renderer.insertFont(READER_FONT_ID_LARGE, readerFontFamilyLarge());
      break;
    case snapix::Settings::FontXLarge:
      renderer.insertFont(READER_FONT_ID_XLARGE, readerFontFamilyXLarge());
      break;
    default:  // FontSmall
      renderer.insertFont(READER_FONT_ID, readerFontFamilySmall());
      break;
  }
}

void setupDisplayAndFonts(bool allReaderSizes = true, bool preservePanelState = false) {
  if (preservePanelState) {
    einkDisplay.beginPreservingPanelState();
  } else {
    einkDisplay.begin();
  }
  renderer.begin();
  LOG_INF(TAG, "Display initialized");
  if (allReaderSizes) {
    renderer.insertFont(READER_FONT_ID_XSMALL, readerFontFamilyXSmall());
    renderer.insertFont(READER_FONT_ID, readerFontFamilySmall());
    renderer.insertFont(READER_FONT_ID_MEDIUM, readerFontFamilyMedium());
    renderer.insertFont(READER_FONT_ID_LARGE, readerFontFamilyLarge());
    renderer.insertFont(READER_FONT_ID_XLARGE, readerFontFamilyXLarge());
  } else {
    setupReaderFontForSize(static_cast<snapix::Settings::FontSize>(snapix::core.settings.fontSize));
  }
  renderer.insertFont(UI_FONT_ID, uiFontFamily);
  renderer.insertFont(SMALL_FONT_ID, smallFontFamily);
  renderer.excludeExternalFont(UI_FONT_ID);
  renderer.excludeExternalFont(SMALL_FONT_ID);
  // Register embedded JetBrains Mono variants — exclude from external override
  // path so the SD copy (if any) does not displace the in-flash version.
  renderer.insertFont(JETBRAINS_MONO_4_FONT_ID, jetbrainsMono4Family());
  renderer.insertFont(JETBRAINS_MONO_5_FONT_ID, jetbrainsMono5Family());
  renderer.insertFont(JETBRAINS_MONO_10_FONT_ID, jetbrainsMono10Family());
  renderer.insertFont(JETBRAINS_MONO_11_FONT_ID, jetbrainsMono11Family());
  renderer.insertFont(JETBRAINS_MONO_12_FONT_ID, jetbrainsMono12Family());
  renderer.insertFont(JETBRAINS_MONO_13_FONT_ID, jetbrainsMono13Family());
  renderer.excludeExternalFont(JETBRAINS_MONO_4_FONT_ID);
  renderer.excludeExternalFont(JETBRAINS_MONO_5_FONT_ID);
  renderer.excludeExternalFont(JETBRAINS_MONO_10_FONT_ID);
  renderer.excludeExternalFont(JETBRAINS_MONO_11_FONT_ID);
  renderer.excludeExternalFont(JETBRAINS_MONO_12_FONT_ID);
  renderer.excludeExternalFont(JETBRAINS_MONO_13_FONT_ID);
  // PT Mono / IBM Plex Mono / Literata — same registration pattern as
  // JetBrains Mono.  Each is selectable via its own builtin theme.
  renderer.insertFont(IBM_PLEX_MONO_4_FONT_ID, ibmPlexMono4Family());
  renderer.insertFont(IBM_PLEX_MONO_5_FONT_ID, ibmPlexMono5Family());
  renderer.insertFont(IBM_PLEX_MONO_10_FONT_ID, ibmPlexMono10Family());
  renderer.insertFont(IBM_PLEX_MONO_11_FONT_ID, ibmPlexMono11Family());
  renderer.insertFont(IBM_PLEX_MONO_12_FONT_ID, ibmPlexMono12Family());
  renderer.insertFont(IBM_PLEX_MONO_13_FONT_ID, ibmPlexMono13Family());
  renderer.excludeExternalFont(IBM_PLEX_MONO_4_FONT_ID);
  renderer.excludeExternalFont(IBM_PLEX_MONO_5_FONT_ID);
  renderer.excludeExternalFont(IBM_PLEX_MONO_10_FONT_ID);
  renderer.excludeExternalFont(IBM_PLEX_MONO_11_FONT_ID);
  renderer.excludeExternalFont(IBM_PLEX_MONO_12_FONT_ID);
  renderer.excludeExternalFont(IBM_PLEX_MONO_13_FONT_ID);
  renderer.insertFont(LITERATA_4_FONT_ID, literata4Family());
  renderer.insertFont(LITERATA_5_FONT_ID, literata5Family());
  renderer.insertFont(LITERATA_10_FONT_ID, literata10Family());
  renderer.insertFont(LITERATA_11_FONT_ID, literata11Family());
  renderer.insertFont(LITERATA_12_FONT_ID, literata12Family());
  renderer.insertFont(LITERATA_13_FONT_ID, literata13Family());
  renderer.insertFont(LITERATA_14_FONT_ID, literata14Family());
  renderer.insertFont(LITERATA_16_FONT_ID, literata16Family());
  renderer.insertFont(LITERATA_18_FONT_ID, literata18Family());
  renderer.excludeExternalFont(LITERATA_4_FONT_ID);
  renderer.excludeExternalFont(LITERATA_5_FONT_ID);
  renderer.excludeExternalFont(LITERATA_10_FONT_ID);
  renderer.excludeExternalFont(LITERATA_11_FONT_ID);
  renderer.excludeExternalFont(LITERATA_12_FONT_ID);
  renderer.excludeExternalFont(LITERATA_14_FONT_ID);
  renderer.excludeExternalFont(LITERATA_16_FONT_ID);
  renderer.excludeExternalFont(LITERATA_18_FONT_ID);
  renderer.excludeExternalFont(LITERATA_13_FONT_ID);
  LOG_INF(TAG, "Fonts setup");
}

void prepareTransitionFastStartBaseline() {
  const char* message = snapix::getTransitionNotificationMessage();
  if (!message || message[0] == '\0') {
    return;
  }

  snapix::prepareTransitionNotificationFrame(message);
#ifndef EINK_DISPLAY_SINGLE_BUFFER_MODE
  einkDisplay.syncCurrentFrameAsPrevious();
#endif
  LOG_INF(TAG, "Prepared transition baseline for fast post-reboot refresh");
}

void prepareLightSleepWakeBaseline() {
  const auto pageWidth = renderer.getScreenWidth();
  const auto pageHeight = renderer.getScreenHeight();

  renderer.clearScreen(0xFF);
  renderer.drawImage(SnapixLogo, (pageWidth + 128) / 2, (pageHeight - 128) / 2, 128, 128);
  renderer.drawCenteredText(THEME.uiFontId, pageHeight / 2 + 70, "Snapix", true, BOLD);
  renderer.drawCenteredText(THEME.smallFontId, pageHeight / 2 + 110, "SLEEPING", true);
#ifndef EINK_DISPLAY_SINGLE_BUFFER_MODE
  einkDisplay.syncCurrentFrameAsPrevious();
#endif
  einkDisplay.armFastRefreshFromPowerOffOnce();
  LOG_INF(TAG, "Prepared light sleep baseline for fast wake refresh");
}

void applyThemeFonts() {
  Theme& theme = THEME_MANAGER.mutableCurrent();

  // UI font is always the builtin — no theme exposes external UI fonts today.
  theme.uiFontId = UI_FONT_ID;

  // For status / reader fonts: honour the theme's *FontId values that were
  // baked in by the theme itself (e.g. the embedded "JetBrains Mono" theme
  // assigns JETBRAINS_MONO_*_FONT_ID directly).  Only override when the
  // theme requests an external (SD) font via *FontFamily — and only fall
  // back to the global builtin if that external font fails to load.

  if (theme.statusFontFamily[0] != '\0') {
    int customStatusFontId = FONT_MANAGER.getStatusFontId(theme.statusFontFamily, SMALL_FONT_ID);
    if (customStatusFontId != SMALL_FONT_ID) {
      theme.statusFontId = customStatusFontId;
      LOG_INF(TAG, "Status font: %s (ID: %d)", theme.statusFontFamily, customStatusFontId);
    } else {
      // External font failed — fall back to the theme's pre-set ID if it was
      // not already SMALL_FONT_ID; otherwise stick with SMALL_FONT_ID.
      if (theme.statusFontId == 0) theme.statusFontId = SMALL_FONT_ID;
      LOG_ERR(TAG, "Status font unavailable, falling back: %s (theme ID %d)", theme.statusFontFamily,
              theme.statusFontId);
    }
  } else {
    // No external requested — keep theme.statusFontId as the theme set it.
    if (theme.statusFontId == 0) theme.statusFontId = SMALL_FONT_ID;
    FONT_MANAGER.getStatusFontId(nullptr, theme.statusFontId);
  }

  // Only load the reader font that matches current font size setting
  // This saves ~500KB+ of RAM by not loading all three sizes
  const char* fontFamilyName = nullptr;
  int* targetFontId = nullptr;
  int globalBuiltinFontId = 0;

  switch (snapix::core.settings.fontSize) {
    case snapix::Settings::FontXSmall:
      fontFamilyName = theme.readerFontFamilyXSmall;
      targetFontId = &theme.readerFontIdXSmall;
      globalBuiltinFontId = READER_FONT_ID_XSMALL;
      break;
    case snapix::Settings::FontMedium:
      fontFamilyName = theme.readerFontFamilyMedium;
      targetFontId = &theme.readerFontIdMedium;
      globalBuiltinFontId = READER_FONT_ID_MEDIUM;
      break;
    case snapix::Settings::FontLarge:
      fontFamilyName = theme.readerFontFamilyLarge;
      targetFontId = &theme.readerFontIdLarge;
      globalBuiltinFontId = READER_FONT_ID_LARGE;
      break;
    case snapix::Settings::FontXLarge:
      fontFamilyName = theme.readerFontFamilyXLarge;
      targetFontId = &theme.readerFontIdXLarge;
      globalBuiltinFontId = READER_FONT_ID_XLARGE;
      break;
    default:  // FontSmall
      fontFamilyName = theme.readerFontFamilySmall;
      targetFontId = &theme.readerFontId;
      globalBuiltinFontId = READER_FONT_ID;
      break;
  }

  // The theme's preferred ID for this slot.  May be a global builtin like
  // READER_FONT_ID_MEDIUM, or an embedded family ID like JETBRAINS_MONO_12.
  const int themePreferredId = (*targetFontId != 0) ? *targetFontId : globalBuiltinFontId;

  if (fontFamilyName && fontFamilyName[0] != '\0') {
    int customFontId = FONT_MANAGER.getReaderFontId(fontFamilyName, themePreferredId);
    *targetFontId = customFontId;
    if (customFontId != themePreferredId) {
      LOG_INF(TAG, "Reader font: %s (ID: %d)", fontFamilyName, customFontId);
    } else {
      LOG_ERR(TAG, "Reader font unavailable, falling back to theme's builtin (ID %d): %s",
              themePreferredId, fontFamilyName);
    }
  } else {
    // No external requested — preserve theme's pre-set ID.
    *targetFontId = themePreferredId;
  }
}

void showErrorScreen(const char* message) {
  renderer.clearScreen(false);
  renderer.drawCenteredText(UI_FONT_ID, 100, message, true, BOLD);
  renderer.displayBuffer();
}

// Track current boot mode for loop behavior
static snapix::BootMode currentBootMode = snapix::BootMode::UI;

// True if the SD card initialised successfully during earlyInit(). When false,
// boot continues with embedded fonts only and SD-dependent paths must skip.
static bool gSdAvailable = false;

// Early initialization - common to both boot modes
// Returns false if critical initialization failed
bool earlyInit() {
#if SNAPIX_SERIAL_LOG_ENABLED
  // Only start serial if USB connected
  pinMode(UART0_RXD, INPUT);
  if (isUsbConnected()) {
    // Grow CDC RX ring so LittleFS sector erases (~30-50 ms) during a
    // harness `write` don't drop bytes from the host's chunked stream.
    // `Serial` is macro'd to a Print wrapper; the real HWCDC is `logSerial`.
    logSerial.setRxBufferSize(8192);
    Serial.begin(115200);
    delay(SERIAL_INIT_DELAY_MS);  // Allow USB CDC to initialize
    unsigned long start = millis();
    while (!Serial && (millis() - start) < SERIAL_READY_TIMEOUT_MS) {
      delay(SERIAL_INIT_DELAY_MS);
    }
  }
#endif

#ifdef XTENIA_DEV_HARNESS
  xtenia::harness().begin(&logSerial);
  xtenia::harness().setFbDumpCallback([](void* user) {
    auto* d = static_cast<EInkDisplay*>(user);
    xtenia::harness().emitFrame(d->getFrameBuffer(), EInkDisplay::BUFFER_SIZE,
                                EInkDisplay::DISPLAY_WIDTH, EInkDisplay::DISPLAY_HEIGHT, 0);
  }, &einkDisplay);
  // File I/O callbacks over USB-CDC. Bare path → SD (existing behavior);
  // `lfs:<path>` → internal flash. Lets the host push/pull files even with
  // no SD present (survival-library scenario).
  xtenia::harness().setFileReadCallback(
      [](const char* path, Stream* tx, void* /*user*/) -> bool {
        auto f = FsMan.openForRead("HARN", path);
        if (!f) { tx->printf("L: read_diag open-failed path=%s\n", path); return false; }
        const uint32_t fsize = f->size();
        tx->printf("R_FILE: path=%s size=%lu\n", path, (unsigned long)fsize);
        constexpr size_t kChunk = 256;
        uint8_t buf[kChunk];
        uint32_t sent = 0;
        while (sent < fsize) {
          int n = f->read(buf, kChunk);
          if (n <= 0) { tx->print("\n"); return false; }
          tx->write(buf, n);
          sent += n;
        }
        tx->print("\n");
        return true;
      });
  xtenia::harness().setFileListCallback(
      [](const char* path, Stream* tx, void* /*user*/) -> bool {
        if (strncmp(path, "lfs:", 4) == 0) {
          const auto t = snapix::fsx::lfsTargetFor(path);
          const char* lp = t.path;
          fs::File dir = t.fs.open(lp);
          if (!dir || !dir.isDirectory()) {
            tx->printf("L: ls_diag lfs-not-a-dir path=%s\n", lp);
            return false;
          }
          fs::File entry = dir.openNextFile();
          while (entry) {
            uint32_t sz = entry.isDirectory() ? 0 : (uint32_t)entry.size();
            tx->printf("L: ls_entry name=%s size=%lu type=%s\n",
                       entry.name(), (unsigned long)sz,
                       entry.isDirectory() ? "dir" : "file");
            entry = dir.openNextFile();
          }
          return true;
        }
        FsFile dir = SdMan.open(path);
        if (!dir || !dir.isDirectory()) {
          tx->printf("L: ls_diag not-a-dir path=%s\n", path);
          return false;
        }
        FsFile entry;
        while (entry.openNext(&dir, O_RDONLY)) {
          char name[64];
          entry.getName(name, sizeof(name));
          uint32_t sz = entry.isDirectory() ? 0 : (uint32_t)entry.size();
          tx->printf("L: ls_entry name=%s size=%lu type=%s\n",
                     name, (unsigned long)sz,
                     entry.isDirectory() ? "dir" : "file");
          entry.close();
        }
        dir.close();
        return true;
      });
  xtenia::harness().setFileWriteCallback(
      [](const char* path, uint32_t fsize, Stream* tx, void* /*user*/) -> bool {
        tx->setTimeout(5000);
        auto f = FsMan.openForWrite("HARN", path);
        if (!f) { tx->printf("L: write_diag open-failed path=%s\n", path); return false; }
        constexpr size_t kChunk = 256;
        uint8_t buf[kChunk];
        uint32_t got = 0;
        while (got < fsize) {
          size_t need = (fsize - got > kChunk) ? kChunk : (size_t)(fsize - got);
          size_t n = tx->readBytes(buf, need);
          if (n != need) {
            tx->printf("L: write_diag short-read got=%u/%u total=%lu/%lu\n",
                       (unsigned)n, (unsigned)need,
                       (unsigned long)(got + n), (unsigned long)fsize);
            return false;
          }
          size_t w = f->write(buf, n);
          if (w != n) {
            tx->printf("L: write_diag short-write w=%u/%u\n", (unsigned)w, (unsigned)n);
            return false;
          }
          got += n;
        }
        return true;
      });
  xtenia::harness().setFileStatCallback(
      [](const char* path, Stream* tx, void* /*user*/) -> bool {
        // "lfs" / "lfs:" / bare "/cache*" → internal flash. Internal flash is
        // two independent volumes now, so report both — the whole point of the
        // split is that their free space is not fungible. Anything routed to SD
        // isn't reported here yet (SdMan has no cheap free-bytes accessor
        // without walking the FAT).
        if (strncmp(path, "lfs", 3) == 0 || snapix::fsx::isLittleFsPath(path)) {
          const auto report = [tx](const char* name, fs::LittleFSFS& fs) {
            const uint64_t total = fs.totalBytes();
            const uint64_t used = fs.usedBytes();
            const uint64_t free = total > used ? total - used : 0;
            tx->printf("L: df fs=%s total=%lu used=%lu free=%lu\n", name,
                       (unsigned long)total, (unsigned long)used, (unsigned long)free);
          };
          report("books", snapix::fsx::BooksFS);
          report("cache", LittleFS);
          return true;
        }
        tx->printf("L: df_diag unsupported-fs path=%s\n", path);
        return false;
      });
  xtenia::harness().setFileRemoveCallback(
      [](const char* path, Stream* tx, void* /*user*/) -> bool {
        // Recursive removal for directories, plain remove for files.
        // Router follows FsMan conventions (lfs:/, /cache, else SD).
        if (!path || !*path) { tx->printf("L: rm_diag empty-path\n"); return false; }
        const bool lfs = snapix::fsx::isLittleFsPath(path);
        // Volume-aware: books paths resolve to the books partition, everything
        // else to the reader cache volume.
        const auto tgt = snapix::fsx::lfsTargetFor(path);
        fs::LittleFSFS& vol = tgt.fs;
        const char* lp = lfs ? tgt.path : path;
        if (lfs) {
          if (!vol.exists(lp)) { tx->printf("L: rm_diag not-found path=%s\n", lp); return false; }
          fs::File probe = vol.open(lp);
          if (!probe) { tx->printf("L: rm_diag open-failed path=%s\n", lp); return false; }
          const bool is_dir = probe.isDirectory();
          probe.close();
          if (is_dir) {
            // Local recursive-remove — LittleFS.rmdir is non-recursive.
            // Depth-first: for each entry recursively remove, then rmdir.
            // Iterative-friendly via a std::function lambda.
            std::function<bool(const char*)> rmTree = [&](const char* p) -> bool {
              fs::File dir = vol.open(p);
              if (!dir || !dir.isDirectory()) { dir.close(); return vol.remove(p); }
              fs::File e = dir.openNextFile();
              while (e) {
                char child[256];
                snprintf(child, sizeof(child), "%s/%s", p, e.name());
                bool is_child_dir = e.isDirectory();
                e.close();
                if (!rmTree(child)) { dir.close(); return false; }
                e = dir.openNextFile();
              }
              dir.close();
              return vol.rmdir(p);
            };
            bool ok = rmTree(lp);
            tx->printf("L: rm path=%s type=dir ok=%d\n", lp, ok ? 1 : 0);
            return ok;
          }
          bool ok = vol.remove(lp);
          tx->printf("L: rm path=%s type=file ok=%d\n", lp, ok ? 1 : 0);
          return ok;
        }
        // SD: only file remove for now (recursive-SD not required yet).
        if (!SdMan.exists(path)) { tx->printf("L: rm_diag not-found path=%s\n", path); return false; }
        bool ok = SdMan.remove(path);
        tx->printf("L: rm path=%s type=file ok=%d\n", path, ok ? 1 : 0);
        return ok;
      });
  xtenia::harness().setJbig2ProbeCallback(
      [](const char* path, Stream* tx, void* /*user*/) -> bool {
        // Decode a JBIG2 file end-to-end and report dimensions + timing.
        // "Verifiable reward test" for the decoder — no epub / reader
        // scaffolding needed. Discards the BMP output to a byte-count sink.
        struct CountSink : public Print {
          size_t total = 0;
          size_t write(uint8_t) override { total++; return 1; }
          size_t write(const uint8_t* b, size_t n) override { (void)b; total += n; return n; }
        } sink;
        auto f = FsMan.openForRead("HARN", path);
        if (!f) { tx->printf("L: jbig2_diag open-failed path=%s\n", path); return false; }
        const uint32_t src_bytes = f->size();
        const uint32_t heap_before = ESP.getFreeHeap();
        const uint32_t largest_before = ESP.getMaxAllocHeap();
        const uint32_t t0 = millis();
        const bool ok = Jbig2ToBmpConverter::jbig2FileToBmpStream(*f, sink);
        const uint32_t t1 = millis();
        const uint32_t heap_after = ESP.getFreeHeap();
        const uint32_t largest_after = ESP.getMaxAllocHeap();
        tx->printf("L: jbig2 src_bytes=%lu bmp_bytes=%lu ms=%lu "
                   "heap_before=%lu heap_after=%lu heap_delta=%ld largest_before=%lu largest_after=%lu ok=%d\n",
                   (unsigned long)src_bytes, (unsigned long)sink.total, (unsigned long)(t1 - t0),
                   (unsigned long)heap_before, (unsigned long)heap_after,
                   (long)heap_before - (long)heap_after,
                   (unsigned long)largest_before, (unsigned long)largest_after, ok ? 1 : 0);
        return ok;
      });
#endif

  inputManager.begin();

  // Initialize SPI and SD card before wakeup verification so settings are available
  SPI.begin(EPD_SCLK, SD_SPI_MISO, EPD_MOSI, EPD_CS);
  gSdAvailable = SdMan.begin();
  if (!gSdAvailable) {
    // Continue boot with embedded fonts so the user lands on a usable UI
    // with a visible error rather than a black screen. SD-dependent paths
    // (settings load, themed font streaming, book lists) must check
    // gSdAvailable and fall back.
    LOG_ERR(TAG, "SD card initialization failed; continuing with embedded fonts only");
  }

  // Load settings before wakeup verification - without this, a full power cycle
  // (no USB) resets RTC memory and the short power button setting is ignored.
  // loadFromFile() is a no-op (returns false) when SD is absent; defaults remain.
  if (gSdAvailable) {
    snapix::core.settings.loadFromFile();
  }
  rtcPowerButtonDurationMs = snapix::core.settings.getPowerButtonDuration();

  const auto wakeup = getWakeupInfo();
  snapix::crashdebug::logBootInfo(wakeup.resetReason);
  const bool pendingSleepWake = snapix::core.settings.pendingSleepWake != 0;
  const bool resumedFromManagedSleep = pendingSleepWake && wakeup.isPowerButton;

  wokeFromPowerButtonSleep = false;
  snapix::core.wokeFromSleep = false;

  if (resumedFromManagedSleep) {
    if (!verifyManagedSleepWakeLongPress()) {
      LOG_INF(TAG, "Wake press too short, returning to sleep");
      esp_deep_sleep_enable_gpio_wakeup(1ULL << InputManager::POWER_BUTTON_PIN, ESP_GPIO_WAKEUP_GPIO_LOW);
      disableGpioPullsForSleep();
      esp_deep_sleep_start();
    }

    snapix::core.settings.pendingSleepWake = 0;
    if (!snapix::core.settings.saveToFile()) {
      LOG_ERR(TAG, "Failed clearing pending sleep wake flag");
    }

    wokeFromPowerButtonSleep = true;
    snapix::core.wokeFromSleep = true;
  } else {
    if (pendingSleepWake) {
      snapix::core.settings.pendingSleepWake = 0;
      if (!snapix::core.settings.saveToFile()) {
        LOG_ERR(TAG, "Failed clearing stale pending sleep wake flag");
      }
    }
  }

  if (wakeup.isPowerButton && !resumedFromManagedSleep) {
    verifyWakeupLongPress(wakeup.resetReason);
  }

  LOG_INF(TAG, "Starting Snapix version " SNAPIX_VERSION);

  // Set the default ADC attenuation before the first battery/button read.
  // Pin-specific attenuation requires the pin to be registered by analogRead()
  // first on Arduino-ESP32 3.x, otherwise it logs "Pin is not configured".
  analogSetAttenuation(ADC_11db);

  // Initialize internal flash filesystem for font storage
  if (!LittleFS.begin(false)) {
    LOG_ERR(TAG, "LittleFS mount failed, attempting format");
    if (!LittleFS.format() || !LittleFS.begin(false)) {
      LOG_ERR(TAG, "LittleFS recovery failed");
      showErrorScreen("Internal storage error");
      return false;
    }
    LOG_INF(TAG, "LittleFS formatted and mounted");
  } else {
    LOG_INF(TAG, "LittleFS mounted");
  }

  // Books volume — a separate partition so a full shelf can never starve the
  // reader's (unbounded) page/image cache, nor the cache block book uploads.
  // Non-fatal: a books mount failure costs flash-resident books, but SD and
  // the cache still work, so the device stays usable.
  if (!snapix::fsx::BooksFS.begin(false, "/books", 10, "books")) {
    LOG_ERR(TAG, "books mount failed, attempting format");
    if (!snapix::fsx::BooksFS.format() ||
        !snapix::fsx::BooksFS.begin(false, "/books", 10, "books")) {
      LOG_ERR(TAG, "books volume unavailable — flash books disabled this boot");
    } else {
      LOG_INF(TAG, "books volume formatted and mounted (%u KB free)",
              (unsigned)((snapix::fsx::BooksFS.totalBytes() - snapix::fsx::BooksFS.usedBytes()) / 1024));
    }
  } else {
    LOG_INF(TAG, "books volume mounted (%u/%u KB used)",
            (unsigned)(snapix::fsx::BooksFS.usedBytes() / 1024),
            (unsigned)(snapix::fsx::BooksFS.totalBytes() / 1024));
  }

  // Clock comes up after the filesystem: a cold boot restores its state from
  // flash, and a deep-sleep wake needs the drift correction applied before
  // anything timestamps a file.
  SNAPIX_CLOCK.begin();

  // v2.0.66: removed `JpegToBmpConverter::warmup()` call here.
  //
  // Warmup was added in v2.0.63 to "stabilize fragmentation" by pinning
  // JPEGDEC (~25 KB) + decode arena (32 KB) at one end of the heap during
  // setup().  Idea was that big blocks at a stable address would let the
  // remaining heap stay contiguous for transient allocations.
  //
  // In practice it was net-negative: 57 KB permanently pinned starved
  // the steady-state working budget (parser, glyph cache, resident
  // pages, render scratch).  ESP32-C3 has ~145 KB usable heap after
  // Arduino+FreeRTOS init; display framebuffer (48 KB) + fonts +
  // resident pages take another 70-80 KB; warmup left ~17 KB instead
  // of the ~75 KB available with lazy alloc.  Cold-rebuild parsing
  // started failing because its 25-50 KB working set didn't fit, so
  // BG cache constantly skipped → more Loading screens, not fewer.
  //
  // Lazy alloc (the v2.0.62 behaviour) is fine: JPEGDEC is allocated
  // on first decode, arena sized to max(scratch, BMP) on first decode
  // (v2.0.59 logic).  The arena's stable address is naturally enforced
  // because nothing else allocates 25-30 KB blocks transiently.
  //
  // The warmup() function is kept in JpegToBmpConverter for now (no
  // call site) — useful if we ever need to pre-warm in a different
  // architectural context.  Marked unused but not deleted.
  // JpegToBmpConverter::warmup();  // intentionally not called

  // No JBIG2 warmup — the arena approach was removed (see the trace).
  // The 64 KB stats-table alloc fails intermittently under reader heap
  // pressure; pending fix is a jbig2enc-side template-3 patch (1 KB
  // stats instead of 64 KB), tracked in .traces/trace-jbig2-firmware-*.

  return true;
}

// Initialize UI mode - full state registration, all resources
void initUIMode() {
  LOG_INF(TAG, "Initializing UI mode");
  LOG_DBG(TAG, "[UI mode] Free heap: %lu, Max block: %lu", ESP.getFreeHeap(), ESP.getMaxAllocHeap());
  const auto& preInitTransition = snapix::getTransition();
  const bool preservePanelState = !snapix::core.settings.transitionFullRefresh && snapix::hasTransitionNotification();

  // Initialize theme and font managers (full)
  FONT_MANAGER.init(renderer);
  THEME_MANAGER.loadTheme(snapix::core.settings.themeName);
  THEME_MANAGER.createDefaultThemeFiles();
  LOG_INF(TAG, "Theme loaded: %s", THEME_MANAGER.currentThemeName());

  setupDisplayAndFonts(true, preservePanelState);
  applyThemeFonts();
  if (preservePanelState) {
    prepareTransitionFastStartBaseline();
  } else if (wokeFromPowerButtonSleep && snapix::core.settings.sleepScreen == snapix::Settings::SleepLight) {
    prepareLightSleepWakeBaseline();
  }

  // Show boot splash only on cold boot (not mode transition)
  if (!preInitTransition.isValid() && !wokeFromPowerButtonSleep) {
    ui::BootView bootView;
    bootView.setLogo(SnapixLogo, 128, 128);
    bootView.setVersion(SNAPIX_VERSION);
    bootView.setStatus(gSdAvailable ? "BOOTING" : "NO SD CARD");
    ui::render(renderer, THEME, bootView);
  }

  // Register ALL states for UI mode
  stateMachine.registerState(&startupState);
  stateMachine.registerState(&homeState);
  stateMachine.registerState(&fileListState);
  stateMachine.registerState(&readerState);
  stateMachine.registerState(&settingsState);
  stateMachine.registerState(&networkState);
  stateMachine.registerState(&calibreSyncState);
  stateMachine.registerState(&appLauncherState);
  stateMachine.registerState(&sleepState);
  stateMachine.registerState(&errorState);

  // Initialize core
  auto result = snapix::core.init();
  if (!result.ok()) {
    LOG_ERR(TAG, "Init failed: %s", snapix::errorToString(result.err));
    showErrorScreen("Core init failed");
    return;
  }

  LOG_INF(TAG, "State machine starting (UI mode)");
  mappedInputManager.setSettings(&snapix::core.settings);
  ui::setFrontButtonLayout(snapix::core.settings.frontButtonLayout);
  einkDisplay.setWaitHook(serviceInputDuringDisplayWait);

  // Determine initial state - check for return from reader mode
  snapix::StateId initialState = snapix::StateId::Home;
  const auto& transition = snapix::getTransition();

  if (transition.isValid() && transition.mode == snapix::BootMode::READER) {
    initialState = snapix::StateId::Reader;
    strncpy(snapix::core.buf.path, transition.bookPath, sizeof(snapix::core.buf.path) - 1);
    snapix::core.buf.path[sizeof(snapix::core.buf.path) - 1] = '\0';
    snapix::core.pendingDirectReaderTransition = true;
    snapix::core.pendingReaderReturnState =
        (transition.returnTo == snapix::ReturnTo::FILE_MANAGER) ? snapix::StateId::FileList : snapix::StateId::Home;
    LOG_INF(TAG, "Starting directly in Reader via UI mode: %s", snapix::core.buf.path);
  } else if (transition.returnTo == snapix::ReturnTo::FILE_MANAGER) {
    initialState = snapix::StateId::FileList;
    LOG_INF(TAG, "Returning to FileList from Reader");
  } else {
    LOG_INF(TAG, "Starting at Home");
  }

  stateMachine.init(snapix::core, initialState);

  // Discard button events generated during state entry (e.g. power button
  // release captured during the loading-banner display wait on wake from sleep).
  snapix::core.events.clear();

  // Force initial render
  LOG_DBG(TAG, "Forcing initial render");
  stateMachine.update(snapix::core);

  LOG_DBG(TAG, "[UI mode] After init - Free heap: %lu, Max block: %lu", ESP.getFreeHeap(), ESP.getMaxAllocHeap());
}

// Initialize Reader mode - minimal state registration, single font size
void initReaderMode() {
  LOG_INF(TAG, "Initializing READER mode");
  LOG_DBG(TAG, "[READER mode] Free heap: %lu, Max block: %lu", ESP.getFreeHeap(), ESP.getMaxAllocHeap());

  // Detect content type early to decide if we need custom fonts
  // XTC/XTCH files contain pre-rendered bitmaps and don't need fonts for page rendering
  const auto& transition = snapix::getTransition();
  snapix::ContentType contentType = snapix::detectContentType(transition.bookPath);
  bool needsCustomFonts = (contentType != snapix::ContentType::Xtc);
  const bool preservePanelState = !snapix::core.settings.transitionFullRefresh && snapix::hasTransitionNotification();

  // Initialize theme and font managers (minimal - no cache)
  FONT_MANAGER.init(renderer);
  THEME_MANAGER.loadTheme(snapix::core.settings.themeName);
  // Skip createDefaultThemeFiles() - not needed in reader mode
  LOG_INF(TAG, "Theme loaded: %s (reader mode)", THEME_MANAGER.currentThemeName());

  setupDisplayAndFonts(false, preservePanelState);  // Only active reader font size

  if (needsCustomFonts) {
    applyThemeFonts();  // Custom fonts - skip for XTC/XTCH to save ~500KB+ RAM
  } else {
    LOG_DBG(TAG, "Skipping custom fonts for XTC content");
  }
  if (preservePanelState) {
    prepareTransitionFastStartBaseline();
  } else if (wokeFromPowerButtonSleep && snapix::core.settings.sleepScreen == snapix::Settings::SleepLight) {
    prepareLightSleepWakeBaseline();
  }

  // Register ONLY states needed for Reader mode
  stateMachine.registerState(&readerState);
  stateMachine.registerState(&sleepState);
  stateMachine.registerState(&errorState);

  // Initialize core
  auto result = snapix::core.init();
  if (!result.ok()) {
    LOG_ERR(TAG, "Init failed: %s", snapix::errorToString(result.err));
    showErrorScreen("Core init failed");
    return;
  }

  LOG_INF(TAG, "State machine starting (READER mode)");
  mappedInputManager.setSettings(&snapix::core.settings);
  ui::setFrontButtonLayout(snapix::core.settings.frontButtonLayout);
  einkDisplay.setWaitHook(serviceInputDuringDisplayWait);

  if (transition.bookPath[0] != '\0') {
    // Copy path to shared buffer for ReaderState to consume
    strncpy(snapix::core.buf.path, transition.bookPath, sizeof(snapix::core.buf.path) - 1);
    snapix::core.buf.path[sizeof(snapix::core.buf.path) - 1] = '\0';
    LOG_INF(TAG, "Opening book: %s", snapix::core.buf.path);
  } else {
    // No book path - fall back to UI mode to avoid boot loop
    LOG_ERR(TAG, "No book path in transition, falling back to UI");
    initUIMode();
    return;
  }

  stateMachine.init(snapix::core, snapix::StateId::Reader);

  // Discard button events generated during state entry (e.g. power button
  // release captured during the loading-banner display wait on wake from sleep).
  snapix::core.events.clear();

  // Force initial render
  LOG_DBG(TAG, "Forcing initial render");
  stateMachine.update(snapix::core);

  LOG_DBG(TAG, "[READER mode] After init - Free heap: %lu, Max block: %lu", ESP.getFreeHeap(), ESP.getMaxAllocHeap());
}

void setup() {
  // Early initialization (common to both modes)
  if (!earlyInit()) {
    return;  // Critical failure
  }

  // Detect boot mode from RTC memory or settings
  currentBootMode = snapix::detectBootMode();

  // Without SD we cannot stream a book; force UI mode so the user lands on a
  // readable screen with the "NO SD CARD" indicator instead of black panel.
  if (!gSdAvailable) {
    currentBootMode = snapix::BootMode::UI;
  }

  if (currentBootMode == snapix::BootMode::READER && !snapix::core.settings.transitionFullRefresh) {
    initUIMode();
  } else if (currentBootMode == snapix::BootMode::READER) {
    initReaderMode();
  } else {
    initUIMode();
  }

  // Ensure we're not still holding the power button before leaving setup.
  // After deep sleep wake the power pin can stay unstable briefly; do not
  // block forever on boot if the line is stuck low.
  if (wokeFromPowerButtonSleep) {
    waitForPowerRelease(1500);
  } else {
    waitForPowerRelease();
  }
  inputManager.update();
  snapix::core.input.resyncState();
  snapix::core.events.clear();
}

void loop() {
  static unsigned long maxLoopDuration = 0;
  const unsigned long loopStartTime = millis();
  static unsigned long lastMemPrint = 0;

#ifdef XTENIA_DEV_HARNESS
  xtenia::harness().loop();
  xtenia::InjectedEvent _xth_ev;
  while (xtenia::harness().popInjectedEvent(_xth_ev)) {
    auto _xth_btn = static_cast<MappedInputManager::Button>(static_cast<int>(_xth_ev.btn));
    if (_xth_ev.kind == xtenia::InjectedEvent::Kind::Press) {
      mappedInputManager.injectSyntheticPress(_xth_btn);
    } else if (_xth_ev.kind == xtenia::InjectedEvent::Kind::Release) {
      mappedInputManager.injectSyntheticRelease(_xth_btn);
    }
  }
  // Keepalive: resetting the idle timer every loop iteration suppresses
  // snapix's auto-sleep so dev sessions don't drop USB-CDC mid-flow.
  // Same precedent used elsewhere when WiFi is connected.
  snapix::core.input.resetIdleTimer();
#endif

  inputManager.update();

  if (!snapix::core.cpu.isThrottled() && millis() - lastMemPrint >= 10000) {
    LOG_DBG(TAG,
            "Free: %d bytes, Total: %d bytes, Min Free: %d bytes, MaxAlloc: %d bytes, EventQ: size=%u high=%u dropped=%lu",
            ESP.getFreeHeap(), ESP.getHeapSize(), ESP.getMinFreeHeap(), ESP.getMaxAllocHeap(),
            static_cast<unsigned>(snapix::core.events.size()), static_cast<unsigned>(snapix::core.events.highWaterMark()),
            static_cast<unsigned long>(snapix::core.events.droppedCount()));
    lastMemPrint = millis();
  }

  // Poll input and push events to queue
  snapix::core.input.poll();

  // Auto-sleep after inactivity
  const auto autoSleepTimeout = snapix::core.settings.getAutoSleepTimeoutMs();
  const bool wifiActive = snapix::core.network.isConnected() || snapix::core.network.isAPMode();
  if (wifiActive) {
    snapix::core.input.resetIdleTimer();
  }
  if (autoSleepTimeout > 0 && snapix::core.input.idleTimeMs() >= autoSleepTimeout) {
    LOG_INF(TAG, "Auto-sleep after %lu ms idle", autoSleepTimeout);
    stateMachine.init(snapix::core, snapix::StateId::Sleep);
    return;
  }

  // Power button sleep check: track held time that excludes long rendering gaps
  // where button state changes could have been missed by inputManager
  {
    static unsigned long powerHeldSinceMs = 0;
    static unsigned long prevPowerCheckMs = 0;
    const unsigned long loopGap = loopStartTime - prevPowerCheckMs;
    prevPowerCheckMs = loopStartTime;

    if (inputManager.isPressed(InputManager::BTN_POWER)) {
      if (powerHeldSinceMs == 0 || loopGap > 100) {
        powerHeldSinceMs = loopStartTime;
      }
      if (loopStartTime - powerHeldSinceMs > snapix::core.settings.getPowerButtonDuration()) {
        stateMachine.init(snapix::core, snapix::StateId::Sleep);
        return;
      }
    } else {
      powerHeldSinceMs = 0;
    }
  }

  // CPU frequency scaling: drop to 10 MHz after idle to save battery,
  // restore full speed on any activity. Must run BEFORE stateMachine.update()
  // so rendering always happens at full CPU/SPI speed after wake.
  // Idea: CrossPoint HalPowerManager by @ngxson (https://github.com/ngxson)
  static constexpr unsigned long kIdlePowerSavingMs = 3000;
  if (currentBootMode == snapix::BootMode::READER) {
    if (snapix::core.input.idleTimeMs() >= kIdlePowerSavingMs) {
      snapix::core.cpu.throttle();
    } else {
      snapix::core.cpu.unthrottle();
    }
  }

  // Update state machine (handles transitions and rendering)
  const unsigned long activityStartTime = millis();
  stateMachine.update(snapix::core);
  const unsigned long activityDuration = millis() - activityStartTime;

  const unsigned long loopDuration = millis() - loopStartTime;
  if (loopDuration > maxLoopDuration) {
    maxLoopDuration = loopDuration;
    if (maxLoopDuration > 50) {
      LOG_DBG(TAG, "New max loop duration: %lu ms (activity: %lu ms)", maxLoopDuration, activityDuration);
    }
  }

  // Add delay at the end of the loop to prevent tight spinning
  // Increase delay after idle to save power (~4x less CPU load)
  // Idea: https://github.com/crosspoint-reader/crosspoint-reader/commit/0991782 by @ngxson (https://github.com/ngxson)
  delay(snapix::core.cpu.loopDelayMs());
}
