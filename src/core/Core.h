#pragma once

#include "../content/ContentHandle.h"
#include "../drivers/Cpu.h"
#include "../drivers/Display.h"
#include "../drivers/Input.h"
#include "../drivers/Network.h"
#include "../drivers/Storage.h"
#include "EventQueue.h"
#include "SnapixSettings.h"
#include "Result.h"
#include "Types.h"

namespace snapix {

struct Core {
  // === Drivers (thin wrappers, no heap) ===
  drivers::Display display;
  drivers::Storage storage;
  drivers::Input input;
  drivers::Network network;
  drivers::Cpu cpu;

  // === Settings ===
  Settings settings;

  // === Content (tagged union - one book at a time) ===
  ContentHandle content;

  // === Events (fixed ring buffer) ===
  EventQueue events;

  // === Shared buffers (pre-allocated, reused) ===
  struct Buffers {
    char path[BufferSize::Path];
    char text[BufferSize::Text];
    // One bulk transfer runs at a time — the web server is serviced from
    // the loop task and handles a single client per pass — so this is
    // shared rather than per-handler. Do not hold it across a yield.
    uint8_t transfer[BufferSize::Transfer];
  } buf;

  // === Pending operations ===
  SyncMode pendingSync = SyncMode::None;
  int8_t pendingAppId = -1;
  bool pendingDirectReaderTransition = false;
  StateId pendingReaderReturnState = StateId::Home;
  bool pendingUiReturnFromReader = false;
  bool wokeFromSleep = false;

  // === Lifecycle ===
  Result<void> init();
  void shutdown();

  // === Debug ===
  uint32_t freeHeap() const;
  void logMemory(const char* label) const;
};

// Global core instance (defined in main.cpp)
extern Core core;

}  // namespace snapix
