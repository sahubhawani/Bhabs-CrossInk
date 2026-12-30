// Sudoku: 120 graded puzzles, shuffled into a new one for every game, with
// pencil notes, undo, hints and a game that is saved after every entry.
//
// Runs as a Dessen app (dessen/docs/writing-apps.md), so there is no libc.
// Build it with: python3 scripts/build_dessen_app.py apps/sudoku
#include "dessen.h"
#include "puzzles.h"

enum {
  SIDE = 14,
  TOP = 14,
  RADIUS = 8,
  KEY_GAP = 6,
  NOTE_W = 10,  // a 5x7 note digit, doubled
  NOTE_H = 14,
  UNDO_STEPS = 32,
  SAVE_VERSION = 1,
};

enum { KEY_ERASE = 9, KEY_UNDO, KEY_NOTES, KEY_COUNT };

struct undo_step {
  unsigned char cell, value;
  unsigned short notes;
};

// The save file is this struct as it is, so change SAVE_VERSION with it.
static struct {
  unsigned char version, level, base, cell, noteMode, hints, undoCount, unused;
  unsigned char given[81], value[81], solution[81];
  unsigned short notes[81];  // bit d-1 is note d
  struct undo_step undo[UNDO_STEPS];
  unsigned sum;
} game;

static int W, H, hintH, smallH, bodyH, titleH;
static int cellSize, gridX, gridY;
static int key;      // the chosen key while picking
static int checked;  // Check was asked for, and nothing has changed since
static const char* message = "";
static const char* const levelNames[LEVELS] = {"Easy", "Medium", "Hard"};

// ---- text ----

static char* append(char* out, const char* s) {
  while (*s) *out++ = *s++;
  *out = 0;
  return out;
}

static char* append_number(char* out, int value) {
  if (value >= 10) out = append_number(out, value / 10);
  *out++ = (char)('0' + value % 10);
  *out = 0;
  return out;
}

static void text(int x, int y, int w, const char* s, int font, int align, int flags) {
  if (*s) dsn_text_box(x, y, w, dsn_line_height(font), s, dsn__len(s), font, align, 1, flags);
}

static void button_hints(const char* labels) { dsn_button_hints(labels, dsn__len(labels)); }

// ---- the board ----

static int in_same_unit(int a, int b) {
  return a / 9 == b / 9 || a % 9 == b % 9 || (a / 27 == b / 27 && a % 9 / 3 == b % 9 / 3);
}

// Whether another cell of the same row, column or box already holds the digit.
static int is_taken(int cell, int digit) {
  for (int i = 0; i < 81; i++)
    if (i != cell && game.value[i] == digit && in_same_unit(i, cell)) return 1;
  return 0;
}

static int is_marked(int cell) {
  const int digit = game.value[cell];
  return digit && !game.given[cell] && ((checked && digit != game.solution[cell]) || is_taken(cell, digit));
}

static int count_digit(int digit) {
  int n = 0;
  for (int i = 0; i < 81; i++) n += game.value[i] == digit;
  return n;
}

static int is_solved(void) {
  for (int i = 0; i < 81; i++)
    if (game.value[i] != game.solution[i]) return 0;
  return 1;
}

// ---- saving ----

static unsigned save_sum(void) {
  const unsigned char* bytes = (const unsigned char*)&game;
  unsigned sum = 2166136261u;
  for (unsigned i = 0; i < __builtin_offsetof(__typeof__(game), sum); i++) sum = (sum ^ bytes[i]) * 16777619u;
  return sum;
}

static void save_game(void) {
  char path[256];
  const int n = dsn_config_path("save.bin", path, sizeof path);
  game.sum = save_sum();
  if (n < 0 || dsn_fs_write(path, n, &game, sizeof game) < 0) message = "Could not save to the SD card";
}

static int load_game(void) {
  char path[256];
  const int n = dsn_config_path("save.bin", path, sizeof path);
  if (n > 0 && dsn_fs_read(path, n, &game, sizeof game) == (int)sizeof game && game.version == SAVE_VERSION &&
      game.sum == save_sum())
    return 1;
  game.version = 0;  // no game
  return 0;
}

// ---- playing ----

