// Numbers Home: a Home launcher showing the current book's progress as a grid
// of 100 squares, its reading statistics, and totals for all books.
//
// Runs as a Dessen app (dessen/docs/writing-apps.md), so there is no libc.
// Build it with: python3 scripts/build_dessen_app.py apps/numbers-home
#include "dessen.h"

// Saved facts about a recent book, as key=value lines. See docs/home-launchers.md.
#define FACTS_FILE "/.crossink/app/recent-book-"

enum {
  SIDE = 24,  // left and right margin
  TOP = 52,   // below the battery line
  COVER_W = 140,
  COVER_H = 210,
  COVER_GAP = 32,
  GRID_GAP = 6,
  TILE_GAP = 8,
  TILE_PAD = 10,
  TILE_MAX_H = 80,
  TILE_RADIUS = 8,
  SECTION_GAP = 14,
  FACTS_MAX = 2048,
  COVER_BYTES = 4 + (COVER_W + 7) / 8 * COVER_H,
};

struct tile {
  const char* label;
  char value[16];
};

static int W, H, smallH, bodyH, titleH, hintH;
static int bookIndex;  // 0 is the book opened last
static char facts[FACTS_MAX + 1];
static unsigned char cover[COVER_BYTES];
static int coverBytes;

// ---- text ----

static int length(const char* s) {
  int n = 0;
  while (s[n]) n++;
  return n;
}

static char* append(char* out, const char* s) {
  while (*s) *out++ = *s++;
  *out = 0;
  return out;
}

static char* append_number(char* out, unsigned value) {
  char digits[10];
  int n = 0;
  do digits[n++] = (char)('0' + value % 10);
  while (value /= 10);
  while (n) *out++ = digits[--n];
  *out = 0;
  return out;
}

static void text(int x, int y, int w, const char* s, int font, int align, int flags) {
  if (w > 0 && *s) dsn_text_box(x, y, w, dsn_line_height(font), s, length(s), font, align, 1, flags);
}

static int text_width(const char* s, int font, int flags) {
  return (int)(dsn_measure_text(s, length(s), font, flags) >> 16);
}

// ---- facts ----

// Reads the facts and ends each line, so a value can be used as a string.
static void load_facts(void) {
  char path[sizeof FACTS_FILE + 1];
  char* end = append(path, FACTS_FILE);
  *end++ = (char)('0' + bookIndex);
  *end = 0;
  int n = dsn_fs_read(path, (int)(end - path), facts, FACTS_MAX);
  if (n < 0) n = 0;
  for (int i = 0; i < n; i++)
    if (facts[i] == '\n') facts[i] = 0;
  facts[n] = 0;  // an empty line ends the list
}

// The value of a fact, or 0 when CrossInk did not send it.
static const char* fact(const char* key) {
  for (const char* line = facts; *line; line += length(line) + 1) {
    int i = 0;
    while (key[i] && line[i] == key[i]) i++;
    if (!key[i] && line[i] == '=') return line + i + 1;
  }
  return 0;
}

static int fact_number(const char* key, unsigned* value) {
  const char* s = fact(key);
  if (!s) return 0;
  for (*value = 0; *s >= '0' && *s <= '9'; s++) *value = *value * 10 + (unsigned)(*s - '0');
  return 1;
}

static const char* fact_text(const char* key) {
  const char* s = fact(key);
  return s ? s : "";
}

static void load_book(void) {
  load_facts();
  const char* path = fact_text("path");
  coverBytes = *path ? dsn_book_cover(path, length(path), COVER_H, cover, sizeof cover) : 0;
}

// ---- tiles ----

static struct tile duration_tile(const char* label, const char* key) {
  struct tile t = {label, "-"};
  unsigned seconds;
  if (!fact_number(key, &seconds)) return t;
  const unsigned minutes = seconds / 60, hours = minutes / 60;
  char* p = t.value;
  if (!minutes) {
    append(p, "<1m");
  } else if (hours >= 100) {  // minutes stop mattering, and stop fitting
    append(append_number(p, hours), "h");
  } else {
    if (hours) p = append(append_number(p, hours), "h ");
    append(append_number(p, minutes % 60), "m");
  }
  return t;
}

