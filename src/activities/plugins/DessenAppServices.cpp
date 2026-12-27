#include "DessenAppServices.h"

#if CROSSINK_DESSEN_APPS

#include <Bitmap.h>
#include <Epub.h>
#include <FsHelpers.h>
#include <GfxRenderer.h>
#include <HalGPIO.h>
#include <HalPowerManager.h>
#include <HalStorage.h>
#include <Logging.h>
#include <Memory.h>
#include <Xtc.h>
#include <sdk/dessen_abi.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string_view>
#include <utility>

#include "CrossPointSettings.h"
#include "MappedInputManager.h"
#include "RecentBooksStore.h"
#include "activities/Activity.h"
#include "activities/home/HomeBookInfo.h"
#include "activities/reader/GlobalReadingStats.h"
#include "components/UITheme.h"
#include "components/themes/dashboard/DashboardTheme.h"
#include "network/ProtectedPaths.h"

namespace {
bool allowedPath(const char* path) { return path && path[0] == '/' && !protectedpaths::isSensitivePath(path, true); }

// Appends to an app's buffer, remembering an overflow instead of cutting the text.
class AppText {
 public:
  AppText(char* out, const uint32_t cap) : out(out), cap(cap) {}

  void add(const std::string_view text) {
    if (tooBig || text.size() > cap - used) {
      tooBig = true;
      return;
    }
    memcpy(out + used, text.data(), text.size());
    used += text.size();
  }
  // A title's own tab or line break must not start a new field or row.
  void addField(const std::string_view text) {
    const uint32_t start = used;
    add(text);
    std::replace_if(out + start, out + used, [](const unsigned char c) { return c < 0x20 || c == 0x7f; }, ' ');
  }
  void line(const std::string_view key, const std::string_view value) {
    add(key);
    add("=");
    addField(value);
    add("\n");
  }
  void line(const std::string_view key, const uint32_t value) {
    char number[12];
    snprintf(number, sizeof(number), "%lu", static_cast<unsigned long>(value));
    line(key, std::string_view(number));
  }
  int result() const { return tooBig ? DSN_ERR_TOO_BIG : static_cast<int>(used); }

 private:
  char* out;
  uint32_t cap;
  uint32_t used = 0;
  bool tooBig = false;
};

int roundedPercent(const RecentBook& book) {
  const float percent = HomeBookInfo::loadRecentBookProgress(book);
  return percent < 0.0f ? -1 : std::clamp(static_cast<int>(percent + 0.5f), 0, 100);
}

const RecentBook* findRecent(const char* path) {
  const auto& books = RECENT_BOOKS.getBooks();
  const auto it =
      std::find_if(books.begin(), books.end(), [path](const RecentBook& book) { return book.path == path; });
  return it == books.end() ? nullptr : &*it;
}
}  // namespace

DessenAppServices::DessenAppServices(GfxRenderer& renderer, const MappedInputManager& input, std::string appDir)
    : renderer(renderer), input(input), appDir(std::move(appDir)) {}

int DessenAppServices::locale(char* out, const uint32_t cap) {
  const size_t length = strlen(SETTINGS.languageCode);
  if (length + 1 > cap) return DSN_ERR_TOO_BIG;
  memcpy(out, SETTINGS.languageCode, length + 1);
  return static_cast<int>(length);
}

int DessenAppServices::battery() {
  const uint16_t percent = powerManager.getBatteryPercentage();
  if (percent > 100) return DSN_ERR_UNAVAILABLE;
  const int state = !gpio.isUsbConnected() ? DSN_PWR_BATTERY : percent == 100 ? DSN_PWR_FULL : DSN_PWR_CHARGING;
  return percent | state << 8;
}

int DessenAppServices::buttonHintsHeight() {
  return renderer.getOrientation() == GfxRenderer::Orientation::Portrait
             ? UITheme::getInstance().getMetrics().buttonHintsHeight
             : 0;
}

void DessenAppServices::drawButtonHints(freeink::ui::DrawTarget&, const freeink::ui::Rect&,
                                        const char* const labels[4]) {
  const auto keys = input.mapLabels(labels[0], labels[1], labels[2], labels[3]);
  GUI.drawButtonHints(renderer, keys.btn1, keys.btn2, keys.btn3, keys.btn4);
}