static void shuffle(unsigned char* list, int count) {
  for (int i = count - 1; i > 0; i--) {
    const int j = (int)(dsn_random() % (unsigned)(i + 1));
    const unsigned char t = list[i];
    list[i] = list[j];
    list[j] = t;
  }
}

// An order of the nine rows (or columns) that keeps each band of three together.
static void shuffle_lines(unsigned char* lines) {
  unsigned char bands[3] = {0, 1, 2};
  shuffle(bands, 3);
  for (int band = 0; band < 3; band++) {
    unsigned char* three = lines + 3 * band;
    for (int i = 0; i < 3; i++) three[i] = (unsigned char)(3 * bands[band] + i);
    shuffle(three, 3);
  }
}

static void new_game(int level) {
  int base = (int)(dsn_random() % PUZZLES_PER_LEVEL);
  if (game.version && game.level == level && game.base == base) base = (base + 1) % PUZZLES_PER_LEVEL;
  const unsigned char* puzzle = puzzles[level][base];

  // Renaming the digits, moving lines within their bands and turning the board
  // over its diagonal keep a puzzle valid, and exactly as hard.
  unsigned char digits[9], rows[9], cols[9];
  for (int i = 0; i < 9; i++) digits[i] = (unsigned char)(i + 1);
  shuffle(digits, 9);
  shuffle_lines(rows);
  shuffle_lines(cols);
  const int turned = dsn_random() & 1;

  game = (__typeof__(game)){.version = SAVE_VERSION};
  game.level = (unsigned char)level;
  game.base = (unsigned char)base;
  game.cell = 40;
  for (int i = 0; i < 81; i++) {
    const int row = rows[i / 9], col = cols[i % 9], from = turned ? col * 9 + row : row * 9 + col;
    game.solution[i] = digits[(puzzle[from / 2] >> (from % 2 * 4) & 15) - 1];
    game.given[i] = puzzle[41 + from / 8] >> from % 8 & 1;
    game.value[i] = game.given[i] ? game.solution[i] : 0;
  }
  checked = 0;
  message = "";
  save_game();
}

static void change_cell(int cell, int value, int notes) {
  if (game.undoCount == UNDO_STEPS) {
    for (int i = 1; i < UNDO_STEPS; i++) game.undo[i - 1] = game.undo[i];
    game.undoCount--;
  }
  game.undo[game.undoCount++] = (struct undo_step){(unsigned char)cell, game.value[cell], game.notes[cell]};
  game.value[cell] = (unsigned char)value;
  game.notes[cell] = (unsigned short)notes;
  checked = 0;
  save_game();
}

static void undo(void) {
  if (!game.undoCount) {
    message = "Nothing to undo";
    return;
  }
  const struct undo_step step = game.undo[--game.undoCount];
  game.cell = step.cell;
  game.value[step.cell] = step.value;
  game.notes[step.cell] = step.notes;
  checked = 0;
  save_game();
}

static void restart(void) {
  for (int i = 0; i < 81; i++) {
    if (!game.given[i]) game.value[i] = 0;
    game.notes[i] = 0;
  }
  game.undoCount = game.hints = 0;
  checked = 0;
  save_game();
}

static void hint(void) {
  const int cell = game.cell;
  if (game.value[cell] == game.solution[cell]) {
    message = "This square is already right";
    return;
  }
  if (game.hints < 99) game.hints++;
  change_cell(cell, game.solution[cell], 0);
}

static void check(void) {
  int wrong = 0;
  for (int i = 0; i < 81; i++) wrong += game.value[i] && game.value[i] != game.solution[i];
  static char line[40];
  checked = 1;
  if (!wrong) {
    message = "No mistakes so far";
    return;
  }
  append(append_number(line, wrong), wrong == 1 ? " number is wrong" : " numbers are wrong");
  message = line;
}

// ---- drawing ----

// Rows of a 5x7 digit, the leftmost dot in bit 4.
static const unsigned char noteFont[9][7] = {
    {4, 12, 4, 4, 4, 4, 14},  {14, 17, 1, 2, 4, 8, 31},     {31, 2, 4, 2, 1, 17, 14},
    {2, 6, 10, 18, 31, 2, 2}, {31, 16, 30, 1, 1, 17, 14},   {6, 8, 16, 30, 17, 17, 14},
    {31, 1, 2, 4, 8, 8, 8},   {14, 17, 17, 14, 17, 17, 14}, {14, 17, 17, 15, 1, 2, 12},
};

