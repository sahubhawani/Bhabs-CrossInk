#pragma once
#if CROSSINK_DESSEN_APPS

#include <FreeInkUIGfxRenderer.h>
#include <HalDisplay.h>
#include <freeink/DessenFreeInk.h>

#include <memory>
#include <string>

#include "DessenAppServices.h"
#include "activities/Activity.h"

// Runs one Dessen app: a RISC-V program from the SD card, interpreted in a
// sandbox that only reaches CrossInk through DessenAppServices.
// Holding Back for a second always leaves, so an app cannot trap the reader.
class DessenAppActivity final : public Activity {
 public:
  DessenAppActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, std::string appPath,
                    bool homeLauncher = false, HalDisplay::RefreshMode firstRefresh = HalDisplay::FAST_REFRESH);

  void onEnter() override;
  void onExit() override;
  void loop() override;
  void render(RenderLock&&) override;
  bool handleHomeGesture() override { return homeLauncher; }
  // A launcher stands in for Home, so an updated firmware may be accepted from it.
  bool isUsableBootScreen() const override { return homeLauncher; }

 private:
  // An app names its memory size in its header. It gets one block of that size,
  // small enough to leave a C3 room to open a book afterwards.
  static constexpr uint32_t MAX_APP_MEMORY = 64U * 1024U;

  bool loadApp();
  void leaveApp();
  void openRequestedScreen();

  const std::string appPath;
  const bool homeLauncher;
  HalDisplay::RefreshMode nextRefresh;
  freeink::ui::GfxRendererTarget uiTarget;
  std::unique_ptr<uint8_t[]> memory;
  std::unique_ptr<DessenAppServices> services;
  // Both are shared between loop() and the render task, under RenderLock.
  dessen::FreeInkHost host;
  freeink::ui::InputSnapshot pendingInput{};
  // Ignore the release of a button that was pressed on the previous screen.
  bool pressSeen = false;
};

#endif  // CROSSINK_DESSEN_APPS
