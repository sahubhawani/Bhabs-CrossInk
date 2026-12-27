#include "DessenApps.h"

#if CROSSINK_DESSEN_APPS

#include <ArduinoJson.h>
#include <HalStorage.h>

#include <utility>

#include "PluginLocations.h"

namespace DessenApps {
namespace {
constexpr size_t MAX_MANIFEST_BYTES = 8 * 1024;

// Folder of an installed plugin's app.bin, or "" for any other path.
std::string pluginDirOf(const std::string& appPath) {
  constexpr size_t fileLength = sizeof(APP_FILE) - 1;
  if (appPath.size() <= fileLength || appPath.compare(appPath.size() - fileLength, fileLength, APP_FILE) != 0) {
    return {};
  }
  std::string dir = appPath.substr(0, appPath.size() - fileLength);
  const std::string name = dir.substr(dir.rfind('/') + 1);
  return !name.empty() && PluginLocations::findPluginDir(name.c_str()) == dir ? dir : std::string{};
}

bool readHomeManifest(const std::string& dir, std::string& title) {
  FsFile file;
  if (!Storage.openFileForRead("DSN", dir + "/manifest.json", file)) return false;
  JsonDocument filter;
  filter["home"] = true;
  filter["title"] = true;
  JsonDocument doc;
  const bool parsed = file.fileSize() <= MAX_MANIFEST_BYTES &&
                      deserializeJson(doc, file, DeserializationOption::Filter(filter)) == DeserializationError::Ok;
  file.close();
  if (!parsed || !doc["home"].as<bool>()) return false;
  title = doc["title"] | "";
  if (title.empty()) title = dir.substr(dir.rfind('/') + 1);
  return true;
}
}  // namespace

std::vector<HomeLauncher> scanHomeLaunchers() {
  std::vector<HomeLauncher> launchers;
  for (const auto& entry : PluginLocations::scanPlugins()) {
    HomeLauncher launcher;
    launcher.appPath = entry.dir + APP_FILE;
    if (!entry.hasManifest || !Storage.exists(launcher.appPath.c_str())) continue;
    if (readHomeManifest(entry.dir, launcher.title)) launchers.push_back(std::move(launcher));
  }
  return launchers;
}

bool isInstalledHomeLauncher(const char* appPath) {
  return appPath && appPath[0] && !pluginDirOf(appPath).empty() && Storage.exists(appPath);
}

std::string homeLauncherTitle(const char* appPath) {
  std::string title;
  if (isInstalledHomeLauncher(appPath)) readHomeManifest(pluginDirOf(appPath), title);
  return title;
}
}  // namespace DessenApps

#endif  // CROSSINK_DESSEN_APPS