static void draw_note(int x, int y, int digit, int color) {
  for (int row = 0; row < 7; row++)
    for (int col = 0; col < 5; col++)
      if (noteFont[digit - 1][row] >> (4 - col) & 1) dsn_fill(x + 2 * col, y + 2 * row, 2, 2, color);
}

static void draw_cell(int cell, int picking) {
  const int x = gridX + cell % 9 * cellSize, y = gridY + cell / 9 * cellSize;
  const int digit = game.value[cell], chosen = cell == game.cell, inverted = chosen && !picking;
  const int color = inverted ? DSN_WHITE : DSN_BLACK;
  if (inverted)
    dsn_fill(x, y, cellSize, cellSize, DSN_BLACK);
  else if (digit && !chosen && digit == game.value[game.cell])
    dsn_fill(x, y, cellSize, cellSize, DSN_LIGHT_GRAY);

  if (digit) {
    const char s[2] = {(char)('0' + digit), 0};
    text(x, y + (cellSize - titleH) / 2, cellSize, s, DSN_FONT_TITLE, DSN_ALIGN_CENTER,
         (game.given[cell] ? DSN_TEXT_BOLD : 0) | (inverted ? DSN_TEXT_INVERTED : 0));
    // A dot under the numbers the player wrote tells them from the puzzle's.
    if (!game.given[cell]) dsn_fill(x + cellSize / 2 - 6, y + cellSize - 8, 12, 2, color);
  } else {
    const int third = (cellSize - 4) / 3;
    for (int d = 1; d <= 9; d++)
      // Notes that a placed number has ruled out are kept, but not shown.
      if (game.notes[cell] >> (d - 1) & 1 && !is_taken(cell, d))
        draw_note(x + 2 + (d - 1) % 3 * third + (third - NOTE_W) / 2,
                  y + 2 + (d - 1) / 3 * third + (third - NOTE_H) / 2, d, color);
  }
  if (is_marked(cell)) dsn_triangle(x + cellSize - 16, y + 3, x + cellSize - 3, y + 3, x + cellSize - 3, y + 16, color);
  if (chosen && picking) dsn_stroke(x + 2, y + 2, cellSize - 3, cellSize - 3, DSN_BLACK, 4, 0, 0);
}

static void draw_key(int index, int x, int y, int w, int h, const char* label, const char* below, int on) {
  if (on)
    dsn_fill_round(x, y, w, h, DSN_BLACK, RADIUS, DSN_CORNERS_ALL);
  else
    dsn_stroke(x, y, w, h, DSN_BLACK, 1, RADIUS, DSN_CORNERS_ALL);
  const int flags = on ? DSN_TEXT_INVERTED : 0, digit = index < 9;
  const int font = digit ? DSN_FONT_TITLE : DSN_FONT_BODY, lineH = digit ? titleH : bodyH;
  const int top = y + (h - lineH - (below ? smallH : 0)) / 2;
  text(x, top, w, label, font, DSN_ALIGN_CENTER, flags | DSN_TEXT_BOLD);
  if (below) text(x, top + lineH, w, below, DSN_FONT_SMALL, DSN_ALIGN_CENTER, flags);
}

// Two rows of keys. The digits show how many of them are still to be placed.
static void draw_keys(int y, int picking) {
  const int w = W - 2 * SIDE, digitH = titleH + smallH + 10, actionH = bodyH + 18;
  for (int i = 0; i < 9; i++) {
    const int left = SIDE + i * (w + KEY_GAP) / 9, right = SIDE + (i + 1) * (w + KEY_GAP) / 9 - KEY_GAP;
    const char label[2] = {(char)('1' + i), 0};
    char below[4] = "-";
    const int missing = 9 - count_digit(i + 1);
    if (missing > 0) append_number(below, missing);
    draw_key(i, left, y, right - left, digitH, label, below, picking && key == i);
  }
  y += digitH + KEY_GAP;
  const char* const labels[3] = {"Erase", "Undo", game.noteMode ? "Notes: On" : "Notes: Off"};
  for (int i = 0; i < 3; i++) {
    const int left = SIDE + i * (w + KEY_GAP) / 3, right = SIDE + (i + 1) * (w + KEY_GAP) / 3 - KEY_GAP;
    draw_key(KEY_ERASE + i, left, y, right - left, actionH, labels[i], 0, picking && key == KEY_ERASE + i);
  }
}

