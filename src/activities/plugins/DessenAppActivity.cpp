#include "DessenAppActivity.h"

#if CROSSINK_DESSEN_APPS

#include <FontCacheManager.h>
#include <GfxRenderer.h>
#include <HalStorage.h>
#include <Logging.h>
#include <Memory.h>
#ifndef SIMULATOR
#include <esp_random.h>
#endif
#include <sdk/dessen_abi.h>

#include <cstring>
#include <utility>

#include "MappedInputManager.h"
#include "components/UiAppHelpers.h"

namespace fui = freeink::ui;

namespace {
constexpr unsigned long FORCE_QUIT_HOLD_MS = 1000;
// Bounded work per render pass, so a busy app still lets loop() see Back.
constexpr uint32_t STEP_BUDGET = 200000;
constexpr int MAX_STEPS_PER_RENDER = 16;
}  // namespace

DessenAppActivity::DessenAppActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, std::string appPath,
                                     const bool homeLauncher, const HalDisplay::RefreshMode firstRefresh)
    : Activity("DessenApp", renderer, mappedInput),
      appPath(std::move(appPath)),
      homeLauncher(homeLauncher),
      nextRefresh(firstRefresh),
      uiTarget(makeUiTarget(renderer)) {}

bool DessenAppActivity::loadApp() {
  FsFile file;
  if (!Storage.openFileForRead("DSN", appPath, file)) {
    LOG_ERR("DSN", "Cannot open app: %s", appPath.c_str());
    return false;
  }
  const size_t fileSize = file.fileSize();
  uint32_t header[DSN_HEADER_SIZE / sizeof(uint32_t)] = {};
  uint32_t memorySize = 0;
  bool loaded = false;
  if (file.read(reinterpret_cast<uint8_t*>(header), sizeof(header)) == static_cast<int>(sizeof(header))) {
    memorySize = header[1];
  }
  if (memorySize < fileSize || memorySize > MAX_APP_MEMORY) {
    LOG_ERR("DSN", "App memory out of range: %u bytes for a %u byte file", static_cast<unsigned>(memorySize),
            static_cast<unsigned>(fileSize));
  } else if (memory = makeUniqueNoThrow<uint8_t[]>(memorySize); !memory) {
    LOG_ERR("DSN", "OOM: %u bytes of app memory (max block %u)", static_cast<unsigned>(memorySize),
            static_cast<unsigned>(ESP.getMaxAllocHeap()));
  } else if (!file.seek(0) || file.read(memory.get(), fileSize) != static_cast<int>(fileSize)) {
    LOG_ERR("DSN", "Cannot read app: %s", appPath.c_str());
  } else if (!host.load(memory.get(), static_cast<uint32_t>(fileSize), memorySize)) {
    LOG_ERR("DSN", "Not a Dessen app: %s", appPath.c_str());
  } else {
    loaded = true;
  }
  file.close();
  if (!loaded) return false;

  services = makeUniqueNoThrow<DessenAppServices>(renderer, mappedInput, appPath.substr(0, appPath.rfind('/')));
  if (!services) {
    LOG_ERR("DSN", "OOM: app services");
    return false;
  }
#ifndef SIMULATOR
  host.setRandom(esp_random);  // The simulator keeps the runtime's own generator.
#endif
  host.setServices(services.get());
  return true;
}

void DessenAppActivity::onEnter() {
  Activity::onEnter();
  bool ready = false;
  {
    RenderLock lock(*this);
    if (auto* fonts = renderer.getFontCacheManager()) fonts->releaseSdFontCaches();
    ready = loadApp();
  }
  if (ready) {
    requestUpdate();
  } else {
    leaveApp();
  }
}

void DessenAppActivity::onExit() {
  Activity::onExit();
  host.setServices(nullptr);
  services.reset();
  memory.reset();
}

void DessenAppActivity::leaveApp() {
  if (homeLauncher) {
    activityManager.goToBuiltInHome();
  } else {
    finish();
  }
}

void DessenAppActivity::openRequestedScreen() {
  switch (host.launch()) {
    case dessen::Launch::Reader:
      if (Storage.exists(host.launchPath())) {
        activityManager.goToSelectedBook(host.launchPath());
        return;
      }
      break;
    case dessen::Launch::Settings:
      activityManager.goToSettings();
      return;
    case dessen::Launch::Browser:
      activityManager.goToFileBrowser();
      return;
    case dessen::Launch::Home:
      switch (host.launchHomeDest()) {
        case DSN_HOME_LIBRARY:
          activityManager.goToLibrary();
          return;
        case DSN_HOME_PLUGINS:
          if (activityManager.goToPlugins()) return;
          break;
        case DSN_HOME_OPDS:
          activityManager.goToBrowser();
          return;
        case DSN_HOME_TRANSFER:
          activityManager.goToFileTransfer();
          return;
        case DSN_HOME_SETTINGS:
          activityManager.goToSettings();
          return;
        default:
          activityManager.goToFileBrowser();
          return;
      }
      break;
    default:  // Opening another app from an app is not supported.
      break;
  }
  LOG_ERR("DSN", "App asked for a screen that cannot open: %s", appPath.c_str());
  leaveApp();
}

void DessenAppActivity::loop() {
  using Button = MappedInputManager::Button;
  pressSeen = pressSeen || mappedInput.wasAnyPressed();
  if (pressSeen && mappedInput.isPressed(Button::Back) && mappedInput.getHeldTime() >= FORCE_QUIT_HOLD_MS) {
    LOG_INF("DSN", "Left by holding Back: %s", appPath.c_str());
    mappedInput.suppressNextBackRelease();
    leaveApp();
    return;
  }

  fui::InputSnapshot input{};
  bool sideways = false;
  if (pressSeen) {
    const bool left = mappedInput.wasReleased(Button::Left);
    const bool right = mappedInput.wasReleased(Button::Right);
    input.confirm = mappedInput.wasReleased(Button::Confirm);
    input.back = mappedInput.wasReleased(Button::Back);
    input.prev = left || mappedInput.wasReleased(Button::Up);
    input.next = right || mappedInput.wasReleased(Button::Down);
    sideways = input.prev ? left : right;
  }

  dessen::State state;
  bool deliver = false;
  {
    RenderLock lock(*this);
    state = host.state();
    deliver = state == dessen::State::Waiting && (input.confirm || input.back || input.prev || input.next);
    if (deliver) {
      pendingInput = input;
      if (sideways) host.markSideways();
    }
  }

  switch (state) {
    case dessen::State::Launch:
      openRequestedScreen();
      return;
    case dessen::State::Faulted:
      LOG_ERR("DSN", "App fault at 0x%08x (pc 0x%08x): %s", static_cast<unsigned>(host.vm().fault_addr),
              static_cast<unsigned>(host.vm().pc), appPath.c_str());
      leaveApp();
      return;
    case dessen::State::Exited:
      leaveApp();
      return;
    default:
      if (deliver || state == dessen::State::Running) requestUpdate();
  }
}

void DessenAppActivity::render(RenderLock&&) {
  if (!services) return;
  const fui::DeviceContext device = uiTarget.deviceContext();
  for (int i = 0; i < MAX_STEPS_PER_RENDER; ++i) {
    const auto state = host.step(uiTarget, device, pendingInput, dessen::FreeInkHost::SwipeNone, STEP_BUDGET);
    pendingInput = fui::InputSnapshot{};
    if (host.takeRefreshRequest()) {
      renderer.displayBuffer(nextRefresh);
      nextRefresh = HalDisplay::FAST_REFRESH;
    }
    if (state != dessen::State::Running) break;
  }
}

#endif  // CROSSINK_DESSEN_APPS
