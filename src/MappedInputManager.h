#pragma once

#include <InputManager.h>

namespace papyrix {
struct Settings;
}

class MappedInputManager {
 public:
  enum class Button { Back, Confirm, Left, Right, Up, Down, Power, PageBack, PageForward };

  explicit MappedInputManager(InputManager& inputManager) : inputManager(inputManager), settings_(nullptr) {}

  void setSettings(papyrix::Settings* settings) { settings_ = settings; }

  bool wasPressed(Button button) const;
  bool wasReleased(Button button) const;
  bool wasSuppressed(Button button) const;
  void setPageButtonsBlocked(bool blocked);
  bool isPressed(Button button) const;
  bool wasAnyPressed() const;
  bool wasAnyReleased() const;
  unsigned long getHeldTime() const;

#ifdef XTENIA_DEV_HARNESS
  void injectSyntheticPress(Button button);
  void injectSyntheticRelease(Button button);
#endif

 private:
  InputManager& inputManager;
  papyrix::Settings* settings_;
  decltype(InputManager::BTN_BACK) mapButton(Button button) const;

#ifdef XTENIA_DEV_HARNESS
  mutable uint16_t synthPressed_ = 0;
  mutable uint16_t synthReleased_ = 0;
  // Per-button level-triggered state for isPressed():
  //   0 = idle (defer to hardware), 1 = press pending, 2 = release pending.
  // 9 logical buttons in MappedInputManager::Button order.
  mutable uint8_t synthState_[9] = {};
#endif
};
