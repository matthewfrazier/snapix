#include "MappedInputManager.h"

#include "core/SnapixSettings.h"

decltype(InputManager::BTN_BACK) MappedInputManager::mapButton(const Button button) const {
  const auto frontLayout = settings_ ? static_cast<snapix::Settings::FrontButtonLayout>(settings_->frontButtonLayout)
                                     : snapix::Settings::FrontBCLR;
  const auto sideLayout = settings_ ? static_cast<snapix::Settings::SideButtonLayout>(settings_->sideButtonLayout)
                                    : snapix::Settings::PrevNext;

  switch (button) {
    case Button::Back:
      switch (frontLayout) {
        case snapix::Settings::FrontLRBC:
          return InputManager::BTN_LEFT;
        case snapix::Settings::FrontBCLR:
        default:
          return InputManager::BTN_BACK;
      }
    case Button::Confirm:
      switch (frontLayout) {
        case snapix::Settings::FrontLRBC:
          return InputManager::BTN_RIGHT;
        case snapix::Settings::FrontBCLR:
        default:
          return InputManager::BTN_CONFIRM;
      }
    case Button::Left:
      switch (frontLayout) {
        case snapix::Settings::FrontLRBC:
          return InputManager::BTN_BACK;
        case snapix::Settings::FrontBCLR:
        default:
          return InputManager::BTN_LEFT;
      }
    case Button::Right:
      switch (frontLayout) {
        case snapix::Settings::FrontLRBC:
          return InputManager::BTN_CONFIRM;
        case snapix::Settings::FrontBCLR:
        default:
          return InputManager::BTN_RIGHT;
      }
    case Button::Up:
      switch (sideLayout) {
        case snapix::Settings::NextPrev:
          return InputManager::BTN_DOWN;
        case snapix::Settings::PrevNext:
        default:
          return InputManager::BTN_UP;
      }
    case Button::Down:
      switch (sideLayout) {
        case snapix::Settings::NextPrev:
          return InputManager::BTN_UP;
        case snapix::Settings::PrevNext:
        default:
          return InputManager::BTN_DOWN;
      }
    case Button::Power:
      return InputManager::BTN_POWER;
    case Button::PageBack:
      switch (sideLayout) {
        case snapix::Settings::NextPrev:
          return InputManager::BTN_DOWN;
        case snapix::Settings::PrevNext:
        default:
          return InputManager::BTN_UP;
      }
    case Button::PageForward:
      switch (sideLayout) {
        case snapix::Settings::NextPrev:
          return InputManager::BTN_UP;
        case snapix::Settings::PrevNext:
        default:
          return InputManager::BTN_DOWN;
      }
  }

  return InputManager::BTN_BACK;
}

bool MappedInputManager::wasPressed(const Button button) const {
#ifdef XTENIA_DEV_HARNESS
  const uint16_t mask = static_cast<uint16_t>(1u << static_cast<int>(button));
  if (synthPressed_ & mask) {
    synthPressed_ &= static_cast<uint16_t>(~mask);
    return true;
  }
#endif
  return inputManager.wasPressed(mapButton(button));
}

bool MappedInputManager::wasReleased(const Button button) const {
#ifdef XTENIA_DEV_HARNESS
  const uint16_t mask = static_cast<uint16_t>(1u << static_cast<int>(button));
  if (synthReleased_ & mask) {
    synthReleased_ &= static_cast<uint16_t>(~mask);
    return true;
  }
#endif
  return inputManager.wasReleased(mapButton(button));
}

#ifdef XTENIA_DEV_HARNESS
void MappedInputManager::injectSyntheticPress(const Button button) {
  synthPressed_ |= static_cast<uint16_t>(1u << static_cast<int>(button));
  const int idx = static_cast<int>(button);
  if (idx >= 0 && idx < 9) synthState_[idx] = 1;  // press pending → release pending → idle
}
void MappedInputManager::injectSyntheticRelease(const Button button) {
  synthReleased_ |= static_cast<uint16_t>(1u << static_cast<int>(button));
  const int idx = static_cast<int>(button);
  if (idx >= 0 && idx < 9) synthState_[idx] = 2;  // skip ahead to release pending
}
#endif

bool MappedInputManager::isPressed(const Button button) const {
#ifdef XTENIA_DEV_HARNESS
  const int idx = static_cast<int>(button);
  if (idx >= 0 && idx < 9) {
    if (synthState_[idx] == 1) {
      // Synthetic press: report down for one poll cycle, then schedule release.
      synthState_[idx] = 2;
      return true;
    }
    if (synthState_[idx] == 2) {
      // Synthetic release cycle complete; defer back to hardware next time.
      synthState_[idx] = 0;
      return false;
    }
  }
#endif
  return inputManager.isPressed(mapButton(button));
}

bool MappedInputManager::wasAnyPressed() const { return inputManager.wasAnyPressed(); }

bool MappedInputManager::wasAnyReleased() const { return inputManager.wasAnyReleased(); }

unsigned long MappedInputManager::getHeldTime() const { return inputManager.getHeldTime(); }