int DessenAppServices::fsRead(const char* path, uint8_t* out, const uint32_t cap) {
  constexpr size_t prefixLength = sizeof(RECENT_BOOK_FILE) - 1;
  if (path && strncmp(path, RECENT_BOOK_FILE, prefixLength) == 0) {
    return readRecentBookFacts(path + prefixLength, out, cap);
  }
  if (!allowedPath(path)) return DSN_ERR_DENIED;
  FsFile file;
  if (!Storage.openFileForRead("DSN", path, file)) return DSN_ERR_IO;
  const size_t size = file.fileSize();
  int result = DSN_ERR_TOO_BIG;
  if (size <= cap) result = file.read(out, size) == static_cast<int>(size) ? static_cast<int>(size) : DSN_ERR_IO;
  file.close();
  return result;
}

int DessenAppServices::fsReadAt(const char* path, const uint32_t offset, uint8_t* out, const uint32_t cap) {
  if (!allowedPath(path)) return DSN_ERR_DENIED;
  FsFile file;
  if (!Storage.openFileForRead("DSN", path, file)) return DSN_ERR_IO;
  int result = 0;
  if (offset < file.fileSize()) {
    result = file.seek(offset) ? file.read(out, cap) : -1;
    if (result < 0) result = DSN_ERR_IO;
  }
  file.close();
  return result;
}

int DessenAppServices::fsWrite(const char* path, const uint8_t* data, const uint32_t size) {
  if (!allowedPath(path)) return DSN_ERR_DENIED;
  FsFile file;
  if (!Storage.openFileForWrite("DSN", path, file)) return DSN_ERR_IO;
  const bool written = file.write(data, size) == size;
  return file.close() && written ? 0 : DSN_ERR_IO;
}

int DessenAppServices::fsList(const char* path, char* out, const uint32_t cap) {
  if (!allowedPath(path)) return DSN_ERR_DENIED;
  FsFile dir = Storage.open(path);
  if (!dir || !dir.isDirectory()) return DSN_ERR_IO;
  AppText list(out, cap);
  char name[256];
  for (FsFile entry = dir.openNextFile(); entry; entry = dir.openNextFile()) {
    entry.getName(name, sizeof(name));
    list.addField(name);
    list.add(entry.isDirectory() ? "/\n" : "\n");
    entry.close();
  }
  dir.close();
  return list.result();
}

int DessenAppServices::fsDelete(const char* path) {
  if (!allowedPath(path)) return DSN_ERR_DENIED;
  return Storage.remove(path) ? 0 : DSN_ERR_IO;
}

int DessenAppServices::fsAppDir(char* out, const uint32_t cap) {
  if (appDir.size() + 1 > cap) return DSN_ERR_TOO_BIG;
  memcpy(out, appDir.c_str(), appDir.size() + 1);
  return static_cast<int>(appDir.size());
}

int DessenAppServices::recents(char* out, const uint32_t cap) {
  AppText list(out, cap);
  for (const RecentBook& book : RECENT_BOOKS.getBooks()) {
    char percent[8];
    snprintf(percent, sizeof(percent), "%d", roundedPercent(book));
    list.addField(book.path);
    list.add("\t");
    list.addField(book.title);
    list.add("\t");
    list.addField(book.author);
    list.add("\t");
    list.add(percent);
    list.add("\n");
  }
  return list.result();
}

int DessenAppServices::bookProgress(const char* path) {
  const RecentBook* book = findRecent(path);
  return book ? roundedPercent(*book) : -1;
}

int DessenAppServices::readRecentBookFacts(const char* index, uint8_t* out, const uint32_t cap) {
  if (index[0] < '0' || index[0] >= '0' + MAX_RECENT_BOOKS || index[1] != '\0') return DSN_ERR_IO;
  AppText facts(reinterpret_cast<char*>(out), cap);

  const RecentBook* book = nullptr;
  int available = 0;
  for (const RecentBook& candidate : RECENT_BOOKS.getBooks()) {
    if (available == MAX_RECENT_BOOKS) break;
    if (RecentBooksStore::isMissing(candidate)) continue;
    if (available++ == index[0] - '0') book = &candidate;
  }
  facts.line("books", available);

  if (book) {
    const bool isEpub = FsHelpers::hasEpubExtension(book->path);
    const float percent = HomeBookInfo::loadRecentBookProgress(*book);
    // Already reduced to the page pace when statistics are off for this book.
    const BookReadingStats stats = HomeBookInfo::loadRecentBookStats(*book);
    facts.line("path", book->path);
    facts.line("title", book->title.empty() ? book->path : book->title);
    facts.line("author", book->author);
    if (isEpub) facts.line("chapter", HomeBookInfo::loadEpubHighlightedChapterTitle(*book));
    if (percent >= 0.0f) facts.line("percent", roundedPercent(*book));
    uint32_t secondsLeft = 0;
    if (!stats.isCompleted && DashboardTheme::estimatedTimeLeft(stats, percent, secondsLeft)) {
      facts.line("seconds_left", secondsLeft);
    }
    if (DashboardTheme::showBookStatsForPath(book->path)) {
      facts.line("seconds_read", stats.totalReadingSeconds);
      facts.line("pages", stats.totalPagesTurned);
      facts.line("sessions", stats.sessionCount);
      if (const uint32_t wpm = isEpub ? stats.readingSpeed.wordsPerMinute() : 0; wpm > 0) facts.line("wpm", wpm);
    }
  }
  if (SETTINGS.shouldTrackReadingStats()) {
    const GlobalReadingStats all = GlobalReadingStats::load();
    facts.line("all_seconds_read", all.totalReadingSeconds);
    facts.line("all_books_finished", all.completedBooks);
    facts.line("all_pages", all.totalPagesTurned);
  }
  return facts.result();
}