static struct tile number_tile(const char* label, const char* key) {
  struct tile t = {label, "-"};
  unsigned value;
  if (fact_number(key, &value)) append_number(t.value, value);
  return t;
}

// Pages a minute to one decimal, for books without a word count.
static struct tile speed_tile(void) {
  if (fact("chapter")) return number_tile("WPM", "wpm");  // only sent for EPUB books
  struct tile t = {"Pages/Min", "-"};
  unsigned pages, seconds;
  if (fact_number("pages", &pages) && fact_number("seconds_read", &seconds) && seconds > 60) {
    const unsigned tenths = pages * 600 / seconds;
    append_number(append(append_number(t.value, tenths / 10), "."), tenths % 10);
  }
  return t;
}

static struct tile average_session_tile(void) {
  struct tile t = {"Avg Time", "-"};
  unsigned seconds, sessions;
  if (fact_number("seconds_read", &seconds) && fact_number("sessions", &sessions) && sessions) {
    const unsigned minutes = seconds / sessions / 60;
    append(append_number(t.value, minutes), "m");
  }
  return t;
}

static void draw_tiles(int y, int h, const struct tile* tiles, int count) {
  const int w = W - 2 * SIDE;
  for (int i = 0; i < count; i++) {
    const int left = SIDE + i * (w + TILE_GAP) / 3, right = SIDE + (i + 1) * (w + TILE_GAP) / 3 - TILE_GAP;
    const int inner = right - left - TILE_PAD - 2, top = y + (h - bodyH - smallH) / 2;
    dsn_stroke(left, y, right - left, h, DSN_BLACK, 1, TILE_RADIUS, DSN_CORNERS_ALL);
    text(left + TILE_PAD, top, inner, tiles[i].value, DSN_FONT_BODY, DSN_ALIGN_LEFT, DSN_TEXT_BOLD);
    text(left + TILE_PAD, top + bodyH, inner, tiles[i].label, DSN_FONT_SMALL, DSN_ALIGN_LEFT, 0);
  }
}

// ---- Home ----

static void draw_battery(void) {
  const int battery = dsn_battery();
  if (battery < 0) return;
  char value[8];
  append(append_number(value, (unsigned)battery & 0xff), "%");
  text(W - SIDE - 80, (TOP - smallH) / 2, 80, value, DSN_FONT_SMALL, DSN_ALIGN_RIGHT, 0);
}

static void draw_cover(void) {
  if (coverBytes > 4) {
    const int w = cover[0] | cover[1] << 8, h = cover[2] | cover[3] << 8;
    const int x = SIDE + (COVER_W - w) / 2, y = TOP + (COVER_H - h) / 2;
    dsn_bitmap(x, y, w, h, cover + 4, coverBytes - 4, w, h, DSN_BITMAP_BW, DSN_BITMAP_CENTER, DSN_BLACK, 0);
    dsn_stroke(x, y, w, h, DSN_BLACK, 1, 0, 0);
    return;
  }
  dsn_stroke(SIDE, TOP, COVER_W, COVER_H, DSN_BLACK, 1, TILE_RADIUS, DSN_CORNERS_ALL);
  const char* title = fact_text("title");
  if (*title) {
    dsn_text_box(SIDE + TILE_PAD, TOP + (COVER_H - 4 * bodyH) / 2, COVER_W - 2 * TILE_PAD, 4 * bodyH, title,
                 length(title), DSN_FONT_BODY, DSN_ALIGN_CENTER, 4, DSN_TEXT_BOLD);
  }
}

