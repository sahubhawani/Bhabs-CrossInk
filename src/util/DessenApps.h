#pragma once
#if CROSSINK_DESSEN_APPS

#include <string>
#include <vector>

// Dessen apps are plugin folders with an app.bin. One whose manifest.json also
// says "home": true can replace the built-in Home (Settings > Display > Home Launcher).
namespace DessenApps {
inline constexpr char APP_FILE[] = "/app.bin";

struct HomeLauncher {
  std::string title;
  std::string appPath;
};

std::vector<HomeLauncher> scanHomeLaunchers();
// True while plugins are on and the app is an installed plugin's own binary.
bool isInstalledHomeLauncher(const char* appPath);
// The launcher's title, or "" when it is not installed.
std::string homeLauncherTitle(const char* appPath);
}  // namespace DessenApps

#endif  // CROSSINK_DESSEN_APPS
