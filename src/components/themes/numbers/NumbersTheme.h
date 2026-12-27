#pragma once

#include "components/themes/minimal/MinimalTheme.h"

// Button-device Home: a 100-square progress grid beside the cover, then tiles of
// per-book and all-book reading totals. Uses DashboardMetrics.
class NumbersTheme : public MinimalTheme {
 public:
  static Rect getHomeCoverRect(const GfxRenderer& renderer);

  void drawRecentBookCover(GfxRenderer& renderer, Rect rect, const std::vector<RecentBook>& recentBooks,
                           int selectorIndex, bool& coverRendered, bool& coverBufferStored, bool& bufferRestored,
                           const std::function<bool()>& storeCoverBuffer, const BookReadingStats* stats = nullptr,
                           float progressPercent = -1.0f, const GlobalReadingStats* globalStats = nullptr,
                           const char* currentChapterTitle = nullptr) const override;
};
