#include "NumbersTheme.h"

#include <FsHelpers.h>
#include <GfxRenderer.h>
#include <I18n.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <string>
#include <vector>

#include "CrossPointSettings.h"
#include "RecentBooksStore.h"
#include "activities/reader/BookReadingStats.h"
#include "activities/reader/BookStatsTextFit.h"
#include "activities/reader/GlobalReadingStats.h"
#include "activities/reader/ReadingStatsUtils.h"
#include "components/TouchRegistry.h"
#include "components/UITheme.h"
#include "components/themes/dashboard/DashboardTheme.h"
#include "components/themes/minimal/CalibratedThemeLayout.h"
#include "fontIds.h"

namespace {
constexpr int kSideInset = 24;
constexpr int kTopInset = 8;  // Clears the header band, which repaints over a restored cover snapshot.
constexpr int kCoverWidth = 140;
constexpr int kCoverHeight = 210;
constexpr int kCoverGridGap = 32;
constexpr int kGridSide = 10;
constexpr int kGridCellGap = 6;
constexpr int kGridCellRadius = 3;
constexpr int kTitleTopGap = 14;
constexpr int kSubtitleGap = 4;
constexpr int kPercentGap = 16;
constexpr int kRuleGap = 12;
constexpr int kRuleHeight = 2;
constexpr int kHeadingGap = 8;
constexpr int kSectionGap = 14;
constexpr int kTileGap = 10;
constexpr int kTilePadding = 12;
constexpr int kTileRadius = 8;
constexpr int kTileMaxHeight = 80;
constexpr int kTilesPerRow = 3;

struct Tile {
  char value[24] = "-";
  const char* label = nullptr;
};
using TileRow = std::array<Tile, kTilesPerRow>;

struct Layout {
  Rect content;
  Rect cover;
};

Layout layoutFor(const GfxRenderer& renderer, const Rect& requested) {
  Rect content = CalibratedThemeLayout::content(renderer, requested, true);
  const int inset = std::min(kSideInset, content.width / 2);
  content.x += inset;
  content.width -= inset * 2;
  const int top = std::min(kTopInset, content.height);
  content.y += top;
  content.height -= top;
  return {content, CalibratedThemeLayout::fitCover(content, kCoverWidth, kCoverHeight, false)};
}

// Bitter carries Latin glyphs only. Other scripts need the UI font, which has the filename fallback fonts.
bool bitterCanDraw(const char* text) {
  for (const auto* p = reinterpret_cast<const uint8_t*>(text); *p; ++p) {
    if (*p < 0xC0) continue;                   // ASCII or a continuation byte
    if (*p >= 0xC2 && *p <= 0xC5) continue;    // U+0080 to U+017F
    if (*p == 0xE2 && p[1] == 0x80) continue;  // General punctuation, such as curly quotes
    return false;
  }
  return true;
}

void drawProgressGrid(const GfxRenderer& renderer, const Rect& bounds, const int filledCells) {
  const int cellW = (bounds.width - kGridCellGap * (kGridSide - 1)) / kGridSide;
  const int cellH = (bounds.height - kGridCellGap * (kGridSide - 1)) / kGridSide;
  if (cellW < kGridCellRadius * 2 || cellH < kGridCellRadius * 2) return;
  for (int i = 0; i < kGridSide * kGridSide; ++i) {
    // Spread the rounding remainder so the last column and row meet the bounds.
    const int x = bounds.x + (i % kGridSide) * (bounds.width - cellW) / (kGridSide - 1);
    const int y = bounds.y + (i / kGridSide) * (bounds.height - cellH) / (kGridSide - 1);
    if (i < filledCells) {
      renderer.fillRoundedRect(x, y, cellW, cellH, kGridCellRadius, Color::Black);
    } else {
      renderer.drawRoundedRect(x, y, cellW, cellH, 1, kGridCellRadius, true);
    }
  }
}

int tileTextHeight(const GfxRenderer& renderer) {
  return renderer.getLineHeight(UI_12_FONT_ID) + renderer.getLineHeight(SMALL_FONT_ID);
}

void drawTileRow(const GfxRenderer& renderer, const Rect& row, const TileRow& tiles) {
  const int valueLineH = renderer.getLineHeight(UI_12_FONT_ID);
  for (int i = 0; i < kTilesPerRow; ++i) {
    const Tile& tile = tiles[i];
    if (!tile.label) continue;
    const int x = row.x + i * (row.width + kTileGap) / kTilesPerRow;
    const int right = row.x + (i + 1) * (row.width + kTileGap) / kTilesPerRow - kTileGap;
    const int textW = right - x - kTilePadding - kTilePadding / 2;
    if (textW <= 0) continue;
    renderer.drawRoundedRect(x, row.y, right - x, row.height, 1, kTileRadius, true);

    const int font = BookStatsTextFit::chooseFont(
        std::array{UI_12_FONT_ID, UI_10_FONT_ID}, tile.value, textW,
        [&](int id, const char* text) { return renderer.getTextWidth(id, text, EpdFontFamily::BOLD); });
    const auto value = renderer.truncatedText(font, tile.value, textW, EpdFontFamily::BOLD);
    const auto label = renderer.truncatedText(SMALL_FONT_ID, tile.label, textW);
    const int textY = row.y + (row.height - tileTextHeight(renderer)) / 2;
    renderer.drawText(font, x + kTilePadding, textY + (valueLineH - renderer.getLineHeight(font)) / 2, value.c_str(),
                      true, EpdFontFamily::BOLD);
    renderer.drawText(SMALL_FONT_ID, x + kTilePadding, textY + valueLineH, label.c_str());
  }
}

void setDuration(Tile& tile, const uint32_t seconds) {
  // Minutes stop mattering, and stop fitting, once a total reaches 100 hours.
  if (seconds >= 100u * 3600u) {
    snprintf(tile.value, sizeof(tile.value), "%luh", static_cast<unsigned long>(seconds / 3600u));
  } else {
    formatCompactReadingDuration(seconds, tile.value, sizeof(tile.value));
  }
}

void setCount(Tile& tile, const uint32_t count) {
  snprintf(tile.value, sizeof(tile.value), "%lu", static_cast<unsigned long>(count));
}

void fillBookTiles(std::array<TileRow, 2>& rows, const BookReadingStats& stats, const float progressPercent,
                   const bool isEpub, const bool showStats) {
  Tile& timeLeft = rows[0][0];
  timeLeft.label = tr(STR_TIME_LEFT_SHORT);
  uint32_t seconds = 0;
  if (!stats.isCompleted && DashboardTheme::estimatedTimeLeft(stats, progressPercent, seconds)) {
    setDuration(timeLeft, seconds);
  }
  // Time Left stays available while tracking is off, as on the Dashboard.
  if (!showStats) return;

  rows[0][1].label = tr(STR_STATS_TIME_LBL);
  setDuration(rows[0][1], stats.totalReadingSeconds);

  Tile& speed = rows[0][2];
  if (isEpub) {
    speed.label = tr(STR_STATS_EST_WPM);
    if (const uint32_t wpm = stats.readingSpeed.wordsPerMinute(); wpm > 0) setCount(speed, wpm);
  } else {
    speed.label = tr(STR_STATS_PAGES_PER_MIN);
    if (stats.totalReadingSeconds > 60) {
      snprintf(speed.value, sizeof(speed.value), "%.1f",
               static_cast<float>(stats.totalPagesTurned) * 60.0f / static_cast<float>(stats.totalReadingSeconds));
    }
  }

  rows[1][0].label = tr(STR_STATS_PAGES_TURNED_LBL);
  setCount(rows[1][0], stats.totalPagesTurned);
  rows[1][1].label = tr(STR_STATS_SESSIONS_LBL);
  setCount(rows[1][1], stats.sessionCount);
  rows[1][2].label = tr(STR_STATS_AVG_SESSION_LBL);
  if (stats.sessionCount > 0) setDuration(rows[1][2], stats.totalReadingSeconds / stats.sessionCount);
}

void fillGlobalTiles(TileRow& row, const GlobalReadingStats& stats) {
  row[0].label = tr(STR_STATS_TOTAL_READING_TIME_LBL_SHORT);
  setDuration(row[0], stats.totalReadingSeconds);
  row[1].label = tr(STR_STATS_COMPLETED_LBL);
  setCount(row[1], stats.completedBooks);
  row[2].label = tr(STR_STATS_PAGES_TURNED_LBL);
  setCount(row[2], stats.totalPagesTurned);
}

// Draws the title, subtitle and percentage; returns the y below them.
int drawBookText(const GfxRenderer& renderer, const Rect& content, const int top, const RecentBook& book,
                 const char* chapterTitle, const int percent) {
  int titleW = content.width;
  // Lexend Deca digits share one height; Bitter uses old-style figures.
  const int percentLineH = renderer.getLineHeight(LEXENDDECA_16_FONT_ID);
  const char* title = book.title.empty() ? book.path.c_str() : book.title.c_str();
  const int titleFont = bitterCanDraw(title) ? BITTER_14_FONT_ID : renderer.filenameFontId(UI_12_FONT_ID);
  const int titleLineH = renderer.getLineHeight(titleFont);
  const int subtitleFont = renderer.filenameFontId(UI_10_FONT_ID);
  const int subtitleY = top + titleLineH + kSubtitleGap;
  const int bottom = subtitleY + renderer.getLineHeight(subtitleFont);
  if (bottom > content.y + content.height) return bottom;

  if (percent >= 0) {
    char text[8];
    snprintf(text, sizeof(text), "%d%%", percent);
    const int width = renderer.getTextWidth(LEXENDDECA_16_FONT_ID, text, EpdFontFamily::BOLD);
    renderer.drawText(LEXENDDECA_16_FONT_ID, content.x + content.width - width, bottom - percentLineH, text, true,
                      EpdFontFamily::BOLD);
    titleW = std::max(1, titleW - width - kPercentGap);
  }
  const auto visibleTitle = renderer.truncatedText(titleFont, title, titleW, EpdFontFamily::BOLD);
  renderer.drawText(titleFont, content.x, top, visibleTitle.c_str(), true, EpdFontFamily::BOLD);

  std::string subtitle = chapterTitle ? chapterTitle : "";
  if (!subtitle.empty() && !book.author.empty()) subtitle += ", ";
  subtitle += book.author;
  if (!subtitle.empty()) {
    const auto visibleSubtitle = renderer.truncatedText(subtitleFont, subtitle.c_str(), titleW);
    renderer.drawText(subtitleFont, content.x, subtitleY, visibleSubtitle.c_str());
  }
  return bottom;
}
}  // namespace