static void draw_heading(const char* title, const char* detail) {
  text(SIDE, TOP, W / 2, title, DSN_FONT_TITLE, DSN_ALIGN_LEFT, DSN_TEXT_BOLD);
  text(W / 2, TOP + titleH - bodyH, W / 2 - SIDE, detail, DSN_FONT_BODY, DSN_ALIGN_RIGHT, 0);
}

static void draw_game(int picking) {
  char detail[24];
  char* end = append(detail, levelNames[game.level]);
  if (game.hints) append(append_number(append(end, ", "), game.hints), game.hints == 1 ? " hint" : " hints");

  dsn_clear();
  draw_heading("Sudoku", detail);
  for (int i = 0; i < 81; i++) draw_cell(i, picking);
  for (int i = 0; i <= 9; i++) {
    const int thick = i % 3 ? 1 : 3, at = i * cellSize - thick / 2, size = 9 * cellSize;
    dsn_fill(gridX - 1, gridY + at, size + 3, thick, DSN_BLACK);
    dsn_fill(gridX + at, gridY - 1, thick, size + 3, DSN_BLACK);
  }
  const int y = gridY + 9 * cellSize + 8;
  text(SIDE, y, W - 2 * SIDE, message, DSN_FONT_BODY, DSN_ALIGN_CENTER, 0);
  draw_keys(y + bodyH + 8, picking);
  button_hints(picking ? "Back\nSelect\nLeft\nRight" : "Menu\nEnter\nLeft\nRight");
  dsn_refresh();
}

// A list of choices. Returns the one picked, or -1 for Back.
static int run_list(const char* title, const char* detail, const char* const* labels, int count) {
  const int rowH = titleH + 26;
  int selected = 0;
  for (;;) {
    dsn_clear();
    draw_heading(title, "");
    text(SIDE, TOP + titleH + 6, W - 2 * SIDE, detail, DSN_FONT_BODY, DSN_ALIGN_LEFT, 0);
    for (int i = 0; i < count; i++) {
      const int y = TOP + titleH + bodyH + 24 + i * (rowH + 8), on = i == selected;
      if (on) dsn_fill_round(SIDE, y, W - 2 * SIDE, rowH, DSN_BLACK, RADIUS, DSN_CORNERS_ALL);
      text(SIDE + 16, y + (rowH - titleH) / 2, W - 2 * SIDE - 32, labels[i], DSN_FONT_TITLE, DSN_ALIGN_LEFT,
           on ? DSN_TEXT_INVERTED : 0);
    }
    button_hints("Back\nSelect\nUp\nDown");
    dsn_refresh();
    for (int waiting = 1; waiting;) {
      waiting = 0;
      switch (DSN_EV_TYPE(dsn_wait_event())) {
        case DSN_EV_BACK:
          return -1;
        case DSN_EV_CONFIRM:
          return selected;
        case DSN_EV_PREV:
          selected = (selected + count - 1) % count;
          break;
        case DSN_EV_NEXT:
          selected = (selected + 1) % count;
          break;
        default:
          waiting = 1;
      }
    }
  }
}

// ---- screens ----

// Returns 0 when the player went back without starting a game.
static int choose_level(const char* title, const char* detail) {
  const int level = run_list(title, detail, levelNames, LEVELS);
  if (level < 0) return 0;
  new_game(level);
  return 1;
}

static void run_menu(void) {
  enum { RESUME, HINT, CHECK, RESTART, NEW_GAME, EXIT, COUNT };
  static const char* const labels[COUNT] = {
      "Resume", "Hint for this square", "Check for mistakes", "Start this puzzle again", "New game", "Exit"};
  static const char* const confirm[2] = {"No, keep playing", "Yes, clear my numbers"};
  switch (run_list("Sudoku", levelNames[game.level], labels, COUNT)) {
    case HINT:
      hint();
      break;
    case CHECK:
      check();
      break;
    case RESTART:
      if (run_list("Start again?", "This clears your numbers and notes.", confirm, 2) == 1) restart();
      break;
    case NEW_GAME:
      choose_level("New game", "This replaces your current puzzle.");
      break;
    case EXIT:
      save_game();  // keeps the cursor too
      dsn_exit(0);
      break;
    default:
      break;
  }
}

