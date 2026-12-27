#pragma once
#if CROSSINK_DESSEN_APPS

#include <freeink/DessenServices.h>

#include <cstdint>
#include <string>

class GfxRenderer;
class MappedInputManager;
struct RecentBook;

// What CrossInk lets a Dessen app do. Calls run on the render task while the
// app is stepped. Anything not overridden (network, crypto, keyboard, light)
// answers DSN_ERR_UNAVAILABLE, so an app can tell and carry on without it.
class DessenAppServices final : public dessen::Services {
 public:
  // Reading this "file" returns saved facts about a recent book, as key=value
  // lines, with a number from 0 (most recent) after the prefix. See
  // docs/home-launchers.md. Other firmware has no such file.
  static constexpr char RECENT_BOOK_FILE[] = "/.crossink/app/recent-book-";
  static constexpr int MAX_RECENT_BOOKS = 3;

  DessenAppServices(GfxRenderer& renderer, const MappedInputManager& input, std::string appDir);

  int locale(char* out, uint32_t cap) override;
  int battery() override;

  int buttonHintsHeight() override;
  void drawButtonHints(freeink::ui::DrawTarget& target, const freeink::ui::Rect& band,
                       const char* const labels[4]) override;

  // Whole-card storage except CrossInk's credential and settings files.
  int fsRead(const char* path, uint8_t* out, uint32_t cap) override;
  int fsReadAt(const char* path, uint32_t offset, uint8_t* out, uint32_t cap) override;
  int fsWrite(const char* path, const uint8_t* data, uint32_t size) override;
  int fsList(const char* path, char* out, uint32_t cap) override;
  int fsDelete(const char* path) override;
  int fsAppDir(char* out, uint32_t cap) override;

  int recents(char* out, uint32_t cap) override;
  int bookProgress(const char* path) override;
  int bookCover(const char* path, uint32_t height, uint8_t* out, uint32_t cap) override;

 private:
  static int readRecentBookFacts(const char* index, uint8_t* out, uint32_t cap);
  std::string coverThumbnail(const RecentBook& book, int width, int height) const;

  GfxRenderer& renderer;
  const MappedInputManager& input;
  const std::string appDir;
};

#endif  // CROSSINK_DESSEN_APPS