// Path of a cached 1-bit cover of this size, made on first use as Home does.
std::string DessenAppServices::coverThumbnail(const RecentBook& book, const int width, const int height) const {
  const bool canGenerate = activityManager.canDecodeImagesWhileRendering();
  if (FsHelpers::hasEpubExtension(book.path)) {
    if (book.coverState == RecentBook::CoverState::Missing) return {};
    Epub epub(book.path, "/.crosspoint");
    std::string path = epub.getAdaptiveThumbBmpPath(width, height);
    if (Storage.exists(path.c_str())) return path;
    if (canGenerate && epub.load(true, true, Epub::XLocationLoadMode::Skip) &&
        epub.generateAdaptiveThumbBmp(width, height, &renderer, SETTINGS.getReaderFontId())) {
      return path;
    }
  } else if (FsHelpers::hasXtcExtension(book.path)) {
    Xtc xtc(book.path, "/.crosspoint");
    std::string path = UITheme::getCoverThumbPath(xtc.getThumbBmpPath(), width, height, false);
    if (Storage.exists(path.c_str())) return path;
    if (canGenerate && xtc.load() &&
        xtc.generateThumbBmp(static_cast<uint16_t>(width), static_cast<uint16_t>(height))) {
      return path;
    }
  }
  return {};
}

// {u16 width, u16 height}, then packed rows with set bits as ink. 0 without a cover.
int DessenAppServices::bookCover(const char* path, const uint32_t height, uint8_t* out, const uint32_t cap) {
  if (height < 16 || height > 512) return DSN_ERR_INVALID;
  const RecentBook* book = findRecent(path);
  if (!book) return 0;
  const std::string thumbnail = coverThumbnail(*book, static_cast<int>(height) * 2 / 3, static_cast<int>(height));
  FsFile file;
  if (thumbnail.empty() || !Storage.openFileForRead("DSN", thumbnail, file)) return 0;

  int result = 0;
  {
    Bitmap bitmap(file);
    if (bitmap.parseHeaders() == BmpReaderError::Ok) {
      const int width = bitmap.getWidth();
      const int rows = bitmap.getHeight();
      const uint32_t stride = (static_cast<uint32_t>(width) + 7) / 8;
      const uint32_t needed = 4 + stride * static_cast<uint32_t>(rows);
      // Row scratch depends on the image, so it cannot be a fixed stack buffer.
      auto gray = makeUniqueNoThrow<uint8_t[]>(width);
      auto row = makeUniqueNoThrow<uint8_t[]>(bitmap.getRowBytes());
      if (needed > cap) {
        result = DSN_ERR_TOO_BIG;
      } else if (!gray || !row) {
        LOG_ERR("DSN", "OOM: cover row (%d px)", width);
      } else {
        const uint16_t size[2] = {static_cast<uint16_t>(width), static_cast<uint16_t>(rows)};
        memcpy(out, size, sizeof(size));
        memset(out + 4, 0, needed - 4);
        result = static_cast<int>(needed);
        for (int y = 0; y < rows; ++y) {
          if (bitmap.readRowGray(y, gray.get(), row.get()) != BmpReaderError::Ok) {
            LOG_ERR("DSN", "Cannot read cover row %d: %s", y, thumbnail.c_str());
            result = 0;
            break;
          }
          uint8_t* line = out + 4 + static_cast<uint32_t>(y) * stride;
          for (int x = 0; x < width; ++x) {
            if (gray[x] < 128) line[x >> 3] |= 0x80 >> (x & 7);
          }
        }
      }
    }
  }
  file.close();
  return result;
}

#endif  // CROSSINK_DESSEN_APPS