Rect NumbersTheme::getHomeCoverRect(const GfxRenderer& renderer) {
  const auto& metrics = UITheme::getInstance().getMetrics();
  const auto safe = UITheme::getInstance().getScreenSafeArea(renderer, true, false);
  const int top = metrics.homeTopPadding + UITheme::getHeaderRect(renderer, 0).y - metrics.topPadding;
  return layoutFor(renderer, Rect{safe.x, top, safe.width, metrics.homeCoverTileHeight}).cover;
}

void NumbersTheme::drawRecentBookCover(GfxRenderer& renderer, Rect rect, const std::vector<RecentBook>& recentBooks,
                                       int selectorIndex, bool& coverRendered, bool& coverBufferStored,
                                       bool& bufferRestored, const std::function<bool()>& storeCoverBuffer,
                                       const BookReadingStats* stats, const float progressPercent,
                                       const GlobalReadingStats* globalStats, const char* currentChapterTitle) const {
  (void)selectorIndex;
  (void)bufferRestored;

  const auto layout = layoutFor(renderer, rect);
  const Rect& content = layout.content;
  const Rect& cover = layout.cover;
  if (cover.width <= 0 || cover.height <= 0) return;

  const bool hasBook = !recentBooks.empty();
  if (!hasBook) {
    renderer.drawRoundedRect(cover.x, cover.y, cover.width, cover.height, 1, kTileRadius, true);
    coverRendered = false;
    coverBufferStored = false;
  } else {
    if (!coverRendered) {
      DashboardTheme::drawBookCover(renderer, cover, recentBooks[0], Color::White);
      coverBufferStored = storeCoverBuffer();
      coverRendered = coverBufferStored;
    }
    TouchRegistry::getInstance().add(cover, 0, TouchRegistry::Cover);
  }

  const int percent =
      hasBook && progressPercent >= 0.0f ? std::clamp(static_cast<int>(progressPercent + 0.5f), 0, 100) : -1;
  const int gridX = cover.x + cover.width + kCoverGridGap;
  drawProgressGrid(renderer, Rect{gridX, cover.y, content.x + content.width - gridX, cover.height},
                   std::max(0, percent));

  int y = cover.y + cover.height + kTitleTopGap;
  if (hasBook) {
    y = drawBookText(renderer, content, y, recentBooks[0], currentChapterTitle, percent);
  } else {
    RecentBook placeholder;
    placeholder.title = tr(STR_NO_OPEN_BOOK);
    y = drawBookText(renderer, content, y, placeholder, nullptr, -1);
  }
  y += kRuleGap;

  std::array<TileRow, 2> bookRows{};
  int bookRowCount = 0;
  if (hasBook) {
    const bool showStats = DashboardTheme::showBookStatsForPath(recentBooks[0].path);
    fillBookTiles(bookRows, stats ? *stats : BookReadingStats{}, progressPercent,
                  FsHelpers::hasEpubExtension(recentBooks[0].path), showStats);
    bookRowCount = showStats ? 2 : 1;
  }
  bool showGlobal = globalStats != nullptr && SETTINGS.shouldTrackReadingStats();

  // Share the remaining height between the rows. Drop the all-books section
  // first, then the second book row, when calibration leaves too little room.
  const int headingH = renderer.getLineHeight(BITTER_10_FONT_ID) + kHeadingGap;
  const int available = content.y + content.height - y - kRuleHeight - kRuleGap;
  const int minTileH = tileTextHeight(renderer) + 4;
  const auto tileHeight = [&] {
    const int rows = bookRowCount + (showGlobal ? 1 : 0);
    if (rows == 0) return 0;
    int fixed = 0;
    if (bookRowCount > 0) fixed += headingH + (bookRowCount - 1) * kTileGap;
    if (showGlobal) fixed += headingH + (bookRowCount > 0 ? kSectionGap : 0);
    return std::min(kTileMaxHeight, (available - fixed) / rows);
  };
  if (tileHeight() < minTileH && bookRowCount > 0) showGlobal = false;
  if (tileHeight() < minTileH && bookRowCount > 1) bookRowCount = 1;
  const int tileH = tileHeight();
  if (tileH < minTileH) return;

  renderer.fillRect(content.x, y, content.width, kRuleHeight, true);
  y += kRuleHeight + kRuleGap;

  const auto drawHeading = [&](const char* text) {
    const int font = bitterCanDraw(text) ? BITTER_10_FONT_ID : UI_10_FONT_ID;
    renderer.drawText(font, content.x, y,
                      renderer.truncatedText(font, text, content.width, EpdFontFamily::BOLD).c_str(), true,
                      EpdFontFamily::BOLD);
    y += headingH;
  };
  if (bookRowCount > 0) {
    drawHeading(tr(STR_STATS_THIS_BOOK));
    for (int row = 0; row < bookRowCount; ++row) {
      drawTileRow(renderer, Rect{content.x, y, content.width, tileH}, bookRows[row]);
      y += tileH + kTileGap;
    }
    y += kSectionGap - kTileGap;
  }
  if (showGlobal) {
    TileRow globalRow{};
    fillGlobalTiles(globalRow, *globalStats);
    drawHeading(tr(STR_STATS_ALL_TIME));
    drawTileRow(renderer, Rect{content.x, y, content.width, tileH}, globalRow);
  }
}
