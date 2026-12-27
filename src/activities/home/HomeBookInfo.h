#pragma once

#include <string>

#include "../reader/BookReadingStats.h"

struct RecentBook;

// Saved facts about a recent book, for the built-in Home and for Home launcher apps.
namespace HomeBookInfo {
std::string getRecentBookCachePath(const RecentBook& book);
// Leaves only the page pace when statistics are off for this book.
BookReadingStats visibleRecentBookStats(const RecentBook& book, const BookReadingStats& stats);
BookReadingStats loadRecentBookStats(const RecentBook& book);
// 0-100, or negative when unknown.
float loadRecentBookProgress(const RecentBook& book);
// Reads cached metadata only; empty when the book has not been indexed.
std::string loadEpubHighlightedChapterTitle(const RecentBook& book);
}  // namespace HomeBookInfo