static void draw_grid(int filled) {
  const int left = SIDE + COVER_W + COVER_GAP, w = W - SIDE - left;
  const int cellW = (w - 9 * GRID_GAP) / 10, cellH = (COVER_H - 9 * GRID_GAP) / 10;
  if (cellW < 6) return;
  for (int i = 0; i < 100; i++) {
    // Spread the rounding remainder so the last column and row meet the edges.
    const int x = left + i % 10 * (w - cellW) / 9, y = TOP + i / 10 * (COVER_H - cellH) / 9;
    if (i < filled)
      dsn_fill_round(x, y, cellW, cellH, DSN_BLACK, 3, DSN_CORNERS_ALL);
    else
      dsn_stroke(x, y, cellW, cellH, DSN_BLACK, 1, 3, DSN_CORNERS_ALL);
  }
}

static int draw_heading(int y, const char* s) {
  text(SIDE, y, W - 2 * SIDE, s, DSN_FONT_BODY, DSN_ALIGN_LEFT, DSN_TEXT_BOLD);
  return y + bodyH + 6;
}

static void draw_home(void) {
  const int hasBook = fact("path") != 0;
  unsigned percent = 0;
  const int hasPercent = fact_number("percent", &percent);

  dsn_clear();
  draw_battery();
  draw_cover();
  draw_grid(hasPercent ? (int)percent : 0);

  // Title and author on the left, the exact percentage on the right.
  int y = TOP + COVER_H + 14, titleW = W - 2 * SIDE;
  if (hasPercent) {
    char value[8];
    append(append_number(value, percent), "%");
    const int w = text_width(value, DSN_FONT_TITLE, DSN_TEXT_BOLD) + 2;
    text(W - SIDE - w, y, w, value, DSN_FONT_TITLE, DSN_ALIGN_RIGHT, DSN_TEXT_BOLD);
    titleW -= w + 16;
  }
  text(SIDE, y, titleW, hasBook ? fact_text("title") : "No open book", DSN_FONT_TITLE, DSN_ALIGN_LEFT, DSN_TEXT_BOLD);
  y += titleH + 4;
  char line[256];
  char* p = line;
  const char* parts[] = {fact_text("chapter"), fact_text("author")};
  for (int i = 0; i < 2; i++) {
    if (i && p != line && *parts[i]) p = append(p, ", ");
    for (const char* s = parts[i]; *s && p < line + sizeof line - 4; s++) *p++ = *s;
  }
  // Do not end inside a UTF-8 character when the line was cut.
  while (p > line && p >= line + sizeof line - 4 && (p[-1] & 0x80)) p--;
  *p = 0;
  text(SIDE, y, W - 2 * SIDE, line, DSN_FONT_SMALL, DSN_ALIGN_LEFT, 0);
  y += smallH + 12;
  dsn_fill(SIDE, y, W - 2 * SIDE, 2, DSN_BLACK);
  y += 14;

  // Statistics that are switched off are not sent; leave their tiles out.
  const int bookRows = !hasBook ? 0 : fact("seconds_read") ? 2 : 1, totals = fact("all_seconds_read") != 0;
  const int rows = bookRows + totals;
  if (rows) {
    const int headings = (bookRows > 0) + totals;
    const int fixed = headings * (bodyH + 6) + (bookRows > 1) * TILE_GAP + (bookRows && totals) * SECTION_GAP;
    int tileH = (H - hintH - 8 - y - fixed) / rows;
    if (tileH > TILE_MAX_H) tileH = TILE_MAX_H;
    if (tileH >= bodyH + smallH + 4) {
      if (bookRows) {
        y = draw_heading(y, "This Book");
        const struct tile first[3] = {duration_tile("Time Left", "seconds_left"),
                                      duration_tile("Time Read", "seconds_read"), speed_tile()};
        draw_tiles(y, tileH, first, bookRows > 1 ? 3 : 1);
        y += tileH;
        if (bookRows > 1) {
          const struct tile second[3] = {number_tile("Pages", "pages"), number_tile("Sessions", "sessions"),
                                         average_session_tile()};
          y += TILE_GAP;
          draw_tiles(y, tileH, second, 3);
          y += tileH;
        }
        y += SECTION_GAP;
      }
      if (totals) {
        y = draw_heading(y, "All Books");
        const struct tile all[3] = {duration_tile("Time Read", "all_seconds_read"),
                                    number_tile("Books Read", "all_books_finished"), number_tile("Pages", "all_pages")};
        draw_tiles(y, tileH, all, 3);
      }
    }
  }

  const char* hints = hasBook ? "Menu\nRead\nLibrary\nBrowse" : "Menu\n\nLibrary\nBrowse";
  dsn_button_hints(hints, length(hints));
  dsn_refresh();
}