// Presses the chosen key. Returns 1 to go back to the grid.
static int press_key(void) {
  const int cell = game.cell, digit = key + 1;
  if (key == KEY_UNDO) {
    undo();
    return 0;
  }
  if (key == KEY_NOTES) {
    game.noteMode = !game.noteMode;
    key = 0;
    return 0;
  }
  if (game.given[cell]) {
    message = "This number is part of the puzzle";
    return 1;
  }
  if (key == KEY_ERASE) {
    if (game.value[cell] || game.notes[cell]) change_cell(cell, 0, 0);
    return 1;
  }
  if (!game.noteMode) {
    if (game.value[cell] != digit) change_cell(cell, digit, 0);
    return 1;
  }
  if (game.value[cell]) {
    message = "Erase the number to add notes";
  } else if (is_taken(cell, digit)) {
    message = "Already in this row, column or box";
  } else {
    change_cell(cell, 0, game.notes[cell] ^ 1 << key);
  }
  return 0;
}

static void run_keys(void) {
  if (key > 8) key = 0;
  for (;;) {
    draw_game(1);
    message = "";
    const unsigned event = dsn_wait_event();
    const int type = DSN_EV_TYPE(event), step = type == DSN_EV_NEXT ? 1 : -1;
    if (type == DSN_EV_BACK) return;
    if (type == DSN_EV_CONFIRM) {
      if (press_key()) return;
    } else if (type == DSN_EV_PREV || type == DSN_EV_NEXT) {
      if (!(event & DSN_EV_SIDEWAYS))  // the side buttons change rows
        key = key < 9 ? KEY_ERASE + key / 3 : (key - KEY_ERASE) * 3 + 1;
      else if (key < 9)
        key = (key + step + 9) % 9;
      else
        key = KEY_ERASE + (key - KEY_ERASE + step + 3) % 3;
    }
  }
}

static void move_cursor(int down, int step) {
  const int row = game.cell / 9, col = game.cell % 9;
  game.cell = (unsigned char)(down ? (row + step + 9) % 9 * 9 + col : row * 9 + (col + step + 9) % 9);
}

int main(void) {
  dsn_device_info device;
  dsn_device(&device, sizeof device);
  W = device.width, H = device.height, hintH = device.hint_height;
  smallH = dsn_line_height(DSN_FONT_SMALL);
  bodyH = dsn_line_height(DSN_FONT_BODY);
  titleH = dsn_line_height(DSN_FONT_TITLE);
  gridY = TOP + titleH + 12;
  // The grid takes what the keys, the message and the button hints leave.
  const int below = bodyH + titleH + smallH + bodyH + KEY_GAP + 52 + hintH;
  cellSize = (W - 2 * SIDE) / 9;
  if (cellSize > (H - gridY - below) / 9) cellSize = (H - gridY - below) / 9;
  gridX = (W - 9 * cellSize) / 2;

  if (!load_game() && !choose_level("Sudoku", "Choose a level")) return 0;
  for (;;) {
    if (is_solved()) {
      char line[48] = "You used no hints.";
      if (game.hints)
        append(append_number(append(line, "You used "), game.hints), game.hints == 1 ? " hint." : " hints.");
      message = "Solved! Press any button";
      draw_game(0);
      dsn_wait_event();
      message = "";
      if (!choose_level("Solved!", line)) return 0;
      continue;
    }
    draw_game(0);
    message = "";
    const unsigned event = dsn_wait_event();
    switch (DSN_EV_TYPE(event)) {
      case DSN_EV_BACK:
        run_menu();
        break;
      case DSN_EV_CONFIRM:
        run_keys();
        break;
      case DSN_EV_PREV:
        move_cursor(!(event & DSN_EV_SIDEWAYS), -1);
        break;
      case DSN_EV_NEXT:
        move_cursor(!(event & DSN_EV_SIDEWAYS), 1);
        break;
      default:
        break;
    }
  }
}
