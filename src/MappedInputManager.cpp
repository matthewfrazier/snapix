#include "MappedInputManager.h"

#include "core/PapyrixSettings.h"

decltype(InputManager::BTN_BACK) MappedInputManager::mapButton(const Button button) const {
  const auto frontLayout = settings_ ? static_cast<papyrix::Settings::FrontButtonLayout>(settings_->frontButtonLayout)
                                     : papyrix::Settings::FrontBCLR;
  const auto sideLayout = settings_ ? static_cast<papyrix::Settings::SideButtonLayout>(settings_->sideButtonLayout)
                                    : papyrix::Settings::PrevNext;

  switch (button) {
    case Button::Back:
      switch (frontLayout) {
        case papyrix::Settings::FrontLRBC:
          return InputManager::BTN_LEFT;
        case papyrix::Settings::FrontBCLR:
        default:
          return InputManager::BTN_BACK;
      }
    case Button::Confirm:
      switch (frontLayout) {
        case papyrix::Settings::FrontLRBC:
          return InputManager::BTN_RIGHT;
        case papyrix::Settings::FrontBCLR:
        default:
          return InputManager::BTN_CONFIRM;
      }
    case Button::Left:
      switch (frontLayout) {
        case papyrix::Settings::FrontLRBC:
          return InputManager::BTN_BACK;
        case papyrix::Settings::FrontBCLR:
        default:
          return InputManager::BTN_LEFT;
      }
    case Button::Right:
      switch (frontLayout) {
        case papyrix::Settings::FrontLRBC:
          return InputManager::BTN_CONFIRM;
        case papyrix::Settings::FrontBCLR:
        default:
          return InputManager::BTN_RIGHT;
      }
    case Button::Up:
      switch (sideLayout) {
        case papyrix::Settings::NextPrev:
          return InputManager::BTN_DOWN;
        case papyrix::Settings::PrevNext:
        default:
          return InputManager::BTN_UP;
      }
    case Button::Down:
      switch (sideLayout) {
        case papyrix::Settings::NextPrev:
          return InputManager::BTN_UP;
        case papyrix::Settings::PrevNext:
        default:
          return InputManager::BTN_DOWN;
      }
    case Button::Power:
      return InputManager::BTN_POWER;
    case Button::PageBack:
      switch (sideLayout) {
        case papyrix::Settings::NextPrev:
          return InputManager::BTN_DOWN;
        case papyrix::Settings::PrevNext:
        default:
          return InputManager::BTN_UP;
      }
    case Button::PageForward:
      switch (sideLayout) {
        case papyrix::Settings::NextPrev:
          return InputManager::BTN_UP;
        case papyrix::Settings::PrevNext:
        default:
          return InputManager::BTN_DOWN;
      }
  }

  return InputManager::BTN_BACK;
}

void MappedInputManager::setPageButtonsBlocked(const bool blocked) {
  uint8_t mask = 0;
  if (blocked) {
    for (const Button button : {Button::Left, Button::Right, Button::Up, Button::Down}) {
      mask |= uint8_t{1} << mapButton(button);
    }
  }
  inputManager.setSuppressedButtons(mask);
}

bool MappedInputManager::wasSuppressed(const Button button) const {
  return inputManager.wasSuppressed(mapButton(button));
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
  if (idx >= 0 && idx < 9) synthState_[idx] = 1;
}
void MappedInputManager::injectSyntheticRelease(const Button button) {
  synthReleased_ |= static_cast<uint16_t>(1u << static_cast<int>(button));
  const int idx = static_cast<int>(button);
  if (idx >= 0 && idx < 9) synthState_[idx] = 2;
}
#endif

bool MappedInputManager::isPressed(const Button button) const {
#ifdef XTENIA_DEV_HARNESS
  const int idx = static_cast<int>(button);
  if (idx >= 0 && idx < 9) {
    if (synthState_[idx] == 1) {
      synthState_[idx] = 2;
      return true;
    }
    if (synthState_[idx] == 2) {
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