// ---- menu ----

enum { MENU_SETTINGS, MENU_TRANSFER, MENU_PLUGINS, MENU_BUILT_IN_HOME, MENU_COUNT };
static const char* const menuLabels[MENU_COUNT] = {"Settings", "File Transfer", "Plugins", "Built-in Home"};

static void draw_menu(int selected) {
  const int rowH = titleH + 28;
  dsn_clear();
  draw_battery();
  text(SIDE, TOP, W - 2 * SIDE, "Menu", DSN_FONT_TITLE, DSN_ALIGN_LEFT, DSN_TEXT_BOLD);
  dsn_fill(SIDE, TOP + titleH + 12, W - 2 * SIDE, 2, DSN_BLACK);
  for (int i = 0; i < MENU_COUNT; i++) {
    const int y = TOP + titleH + 28 + i * (rowH + 8), on = i == selected;
    if (on) dsn_fill_round(SIDE, y, W - 2 * SIDE, rowH, DSN_BLACK, TILE_RADIUS, DSN_CORNERS_ALL);
    text(SIDE + 16, y + (rowH - titleH) / 2, W - 2 * SIDE - 32, menuLabels[i], DSN_FONT_TITLE, DSN_ALIGN_LEFT,
         on ? DSN_TEXT_INVERTED : 0);
  }
  static const char hints[] = "Back\nOpen\nUp\nDown";
  dsn_button_hints(hints, sizeof hints - 1);
  dsn_refresh();
}

// Returns when the menu is closed; opening a screen ends the app.
static void run_menu(void) {
  int selected = 0;
  for (;;) {
    draw_menu(selected);
    switch (DSN_EV_TYPE(dsn_wait_event())) {
      case DSN_EV_BACK:
        return;
      case DSN_EV_PREV:
        selected = (selected + MENU_COUNT - 1) % MENU_COUNT;
        break;
      case DSN_EV_NEXT:
        selected = (selected + 1) % MENU_COUNT;
        break;
      case DSN_EV_CONFIRM:
        if (selected == MENU_SETTINGS)
          dsn_open_home(DSN_HOME_SETTINGS);
        else if (selected == MENU_TRANSFER)
          dsn_open_home(DSN_HOME_TRANSFER);
        else if (selected == MENU_PLUGINS)
          dsn_open_home(DSN_HOME_PLUGINS);
        else
          dsn_exit(0);  // CrossInk shows its own Home when a launcher ends
        break;
      default:
        break;
    }
  }
}

int main(void) {
  dsn_device_info device;
  dsn_device(&device, sizeof device);
  W = device.width, H = device.height, hintH = device.hint_height;
  smallH = dsn_line_height(DSN_FONT_SMALL);
  bodyH = dsn_line_height(DSN_FONT_BODY);
  titleH = dsn_line_height(DSN_FONT_TITLE);

  load_book();
  draw_home();
  for (;;) {
    const unsigned event = dsn_wait_event();
    const int type = DSN_EV_TYPE(event), next = type == DSN_EV_NEXT;
    if (type == DSN_EV_BACK) {
      run_menu();
    } else if (type == DSN_EV_CONFIRM) {
      const char* path = fact_text("path");
      if (!*path) continue;
      dsn_open_book(path, length(path));
    } else if (type != DSN_EV_PREV && !next) {
      continue;
    } else if (event & DSN_EV_SIDEWAYS) {  // the front buttons
      dsn_open_home(next ? DSN_HOME_FILES : DSN_HOME_LIBRARY);
    } else {  // the side buttons step through recent books
      unsigned books = 0;
      fact_number("books", &books);
      if (books < 2) continue;
      bookIndex = (bookIndex + (next ? 1 : (int)books - 1)) % (int)books;
      load_book();
    }
    draw_home();
  }
}
