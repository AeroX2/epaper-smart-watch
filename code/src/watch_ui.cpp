#include "watch_ui.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

namespace {

constexpr const char* WEEKDAYS[] = {
    "SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT",
};

constexpr const char* MONTHS[] = {
    "JAN", "FEB", "MAR", "APR", "MAY", "JUN",
    "JUL", "AUG", "SEP", "OCT", "NOV", "DEC",
};

uint8_t clampPercent(int32_t value) {
  if (value < 0) {
    return 0;
  }
  if (value > 100) {
    return 100;
  }
  return static_cast<uint8_t>(value);
}

constexpr const char* SCREEN_LABELS[] = {
    "CLOCK", "MESSAGES", "TIMER", "ALARMS", "MUSIC",
    "ACTIVITY", "FIND PHONE", "CAMERA", "SETTINGS",
};

constexpr WatchIcon SCREEN_ICONS[] = {
    WatchIcon::Notifications, WatchIcon::Notifications, WatchIcon::Timer,
    WatchIcon::Alarms,        WatchIcon::Music,         WatchIcon::Activity,
    WatchIcon::Phone,         WatchIcon::Camera,        WatchIcon::Settings,
};
static_assert(sizeof(SCREEN_LABELS) / sizeof(SCREEN_LABELS[0]) ==
                  static_cast<size_t>(WatchScreen::Count),
              "one launcher label per screen");
static_assert(sizeof(SCREEN_ICONS) / sizeof(SCREEN_ICONS[0]) ==
                  static_cast<size_t>(WatchScreen::Count),
              "one launcher icon per screen");

// Settings rows, in list order. The list scrolls: SETTING_VISIBLE rows are
// shown at the normal text size and the window follows the selection.
enum SettingRow : uint8_t {
  SETTING_BLUETOOTH,
  SETTING_QUIET,
  SETTING_LED_RING,
  SETTING_VIBRATION,
  SETTING_ALERT_TONE,
  SETTING_SECURE_LINK,
  SETTING_FORGET_PHONE,
  SETTING_COUNT,
};
constexpr uint8_t SETTING_VISIBLE = 5;

constexpr const char* TONE_NAMES[] = {
    "NONE", "CHIRP", "DOUBLE", "RISE", "FALL", "TRIPLE",
};
constexpr uint8_t TONE_NAME_COUNT = 6;

struct LocalTime {
  uint32_t day_index;
  uint8_t hour;
  uint8_t minute;
  uint8_t weekday;
};

LocalTime localTime(uint32_t local_epoch) {
  LocalTime value{};
  value.day_index = local_epoch / 86400UL;
  const uint32_t seconds = local_epoch % 86400UL;
  value.hour = static_cast<uint8_t>(seconds / 3600);
  value.minute = static_cast<uint8_t>((seconds / 60) % 60);
  value.weekday = static_cast<uint8_t>((value.day_index + 4) % 7);
  return value;
}

// Phone UTC epoch -> local epoch using the offset from the last TIME message.
uint32_t utcToLocal(uint32_t utc, int32_t offset) {
  const int64_t local = static_cast<int64_t>(utc) + offset;
  return local < 0 ? 0 : static_cast<uint32_t>(local);
}

// Mountain lake clock face. These mirror the L block of the "Mountain lake"
// face in tools/face_sim: tune them there, then copy the numbers here.
namespace lake {
constexpr int16_t BATTERY_Y = 5;
constexpr int16_t BATTERY_WIDTH = 28;
constexpr int16_t BATTERY_HEIGHT = 13;
constexpr int16_t DATE_TOP = 21;   // row where the date's capitals start
constexpr int16_t TIME_TOP = 34;   // row where the time's digits start
constexpr int16_t COLON_WIDTH = 17;   // space between hours and minutes
constexpr int16_t COLON_RADIUS = 5;
constexpr int16_t COLON_SPREAD = 12;  // digit middle to each dot's centre
constexpr int16_t EVENT_TOP = 97;  // row where the event's capitals start
constexpr int16_t EVENT_LINE_HEIGHT = 17;  // a second line, if needed
constexpr int16_t EVENT_INSET = 16;  // narrower than the panel allows
constexpr int16_t SKY_TOP = 124;   // first row of the dusk and dawn bands
constexpr int16_t SHORE_Y = 178;   // waterline
constexpr float REFLECTION = 0.6f;  // mirrored mountains, fraction as tall
// The sun and moon ride one arc whatever the text says. Its top clears a
// two-line event. ARC_POWER below 1 flattens the top (a quick climb, then
// level), which keeps the disc above the peaks: with these numbers at least
// 30% of it shows at every minute of the day.
constexpr int16_t SUN_RADIUS = 9;
constexpr float ARC_HEIGHT = 35;
constexpr float ARC_POWER = 0.45f;
constexpr float ARC_LEFT = 26;
constexpr float ARC_RIGHT = 214;
constexpr int16_t BANK_Y = 195;    // top of the shore band
constexpr int16_t ROW1_TOP = 198;  // temperature and humidity digits
constexpr int16_t ROW2_TOP = 217;  // daily step count
constexpr int16_t READING_GAP = 8;  // each side of the rule in row 1
constexpr int16_t TWILIGHT_MINUTES = 30;  // each of four dusk / dawn steps

// Mountains as x and rows above the waterline. At most
// MonochromeCanvas::MAX_POLYGON_POINTS (12) points each.
struct Height {
  int16_t x;
  int16_t rows;
};
constexpr Height BACK_PEAK[] = {
    {8, 0},   {32, 5},  {48, 13}, {59, 21}, {67, 28}, {69, 26},
    {73, 27}, {82, 20}, {95, 12}, {111, 4}, {132, 0},
};
constexpr Height FRONT_PEAK[] = {
    {68, 0},   {100, 7},  {122, 17}, {138, 29}, {147, 38}, {151, 35},
    {156, 37}, {168, 28}, {186, 16}, {207, 6},  {236, 0},
};
// Snow covers the top 42% of each peak, down to a ragged line worked out
// one column at a time. The seeds give the two peaks different edges.
constexpr float SNOW_COVER = 0.42f;
constexpr int16_t BACK_SNOW_SEED = 11;
constexpr int16_t FRONT_SNOW_SEED = 29;

// Height of a ridge in rows at column x, between its outline's points.
float ridgeAt(const Height* rock, uint8_t count, int16_t x) {
  for (uint8_t i = 0; i + 1 < count; ++i) {
    if (x >= rock[i].x && x <= rock[i + 1].x) {
      return rock[i].rows + static_cast<float>(rock[i + 1].rows - rock[i].rows) *
                                (x - rock[i].x) / (rock[i + 1].x - rock[i].x);
    }
  }
  return 0.0f;
}

// A triangle wave from -1 to 1, one cycle per unit.
float triangle(float value) {
  return 4.0f * fabsf(value - floorf(value) - 0.5f) - 1.0f;
}

constexpr int16_t STARS[][2] = {
    {22, 70},   {16, 100},  {14, 112},  {215, 64},  {224, 96},  {222, 112},
    {60, 120},  {100, 122}, {176, 120}, {36, 128},  {222, 126}, {18, 140},
    {130, 118}, {208, 142}, {46, 146},  {196, 150},
};
constexpr int16_t BIG_STARS[][2] = {{26, 86}, {214, 82}, {44, 120}, {186, 124}};
// x, rows below the waterline, length
constexpr int16_t RIPPLES[][3] = {
    {28, 6, 14}, {60, 12, 12}, {126, 13, 16}, {176, 10, 10}, {80, 8, 8},
};
// x at the shore, lean, height
constexpr int16_t REEDS[][3] = {
    {30, -3, 17}, {35, 1, 21}, {40, 4, 15}, {206, -2, 17}, {212, 3, 14},
};
}  // namespace lake

// Time-of-day step for the lake clock: 0 day, 1-2 light dusk/dawn,
// 3-4 dark dusk/dawn, 5 night. Steps >= 3 invert the face (white on black).
uint8_t lakeTwilightStep(const WatchUiModel& model) {
  const int16_t now = static_cast<int16_t>(model.hour * 60 + model.minute);
  const int16_t rise = model.sunrise_minutes;
  const int16_t set = model.sunset_minutes;
  const int16_t T = lake::TWILIGHT_MINUTES;
  if (now < rise) {
    const int16_t before = rise - now;
    return before > 3 * T ? 5 : before > 2 * T ? 4 : before > T ? 3 : 2;
  }
  if (now < rise + T) {
    return 1;
  }
  const int16_t after = now - set;
  return after >= 3 * T   ? 5
         : after >= 2 * T ? 4
         : after >= T     ? 3
         : after >= 0     ? 2
         : after >= -T    ? 1
                          : 0;
}

// Notification pop-up layout (code/tools/face_sim, "Notification pop-up").
// Text is placed by the row where its capitals start, and every line is only
// as wide as the round panel allows at its height.
namespace peek {
constexpr int16_t APP_TOP = 22;
constexpr int16_t TITLE_TOP = 44;  // highest row the title may start on
constexpr uint8_t TITLE_LINES = 2;
constexpr int16_t TITLE_LINE_HEIGHT = 22;
constexpr int16_t GAP_AFTER_TITLE = 10;
constexpr int16_t BODY_LINE_HEIGHT = 25;
constexpr int16_t BOTTOM = 216;  // nothing is drawn below this row
// The Messages card reserves the space below this for its DISMISS footer.
constexpr int16_t CARD_BOTTOM = 206;
constexpr int16_t MARGIN = 6;    // kept clear of the round edge
constexpr float RADIUS = 118.0f;
constexpr uint8_t MAX_LINES = 8;

struct Line {
  const BitmapFont* font;
  int16_t top;
  bool cut;
  char text[64];
};
struct Layout {
  Line lines[MAX_LINES];
  uint8_t count;
};

// Shared across all screens (only one screen renders at a time).
Layout scratch_a;
Layout scratch_b;

const BitmapGlyph& glyphOf(const BitmapFont& font, char value) {
  uint8_t character = static_cast<uint8_t>(value);
  if (character < font.first_character || character > font.last_character) {
    character = (font.first_character <= '?' && '?' <= font.last_character)
                    ? '?'
                    : font.first_character;
  }
  return font.glyphs[character - font.first_character];
}

const BitmapGlyph& capGlyph(const BitmapFont& font) {
  const char sample =
      (font.first_character <= 'H' && 'H' <= font.last_character) ? 'H' : '0';
  return glyphOf(font, sample);
}

int16_t capHeight(const BitmapFont& font) {
  return capGlyph(font).height;
}

// Distance from the y passed to fontText to the top of the capitals (or digits
// for numeral-only fonts).
int16_t capOffset(const BitmapFont& font) {
  return static_cast<int16_t>(font.ascent + capGlyph(font).y_offset);
}

int16_t spanWidth(const BitmapFont& font, const char* value, size_t length) {
  int16_t width = 0;
  for (size_t i = 0; i < length && value[i] != '\0'; ++i) {
    width += glyphOf(font, value[i]).x_advance;
  }
  return width;
}

// The widest a line can be when it spans rows top..top+height.
int16_t chord(int16_t top, int16_t height) {
  const float far = fmaxf(fabsf(top - 120.0f), fabsf(top + height - 120.0f));
  if (far >= RADIUS) {
    return 0;
  }
  return static_cast<int16_t>(floorf(2.0f * sqrtf(RADIUS * RADIUS - far * far))) -
         2 * MARGIN;
}

// Word wraps text into out, starting at row start. Words break after a
// hyphen when that part fits; the last line is cut with "...". inset makes
// every line that much narrower than the panel allows. Returns the number
// of lines added.
uint8_t wrap(Layout& out, const BitmapFont& font, const char* text,
             int16_t start, int16_t line_height, uint8_t max_lines,
             int16_t cap_extra, int16_t inset = 0) {
  const int16_t cap = capHeight(font);
  const int16_t dots = spanWidth(font, "...", 3);
  const char* cursor = text;
  uint8_t used = 0;
  while (used < max_lines && out.count < MAX_LINES) {
    while (*cursor == ' ') {
      ++cursor;
    }
    if (*cursor == '\0') {
      break;
    }
    const int16_t top = static_cast<int16_t>(start + used * line_height);
    const int16_t width = static_cast<int16_t>(
        chord(top, static_cast<int16_t>(cap + cap_extra)) - inset);
    Line& line = out.lines[out.count];
    line.font = &font;
    line.top = top;
    line.cut = false;
    const char* line_start = cursor;
    size_t take = 0;
    if (used + 1 == max_lines) {
      const size_t length = strlen(cursor);
      take = length;
      if (spanWidth(font, cursor, length) > width) {
        while (take > 0 && spanWidth(font, cursor, take) + dots > width) {
          --take;
        }
        line.cut = true;
      }
      while (take > 0 && cursor[take - 1] == ' ') {
        --take;
      }
      cursor += length;
    } else {
      size_t end = 0;
      for (;;) {
        size_t word = end;
        while (cursor[word] == ' ') {
          ++word;
        }
        if (cursor[word] == '\0') {
          break;
        }
        size_t word_end = word;
        while (cursor[word_end] != '\0' && cursor[word_end] != ' ') {
          ++word_end;
        }
        if (spanWidth(font, cursor, word_end) <= width) {
          end = word_end;
          continue;
        }
        size_t hyphen = 0;
        for (size_t i = word + 1; i + 1 < word_end; ++i) {
          if (cursor[i] == '-') {
            hyphen = i;
          }
        }
        if (hyphen != 0 && spanWidth(font, cursor, hyphen + 1) <= width) {
          end = hyphen + 1;
        } else if (end == 0) {
          // One word wider than the line: break it.
          end = word_end;
          while (end > word + 1 && spanWidth(font, cursor, end) > width) {
            --end;
          }
        }
        break;
      }
      take = end;
      cursor += end;
    }
    if (take > sizeof(line.text) - 4) {
      take = sizeof(line.text) - 4;
    }
    memcpy(line.text, line_start, take);
    line.text[take] = '\0';
    if (line.cut) {
      strcat(line.text, "...");
    }
    ++out.count;
    ++used;
  }
  return used;
}

// Lays the title and body out with the title's first line at row start and
// nothing below row bottom.
void layout(Layout& out, const WatchNotification& notification,
            int16_t start, int16_t bottom) {
  out.count = 0;
  int16_t next = start;
  const BitmapFont& title_font = WatchAssets::Bold22;
  const BitmapFont& body_font = WatchAssets::Ui20;
  if (notification.title[0] != '\0') {
    const uint8_t used = wrap(out, title_font, notification.title, start,
                              TITLE_LINE_HEIGHT, TITLE_LINES, 4);
    if (used > 0) {
      next = static_cast<int16_t>(start + (used - 1) * TITLE_LINE_HEIGHT +
                                  capHeight(title_font) + GAP_AFTER_TITLE);
    }
  }
  int16_t body_lines =
      static_cast<int16_t>((bottom - next - capHeight(body_font)) /
                               BODY_LINE_HEIGHT + 1);
  if (body_lines < 1) {
    body_lines = 1;
  }
  wrap(out, body_font, notification.text, next, BODY_LINE_HEIGHT,
       static_cast<uint8_t>(body_lines), 5);
}

int16_t bottomOf(const Layout& layout) {
  int16_t bottom = TITLE_TOP;
  for (uint8_t i = 0; i < layout.count; ++i) {
    const Line& line = layout.lines[i];
    const int16_t line_bottom =
        static_cast<int16_t>(line.top + capHeight(*line.font));
    if (i == 0 || line_bottom > bottom) {
      bottom = line_bottom;
    }
  }
  return bottom;
}

uint8_t cutCount(const Layout& layout) {
  uint8_t cuts = 0;
  for (uint8_t i = 0; i < layout.count; ++i) {
    cuts += layout.lines[i].cut ? 1 : 0;
  }
  return cuts;
}
}  // namespace peek

}  // namespace

void MonochromeCanvas::clear(bool black) {
  memset(pixels_, black ? 0xFF : 0x00, sizeof(pixels_));
}

bool MonochromeCanvas::insidePanel(int16_t x, int16_t y) {
  if (x < 0 || x >= WIDTH || y < 0 || y >= HEIGHT) {
    return false;
  }
  const int32_t dx = static_cast<int32_t>(x) * 2 - (WIDTH - 1);
  const int32_t dy = static_cast<int32_t>(y) * 2 - (HEIGHT - 1);
  constexpr int32_t diameter = 236;
  return dx * dx + dy * dy <= diameter * diameter;
}

void MonochromeCanvas::pixel(int16_t x, int16_t y, bool black) {
  if (!insidePanel(x, y)) {
    return;
  }
  uint8_t& packed = pixels_[static_cast<size_t>(y) * STRIDE + x / 8];
  const uint8_t mask = static_cast<uint8_t>(0x80U >> (x & 7));
  if (black) {
    packed |= mask;
  } else {
    packed &= static_cast<uint8_t>(~mask);
  }
}

void MonochromeCanvas::line(int16_t x0, int16_t y0, int16_t x1, int16_t y1,
                            bool black) {
  const int16_t dx = abs(x1 - x0);
  const int16_t sx = x0 < x1 ? 1 : -1;
  const int16_t dy = -abs(y1 - y0);
  const int16_t sy = y0 < y1 ? 1 : -1;
  int16_t error = dx + dy;
  while (true) {
    pixel(x0, y0, black);
    if (x0 == x1 && y0 == y1) {
      break;
    }
    const int16_t twice_error = static_cast<int16_t>(2 * error);
    if (twice_error >= dy) {
      error += dy;
      x0 += sx;
    }
    if (twice_error <= dx) {
      error += dx;
      y0 += sy;
    }
  }
}

void MonochromeCanvas::rect(int16_t x, int16_t y, int16_t width,
                            int16_t height, bool black) {
  if (width <= 0 || height <= 0) {
    return;
  }
  line(x, y, x + width - 1, y, black);
  line(x, y + height - 1, x + width - 1, y + height - 1, black);
  line(x, y, x, y + height - 1, black);
  line(x + width - 1, y, x + width - 1, y + height - 1, black);
}

void MonochromeCanvas::fillRect(int16_t x, int16_t y, int16_t width,
                                int16_t height, bool black) {
  if (width <= 0 || height <= 0) {
    return;
  }
  for (int16_t row = 0; row < height; ++row) {
    line(x, y + row, x + width - 1, y + row, black);
  }
}

void MonochromeCanvas::fillCircle(int16_t center_x, int16_t center_y,
                                  int16_t radius, bool black) {
  if (radius < 0) {
    return;
  }
  for (int16_t dy = -radius; dy <= radius; ++dy) {
    const int16_t half = static_cast<int16_t>(
        sqrtf(static_cast<float>(radius * radius - dy * dy)));
    line(center_x - half, center_y + dy, center_x + half, center_y + dy,
         black);
  }
}

bool MonochromeCanvas::shadeAt(Shade shade, int16_t x, int16_t y) {
  switch (shade) {
    case Shade::White:
      return false;
    case Shade::Dither12:
      return ((x & 3) == 0 && (y & 3) == 0) || ((x & 3) == 2 && (y & 3) == 2);
    case Shade::Dither25:
      return (x & 1) == 0 && (y & 1) == 0;
    case Shade::Dither50:
      return ((x + y) & 1) == 0;
    case Shade::Dither75:
      return !((x & 1) == 0 && (y & 1) == 0);
    case Shade::Rows2:
      return (y & 1) == 0;
    case Shade::Rows3:
      return y % 3 == 0;
    case Shade::Rows3Inverse:
      return y % 3 != 0;
    case Shade::Black:
    default:
      return true;
  }
}

// Shaded fills are backgrounds, so like clear() they run to the edge of the
// framebuffer rather than stopping at the 236 px circle pixel() keeps to.
// Otherwise a fill that reaches the rim leaves a sliver of the cleared
// colour where the glass shows a little more than that circle.
void MonochromeCanvas::backgroundPixel(int16_t x, int16_t y, bool black) {
  if (x < 0 || x >= WIDTH || y < 0 || y >= HEIGHT) {
    return;
  }
  uint8_t& packed = pixels_[static_cast<size_t>(y) * STRIDE + x / 8];
  const uint8_t mask = static_cast<uint8_t>(0x80U >> (x & 7));
  if (black) {
    packed |= mask;
  } else {
    packed &= static_cast<uint8_t>(~mask);
  }
}

void MonochromeCanvas::shadeRect(int16_t x, int16_t y, int16_t width,
                                 int16_t height, Shade shade) {
  for (int16_t row = y; row < y + height; ++row) {
    for (int16_t column = x; column < x + width; ++column) {
      backgroundPixel(column, row, shadeAt(shade, column, row));
    }
  }
}

void MonochromeCanvas::fillPolygon(const PolygonPoint* points, uint8_t count,
                                   Shade shade) {
  if (points == nullptr || count < 3 || count > MAX_POLYGON_POINTS) {
    return;
  }
  float top = points[0].y;
  float bottom = points[0].y;
  for (uint8_t i = 1; i < count; ++i) {
    top = fminf(top, points[i].y);
    bottom = fmaxf(bottom, points[i].y);
  }
  const int16_t first_row =
      static_cast<int16_t>(fmaxf(0.0f, floorf(top)));
  const int16_t last_row =
      static_cast<int16_t>(fminf(HEIGHT - 1.0f, ceilf(bottom)));
  for (int16_t y = first_row; y <= last_row; ++y) {
    // Where the middle of this row crosses the polygon's edges.
    const float at = y + 0.5f;
    float crossings[MAX_POLYGON_POINTS];
    uint8_t found = 0;
    for (uint8_t i = 0; i < count; ++i) {
      const PolygonPoint& a = points[i];
      const PolygonPoint& b = points[(i + 1) % count];
      if ((a.y <= at && b.y > at) || (b.y <= at && a.y > at)) {
        crossings[found++] = a.x + (at - a.y) * (b.x - a.x) / (b.y - a.y);
      }
    }
    for (uint8_t i = 1; i < found; ++i) {  // insertion sort, left to right
      const float value = crossings[i];
      int8_t j = static_cast<int8_t>(i) - 1;
      while (j >= 0 && crossings[j] > value) {
        crossings[j + 1] = crossings[j];
        --j;
      }
      crossings[j + 1] = value;
    }
    for (uint8_t i = 0; i + 1 < found; i += 2) {
      const int16_t from = static_cast<int16_t>(
          fmaxf(0.0f, floorf(crossings[i] + 0.5f)));
      const int16_t to = static_cast<int16_t>(
          fminf(static_cast<float>(WIDTH), floorf(crossings[i + 1] + 0.5f)));
      for (int16_t x = from; x < to; ++x) {
        backgroundPixel(x, y, shadeAt(shade, x, y));
      }
    }
  }
}

int16_t MonochromeCanvas::fontTextWidth(const BitmapFont& font,
                                        const char* value) const {
  if (value == nullptr) {
    return 0;
  }
  int16_t width = 0;
  while (*value != '\0') {
    width += peek::glyphOf(font, *value++).x_advance;
  }
  return width;
}

void MonochromeCanvas::fontText(const BitmapFont& font, const char* value,
                                int16_t x, int16_t y, bool black) {
  if (value == nullptr) {
    return;
  }
  const int16_t baseline = y + font.ascent;
  while (*value != '\0') {
    const BitmapGlyph& glyph = peek::glyphOf(font, *value++);
    const uint8_t row_bytes = static_cast<uint8_t>((glyph.width + 7) / 8);
    for (uint8_t row = 0; row < glyph.height; ++row) {
      for (uint8_t column = 0; column < glyph.width; ++column) {
        const size_t byte_index = glyph.bitmap_offset +
                                  static_cast<size_t>(row) * row_bytes +
                                  column / 8;
        if ((font.bitmap[byte_index] & (0x80U >> (column & 7))) != 0) {
          pixel(x + glyph.x_offset + column,
                baseline + glyph.y_offset + row, black);
        }
      }
    }
    x += glyph.x_advance;
  }
}

void MonochromeCanvas::centeredFontText(const BitmapFont& font,
                                        const char* value, int16_t center_x,
                                        int16_t y, bool black) {
  fontText(font, value, center_x - fontTextWidth(font, value) / 2, y, black);
}

void MonochromeCanvas::centeredFittedFontText(const BitmapFont& font,
                                              const char* value,
                                              int16_t center_x, int16_t y,
                                              int16_t max_width, bool black) {
  if (value == nullptr || max_width <= 0) {
    return;
  }
  if (fontTextWidth(font, value) <= max_width) {
    centeredFontText(font, value, center_x, y, black);
    return;
  }

  char fitted[48]{};
  size_t length = 0;
  while (value[length] != '\0' && length < sizeof(fitted) - 4) {
    fitted[length] = value[length];
    fitted[length + 1] = '\0';
    char candidate[48]{};
    snprintf(candidate, sizeof(candidate), "%s...", fitted);
    if (fontTextWidth(font, candidate) > max_width) {
      fitted[length] = '\0';
      break;
    }
    ++length;
  }
  while (length > 0 && fitted[length - 1] == ' ') {
    fitted[--length] = '\0';
  }
  strncat(fitted, "...", sizeof(fitted) - strlen(fitted) - 1);
  centeredFontText(font, fitted, center_x, y, black);
}

void MonochromeCanvas::icon(WatchIcon value, int16_t center_x,
                            int16_t center_y, uint8_t size, bool black) {
  if (static_cast<uint8_t>(value) >=
      static_cast<uint8_t>(WatchIcon::Count)) {
    return;
  }
  const BitmapIcon& asset = WatchAssets::icon(value, size);
  const uint8_t* bitmap = WatchAssets::iconBitmap();
  const uint8_t row_bytes = static_cast<uint8_t>((asset.width + 7) / 8);
  const int16_t left = center_x - asset.width / 2;
  const int16_t top = center_y - asset.height / 2;
  for (uint8_t row = 0; row < asset.height; ++row) {
    for (uint8_t column = 0; column < asset.width; ++column) {
      const size_t byte_index = asset.bitmap_offset +
                                static_cast<size_t>(row) * row_bytes +
                                column / 8;
      if ((bitmap[byte_index] & (0x80U >> (column & 7))) != 0) {
        pixel(left + column, top + row, black);
      }
    }
  }
}

const uint8_t* MonochromeCanvas::data() const {
  return pixels_;
}

WatchUi::WatchUi() = default;

WatchUiAction WatchUi::previous(WatchUiModel& model) {
  if (!inside_) {
    const uint8_t first = static_cast<uint8_t>(WatchScreen::Notifications);
    const uint8_t last = static_cast<uint8_t>(WatchScreen::Count) - 1;
    const uint8_t current = static_cast<uint8_t>(screen_);
    screen_ = static_cast<WatchScreen>(
        current <= first ? last : current - 1);
    return WatchUiAction::None;
  }
  if (screen_ == WatchScreen::Timer && !model.timer_running) {
    const uint32_t seconds = model.timer_remaining_seconds;
    const uint32_t minutes = seconds / 60;
    if (seconds % 60 != 0 && minutes > 0) {
      model.timer_remaining_seconds = minutes * 60;
    } else {
      model.timer_remaining_seconds = (minutes > 1 ? minutes - 1 : 60) * 60;
    }
    timer_total_seconds_ = model.timer_remaining_seconds;
    return WatchUiAction::TimerChanged;
  }
  if (screen_ == WatchScreen::Music) {
    return WatchUiAction::MediaPrevious;
  }
  if (screen_ == WatchScreen::Camera) {
    model.camera_timer_seconds = model.camera_timer_seconds == 0   ? 10
                                 : model.camera_timer_seconds == 10 ? 3
                                                                    : 0;
    return WatchUiAction::None;
  }
  if (screen_ == WatchScreen::Notifications) {
    if (model.notification_count > 1) {
      notification_index_ = notification_index_ == 0
                                ? model.notification_count - 1
                                : notification_index_ - 1;
    }
    return WatchUiAction::None;
  }
  if (screen_ == WatchScreen::Settings) {
    selected_setting_ = selected_setting_ == 0 ? SETTING_COUNT - 1
                                               : selected_setting_ - 1;
    forget_armed_ = false;
    return WatchUiAction::None;
  }
  return WatchUiAction::None;
}

WatchUiAction WatchUi::next(WatchUiModel& model) {
  if (!inside_) {
    const uint8_t first = static_cast<uint8_t>(WatchScreen::Notifications);
    const uint8_t last = static_cast<uint8_t>(WatchScreen::Count) - 1;
    const uint8_t current = static_cast<uint8_t>(screen_);
    screen_ = static_cast<WatchScreen>(
        current < first || current >= last ? first : current + 1);
    return WatchUiAction::None;
  }
  if (screen_ == WatchScreen::Timer && !model.timer_running) {
    const uint32_t minutes = model.timer_remaining_seconds / 60;
    model.timer_remaining_seconds = (minutes < 60 ? minutes + 1 : 1) * 60;
    timer_total_seconds_ = model.timer_remaining_seconds;
    return WatchUiAction::TimerChanged;
  }
  if (screen_ == WatchScreen::Music) {
    return WatchUiAction::MediaNext;
  }
  if (screen_ == WatchScreen::Camera) {
    // Self-timer: off, 3 s, 10 s.
    model.camera_timer_seconds = model.camera_timer_seconds == 0   ? 3
                                 : model.camera_timer_seconds == 3 ? 10
                                                                   : 0;
    return WatchUiAction::None;
  }
  if (screen_ == WatchScreen::Notifications) {
    if (model.notification_count > 1) {
      notification_index_ = static_cast<uint8_t>(
          (notification_index_ + 1) % model.notification_count);
    }
    return WatchUiAction::None;
  }
  if (screen_ == WatchScreen::Settings) {
    selected_setting_ =
        static_cast<uint8_t>((selected_setting_ + 1) % SETTING_COUNT);
    forget_armed_ = false;
    return WatchUiAction::None;
  }
  return WatchUiAction::None;
}

void WatchUi::home() {
  forget_armed_ = false;
  if (inside_) {
    inside_ = false;
  } else {
    screen_ = WatchScreen::Clock;
  }
}

void WatchUi::showScreen(WatchScreen screen) {
  if (screen < WatchScreen::Count) {
    screen_ = screen;
    inside_ = false;
    forget_armed_ = false;
  }
}

WatchUiAction WatchUi::select(WatchUiModel& model) {
  if (screen_ == WatchScreen::Clock) {
    // Select on the clock face opens the app launcher.
    screen_ = WatchScreen::Notifications;
    inside_ = false;
    return WatchUiAction::None;
  }
  if (!inside_) {
    inside_ = true;
    // Opening Find Phone rings the phone straight away.
    if (screen_ == WatchScreen::FindPhone && !model.find_phone_active) {
      return WatchUiAction::FindPhoneToggle;
    }
    // Opening Camera opens the camera on the phone.
    if (screen_ == WatchScreen::Camera) {
      return WatchUiAction::CameraOpen;
    }
    return WatchUiAction::None;
  }
  switch (screen_) {
    case WatchScreen::FindPhone:
      return WatchUiAction::FindPhoneToggle;
    case WatchScreen::Camera:
      switch (model.camera_state) {
        case CameraState::Ready:
        case CameraState::Saved:
          return WatchUiAction::CameraShutter;
        case CameraState::Opening:
        case CameraState::Countdown:
          return WatchUiAction::None;
        default:
          return WatchUiAction::CameraOpen;  // closed or failed: try again
      }
    case WatchScreen::Notifications:
      // The application removes notificationIndex() and tells the phone.
      return model.notification_count > 0
                 ? WatchUiAction::NotificationDismissed
                 : WatchUiAction::None;
    case WatchScreen::Timer:
      if (!model.timer_running && model.timer_remaining_seconds == 0) {
        model.timer_remaining_seconds = 5 * 60;
        timer_total_seconds_ = model.timer_remaining_seconds;
      } else if (!model.timer_running &&
                 (timer_total_seconds_ == 0 ||
                  model.timer_remaining_seconds > timer_total_seconds_)) {
        timer_total_seconds_ = model.timer_remaining_seconds;
      }
      model.timer_running = !model.timer_running;
      return WatchUiAction::TimerChanged;
    case WatchScreen::Music:
      return WatchUiAction::MediaPlayPause;
    case WatchScreen::Settings:
      if (selected_setting_ != SETTING_FORGET_PHONE) {
        forget_armed_ = false;
      }
      switch (selected_setting_) {
        case SETTING_BLUETOOTH:
          return WatchUiAction::BluetoothToggle;
        case SETTING_QUIET:
          model.quiet_mode = !model.quiet_mode;
          return WatchUiAction::PhoneSettingsChanged;
        case SETTING_LED_RING:
          model.led_ring_on = !model.led_ring_on;
          return WatchUiAction::SettingsChanged;
        case SETTING_VIBRATION:
          model.vibration_on = !model.vibration_on;
          return WatchUiAction::PhoneSettingsChanged;
        case SETTING_ALERT_TONE:
          model.alert_tone =
              static_cast<uint8_t>((model.alert_tone + 1) % TONE_NAME_COUNT);
          return WatchUiAction::AlertToneChanged;
        case SETTING_SECURE_LINK:
          if (!model.secure_link_available) {
            return WatchUiAction::None;
          }
          model.secure_link = !model.secure_link;
          return WatchUiAction::SecureLinkChanged;
        case SETTING_FORGET_PHONE:
          if (!model.phone_bonded) {
            forget_armed_ = false;
            return WatchUiAction::None;
          }
          if (!forget_armed_) {
            forget_armed_ = true;  // a second select confirms
            return WatchUiAction::None;
          }
          forget_armed_ = false;
          return WatchUiAction::ForgetPhone;
        default:
          return WatchUiAction::None;
      }
    default:
      return WatchUiAction::None;
  }
  return WatchUiAction::None;
}

uint16_t WatchUi::view(const WatchUiModel& model) const {
  // Same order as render().
  if (model.alarm_ringing) {
    return model.timer_ringing ? 0x105 : 0x104;
  }
  if (model.call_active && !model.alarm_ringing) {
    return 0x100;
  }
  if (model.ota_screen != OtaScreen::None && !model.alarm_ringing) {
    return static_cast<uint16_t>(0x110 +
                                 static_cast<uint16_t>(model.ota_screen));
  }
  if (model.notification_peek && model.notification_count > 0 &&
      !model.alarm_ringing) {
    return 0x102;
  }
  if (screen_ != WatchScreen::Clock && !inside_) {
    return 0x103;  // the launcher, whichever app is selected
  }
  if (screen_ == WatchScreen::Clock) {
    return lakeTwilightStep(model) >= 3 ? 0x80 : 0x00;
  }
  return static_cast<uint16_t>(screen_);
}

void WatchUi::render(const WatchUiModel& model) {
  canvas_.clear();
  // A ringing alarm or timer covers everything, calls included.
  if (model.alarm_ringing) {
    drawRinging(model);
    return;
  }
  // An incoming call overlays whatever screen is current; when it ends the
  // previous screen is simply drawn again. A ringing alarm takes precedence.
  if (model.call_active && !model.alarm_ringing) {
    drawCall(model);
    return;
  }
  if (model.ota_screen != OtaScreen::None && !model.alarm_ringing) {
    drawOta(model);
    return;
  }
  if (model.notification_peek && model.notification_count > 0 &&
      !model.alarm_ringing) {
    drawNotificationPeek(model);
    return;
  }
  if (screen_ != WatchScreen::Clock && !inside_) {
    drawLauncher(model);
    return;
  }
  switch (screen_) {
    case WatchScreen::Clock:
      drawLakeClock(model);
      break;
    case WatchScreen::Notifications:
      drawNotifications(model);
      break;
    case WatchScreen::Timer:
      drawTimer(model);
      break;
    case WatchScreen::Alarms:
      drawAlarms(model);
      break;
    case WatchScreen::Music:
      drawMusic(model);
      break;
    case WatchScreen::Activity:
      drawActivity(model);
      break;
    case WatchScreen::FindPhone:
      drawFindPhone(model);
      break;
    case WatchScreen::Camera:
      drawCamera(model);
      break;
    case WatchScreen::Settings:
      drawSettings(model);
      break;
    default:
      drawLakeClock(model);
      break;
  }
}

WatchScreen WatchUi::screen() const {
  return screen_;
}

bool WatchUi::isInside() const {
  return inside_;
}

uint8_t WatchUi::notificationIndex() const {
  return notification_index_;
}

bool WatchUi::storeNotification(WatchUiModel& model,
                                const WatchNotification& item) {
  auto& items = model.notifications;
  const uint8_t count = model.notification_count;
  const bool viewing = screen_ == WatchScreen::Notifications && inside_;
  const bool had_card = viewing && notification_index_ < count;
  const uint16_t shown_id = had_card ? items[notification_index_].id : 0;
  uint8_t insert_at = 0;
  while (insert_at < count && items[insert_at].id != item.id) {
    ++insert_at;
  }
  if (insert_at == count && count < WatchUiModel::MAX_NOTIFICATIONS) {
    ++model.notification_count;
  }
  if (insert_at == WatchUiModel::MAX_NOTIFICATIONS) {
    --insert_at;  // evict the oldest
  }
  memmove(items + 1, items, insert_at * sizeof(item));
  items[0] = item;
  notification_index_ = 0;
  if (!had_card || shown_id == item.id) {
    return viewing;
  }
  while (notification_index_ + 1 < model.notification_count &&
         items[notification_index_].id != shown_id) {
    ++notification_index_;
  }
  return items[notification_index_].id != shown_id;
}

void WatchUi::clampNotificationIndex(uint8_t count) {
  if (notification_index_ >= count) {
    notification_index_ = count == 0 ? 0 : count - 1;
  }
}

const char* WatchUi::screenName() const {
  static constexpr const char* NAMES[] = {
      "clock", "notifications", "timer",    "alarms",  "music",
      "activity", "find phone", "camera", "settings",
  };
  const uint8_t index = static_cast<uint8_t>(screen_);
  return index < static_cast<uint8_t>(WatchScreen::Count)
             ? NAMES[index]
             : "clock";
}

const uint8_t* WatchUi::framebuffer() const {
  return canvas_.data();
}

// Mountain lake face: a still picture that changes through the day. The sun
// crosses the sky behind two volcanoes, the sky darkens around sunset, and
// the face inverts at night with a moon and stars. Designed and tuned in
// tools/face_sim (the "Mountain lake" face); the numbers in namespace lake
// mirror its L block.
void WatchUi::drawLakeClock(const WatchUiModel& model) {
  using Shade = MonochromeCanvas::Shade;
  using Point = MonochromeCanvas::PolygonPoint;
  using namespace lake;

  // ---- time of day: 0 day, 1-2 light dusk/dawn, 3-4 dark dusk/dawn, 5 night
  const int16_t now = static_cast<int16_t>(model.hour * 60 + model.minute);
  const int16_t rise = model.sunrise_minutes;
  const int16_t set = model.sunset_minutes;
  const uint8_t step = lakeTwilightStep(model);
  const bool night = step >= 3;  // inverted: white on black
  const bool ink = !night;       // "black" argument for foreground drawing
  const bool paper = night;      // and for drawing on the shore band
  canvas_.clear(night);
  const float S = SHORE_Y;
  const float B = BANK_Y;

  // ---- sky
  if (night) {
    for (const auto& star : STARS) {
      canvas_.pixel(star[0], star[1], false);
    }
    for (const auto& star : BIG_STARS) {
      canvas_.fillRect(star[0], star[1], 2, 2, false);
    }
  }
  if (step >= 1 && step <= 4) {
    static constexpr Shade BANDS[4][3] = {
        {Shade::White, Shade::Dither12, Shade::Dither25},
        {Shade::Dither12, Shade::Dither25, Shade::Dither50},
        {Shade::Dither75, Shade::Dither50, Shade::Dither25},
        {Shade::Black, Shade::Dither75, Shade::Dither50},
    };
    const int16_t band_height = (SHORE_Y - SKY_TOP + 2) / 3;
    for (uint8_t i = 0; i < 3; ++i) {
      const Shade shade = BANDS[step - 1][i];
      if (shade != (night ? Shade::Black : Shade::White)) {
        canvas_.shadeRect(0, SKY_TOP + i * band_height, 240, band_height,
                          shade);
      }
    }
  }

  // Sun by day, moon at full night, both on the same arc behind the peaks.
  bool body_visible = false;
  int16_t body_x = 0;
  int16_t body_y = 0;
  const auto place_on_arc = [&](float fraction) {
    body_x = static_cast<int16_t>(
        floorf(ARC_LEFT + (ARC_RIGHT - ARC_LEFT) * fraction + 0.5f));
    const float lift = powf(fmaxf(0.0f, sinf(3.14159265f * fraction)),
                            ARC_POWER);
    body_y = static_cast<int16_t>(
        floorf(S - 2.0f - ARC_HEIGHT * lift + 0.5f));
    body_visible = true;
  };
  if (!night && now >= rise && now <= set && set > rise) {
    place_on_arc(static_cast<float>(now - rise) / (set - rise));
    canvas_.fillCircle(body_x, body_y, SUN_RADIUS, true);
    canvas_.fillCircle(body_x, body_y, SUN_RADIUS - 2, false);
  } else if (step == 5) {
    const int16_t night_length = 1440 - (set - rise);
    if (night_length > 0) {
      place_on_arc(static_cast<float>((now - set + 1440) % 1440) /
                   night_length);
      canvas_.fillCircle(body_x, body_y, SUN_RADIUS, false);
      canvas_.fillCircle(body_x + 4, body_y - 3, SUN_RADIUS - 1, true);
    }
  }

  // ---- mountains, water
  // Rock keeps its shade at night (moonlit snow on dark rock). Each ridge is
  // outlined in the colour opposite the sky, so the snow reads against a
  // white sky and the peaks against a black one.
  Point points[MonochromeCanvas::MAX_POLYGON_POINTS];
  const auto fill = [&](const Height* shape, uint8_t count, float scale,
                        Shade shade) {
    // scale 1 stands the shape on the waterline; a negative one mirrors it.
    for (uint8_t i = 0; i < count; ++i) {
      points[i] = {static_cast<float>(shape[i].x), S - shape[i].rows * scale};
    }
    canvas_.fillPolygon(points, count, shade);
  };
  const auto peak = [&](const Height* rock, uint8_t rock_count, Shade shade,
                        int16_t seed) {
    fill(rock, rock_count, 1.0f, shade);
    // Snow from the ridge down to the snowline, one column at a time.
    int16_t top = 0;
    for (uint8_t i = 0; i < rock_count; ++i) {
      if (rock[i].rows > top) top = rock[i].rows;
    }
    const float snowline = top * (1.0f - SNOW_COVER);
    for (int16_t x = rock[0].x; x <= rock[rock_count - 1].x; ++x) {
      const float ridge = ridgeAt(rock, rock_count, x);
      const float edge = snowline + 2.4f * triangle((x + seed) / 5.0f) +
                         1.6f * triangle((x + seed * 3) / 13.0f);
      if (ridge <= edge) continue;
      const int16_t bottom = static_cast<int16_t>(floorf(S - edge));
      for (int16_t y = static_cast<int16_t>(ceilf(S - ridge)); y <= bottom;
           ++y) {
        canvas_.pixel(x, y, false);
      }
    }
    for (uint8_t i = 0; i + 1 < rock_count; ++i) {
      canvas_.line(rock[i].x, SHORE_Y - rock[i].rows, rock[i + 1].x,
                   SHORE_Y - rock[i + 1].rows, ink);
    }
  };
  constexpr uint8_t BACK_COUNT = sizeof(BACK_PEAK) / sizeof(BACK_PEAK[0]);
  constexpr uint8_t FRONT_COUNT = sizeof(FRONT_PEAK) / sizeof(FRONT_PEAK[0]);
  peak(BACK_PEAK, BACK_COUNT, Shade::Dither50, BACK_SNOW_SEED);
  peak(FRONT_PEAK, FRONT_COUNT, Shade::Black, FRONT_SNOW_SEED);
  fill(BACK_PEAK, BACK_COUNT, -REFLECTION,
       night ? Shade::Rows3Inverse : Shade::Rows3);
  fill(FRONT_PEAK, FRONT_COUNT, -REFLECTION, Shade::Rows2);
  canvas_.line(0, SHORE_Y, 239, SHORE_Y, ink);
  for (const auto& ripple : RIPPLES) {
    canvas_.line(ripple[0], SHORE_Y + ripple[1], ripple[0] + ripple[2],
                 SHORE_Y + ripple[1], ink);
  }
  if (body_visible && body_y < SHORE_Y - 12) {
    // Sun or moon glitter on the water.
    static constexpr int16_t GLITTER[] = {12, 8, 14, 6};
    for (uint8_t i = 0; i < 4; ++i) {
      const int16_t y = SHORE_Y + 5 + i * 4;
      canvas_.line(body_x - GLITTER[i] / 2, y, body_x + GLITTER[i] / 2, y,
                   ink);
    }
  }

  // ---- shore and reeds
  const Point bank[] = {{0, B + 4},   {50, B - 2},  {90, B + 2},
                        {130, B},     {170, B - 2}, {205, B + 3},
                        {240, B - 1}, {240, 240},   {0, 240}};
  canvas_.fillPolygon(bank, 9, night ? Shade::White : Shade::Black);
  for (const auto& reed : REEDS) {
    canvas_.line(reed[0], BANK_Y + 2, reed[0] + reed[1], BANK_Y - reed[2],
                 ink);
    canvas_.fillRect(reed[0] + reed[1] - 1, BANK_Y - reed[2] - 8, 3, 9, ink);
  }

  // ---- readings on the shore
  // Text is placed by the row where its digits start.
  const auto line_y = [](const BitmapFont& font, int16_t top) {
    return static_cast<int16_t>(
        top - (font.ascent +
               font.glyphs['0' - font.first_character].y_offset));
  };
  char temperature[8];
  char humidity[8];
  char steps_text[12];
  if (model.environment_valid) {
    // Rounded to the nearest degree (26.9 is 27, -5.7 is -6).
    const int16_t tenths = model.temperature_tenths_c;
    snprintf(temperature, sizeof(temperature), "%d",
             (tenths + (tenths >= 0 ? 5 : -5)) / 10);
    snprintf(humidity, sizeof(humidity), "%u%%", model.humidity_percent);
  } else {
    snprintf(temperature, sizeof(temperature), "--");
    snprintf(humidity, sizeof(humidity), "--%%");
  }
  if (model.accelerometer_valid) {
    if (model.steps >= 1000UL) {
      snprintf(steps_text, sizeof(steps_text), "%lu,%03lu",
               static_cast<unsigned long>(model.steps / 1000UL),
               static_cast<unsigned long>(model.steps % 1000UL));
    } else {
      snprintf(steps_text, sizeof(steps_text), "%lu",
               static_cast<unsigned long>(model.steps));
    }
  } else {
    snprintf(steps_text, sizeof(steps_text), "--");
  }
  const BitmapFont& figure = WatchAssets::LakeFigure20;
  const int16_t digit_height =
      figure.glyphs['0' - figure.first_character].height;
  // Small drawn symbols in front of each reading, as tall as the digits.
  const Shade paper_shade = paper ? Shade::Black : Shade::White;
  constexpr int16_t SYMBOL_W = 9;
  constexpr int16_t SYMBOL_GAP = 4;
  constexpr int16_t DEG_W = 6;  // 1 px gap + 4x4 degree ring + 1 px gap
  const auto thermometer = [&](int16_t left, int16_t top) {
    const int16_t cx = static_cast<int16_t>(left + SYMBOL_W / 2);
    canvas_.rect(cx - 2, top, 5, digit_height - 4, paper);
    canvas_.pixel(cx - 2, top, !paper);
    canvas_.pixel(cx + 2, top, !paper);
    canvas_.fillCircle(cx, top + digit_height - 4, 3, paper);
    canvas_.line(cx, top + 3, cx, top + digit_height - 4, paper);
  };
  const auto droplet = [&](int16_t left, int16_t top) {
    const float cx = static_cast<float>(left) + SYMBOL_W / 2.0f;
    const float bottom = static_cast<float>(top + digit_height);
    const Point tip[] = {{cx, static_cast<float>(top)},
                         {cx - 4.5f, bottom - 5.0f},
                         {cx + 4.5f, bottom - 5.0f}};
    canvas_.fillPolygon(tip, 3, paper_shade);
    canvas_.fillCircle(static_cast<int16_t>(cx), top + digit_height - 5, 4,
                       paper);
  };
  const auto footprints = [&](int16_t left, int16_t top) {
    // Two shoe prints, the right one a step ahead: sole and heel.
    const auto print = [&](int16_t x, int16_t y) {
      canvas_.fillRect(x, y + 1, 3, 5, paper);
      canvas_.line(x + 1, y, x + 1, y + 6, paper);
      canvas_.fillRect(x, y + 8, 3, 3, paper);
    };
    print(left, static_cast<int16_t>(top + digit_height - 11));
    print(static_cast<int16_t>(left + 5),
          static_cast<int16_t>(top + digit_height - 13));
  };

  // Row 1: temperature, a thin rule, humidity.
  const int16_t temperature_width = static_cast<int16_t>(
      SYMBOL_W + SYMBOL_GAP + canvas_.fontTextWidth(figure, temperature) +
      DEG_W);
  const int16_t humidity_width = static_cast<int16_t>(
      SYMBOL_W + SYMBOL_GAP + canvas_.fontTextWidth(figure, humidity));
  int16_t x = static_cast<int16_t>(
      120 - (temperature_width + READING_GAP * 2 + 1 + humidity_width) / 2);
  const int16_t row1_y = line_y(figure, ROW1_TOP);
  thermometer(x, ROW1_TOP);
  canvas_.fontText(figure, temperature,
                   static_cast<int16_t>(x + SYMBOL_W + SYMBOL_GAP), row1_y,
                   paper);
  // Crisp 4x4 hollow degree ring aligned to the top of the digits.
  const int16_t deg_x = static_cast<int16_t>(x + temperature_width - DEG_W + 1);
  canvas_.rect(deg_x, ROW1_TOP, 4, 4, paper);
  canvas_.pixel(deg_x, ROW1_TOP, !paper);
  canvas_.pixel(deg_x + 3, ROW1_TOP, !paper);
  canvas_.pixel(deg_x, ROW1_TOP + 3, !paper);
  canvas_.pixel(deg_x + 3, ROW1_TOP + 3, !paper);
  x = static_cast<int16_t>(x + temperature_width + READING_GAP);
  canvas_.line(x, ROW1_TOP - 1, x, ROW1_TOP + digit_height, paper);
  x = static_cast<int16_t>(x + 1 + READING_GAP);
  droplet(x, ROW1_TOP);
  canvas_.fontText(figure, humidity,
                   static_cast<int16_t>(x + SYMBOL_W + SYMBOL_GAP), row1_y,
                   paper);

  // Row 2: steps, short and centred so it stays well clear of the rim.
  const int16_t steps_width = static_cast<int16_t>(
      SYMBOL_W + SYMBOL_GAP + canvas_.fontTextWidth(figure, steps_text));
  x = static_cast<int16_t>(120 - steps_width / 2);
  footprints(x, ROW2_TOP);
  canvas_.fontText(figure, steps_text,
                   static_cast<int16_t>(x + SYMBOL_W + SYMBOL_GAP),
                   line_y(figure, ROW2_TOP), paper);

  // ---- battery, date, time
  const int16_t bx = 120 - BATTERY_WIDTH / 2;
  const int16_t by = BATTERY_Y;
  canvas_.rect(bx, by, BATTERY_WIDTH, BATTERY_HEIGHT, ink);
  canvas_.rect(bx + 1, by + 1, BATTERY_WIDTH - 2, BATTERY_HEIGHT - 2, ink);
  // Knock the corner pixels out: slightly rounded.
  canvas_.pixel(bx, by, !ink);
  canvas_.pixel(bx + BATTERY_WIDTH - 1, by, !ink);
  canvas_.pixel(bx, by + BATTERY_HEIGHT - 1, !ink);
  canvas_.pixel(bx + BATTERY_WIDTH - 1, by + BATTERY_HEIGHT - 1, !ink);
  if (model.battery_valid) {
    canvas_.fillRect(
        bx + 2, by + 2,
        static_cast<int16_t>(((BATTERY_WIDTH - 4) *
                                  clampPercent(model.battery_percent) +
                              50) /
                             100),
        BATTERY_HEIGHT - 4, ink);
  } else {
    // No reading from the fuel gauge: a dash, not an empty battery.
    canvas_.fillRect(bx + BATTERY_WIDTH / 2 - 5, by + BATTERY_HEIGHT / 2, 10,
                     2, ink);
  }
  canvas_.fillRect(bx + BATTERY_WIDTH, by + 4, 2, BATTERY_HEIGHT - 8, ink);
  if (model.bluetooth_connected) {
    // Phone connected: the Bluetooth rune left of the battery, mirroring
    // the charging bolt on its right.
    canvas_.icon(WatchIcon::Bluetooth, bx - 11, by + BATTERY_HEIGHT / 2, 16,
                 ink);
  }
  if (model.charging) {
    // A lightning bolt just right of the battery's tip.
    const float lx = static_cast<float>(bx + BATTERY_WIDTH + 5);
    const float ly = static_cast<float>(by - 1);
    const Point bolt[] = {
        {lx + 6.0f, ly},         {lx, ly + 8.5f},
        {lx + 4.5f, ly + 8.5f},  {lx + 2.5f, ly + 15.0f},
        {lx + 10.0f, ly + 6.0f}, {lx + 5.5f, ly + 6.0f},
        {lx + 8.5f, ly},
    };
    canvas_.fillPolygon(bolt, 7, ink ? Shade::Black : Shade::White);
  }

  char buffer[48];
  snprintf(buffer, sizeof(buffer), "%s %u %s", WEEKDAYS[model.weekday % 7],
           model.day,
           MONTHS[(model.month >= 1 && model.month <= 12) ? model.month - 1
                                                          : 0]);
  const BitmapFont& date = WatchAssets::LakeDay14;
  canvas_.centeredFontText(date, buffer, 120,
                           DATE_TOP - peek::capOffset(date), ink);

  // The colon is two round dots centred on the middle of the digits, not
  // the font's glyph.
  const BitmapFont& clock = WatchAssets::LakeTime80;
  char hours[4];
  char minutes[4];
  snprintf(hours, sizeof(hours), "%02u", model.hour % 24);
  snprintf(minutes, sizeof(minutes), "%02u", model.minute % 60);
  const int16_t hours_width = canvas_.fontTextWidth(clock, hours);
  const int16_t time_left = static_cast<int16_t>(
      120 - (hours_width + COLON_WIDTH +
             canvas_.fontTextWidth(clock, minutes)) /
                2);
  canvas_.fontText(clock, hours, time_left, line_y(clock, TIME_TOP), ink);
  canvas_.fontText(clock, minutes, time_left + hours_width + COLON_WIDTH,
                   line_y(clock, TIME_TOP), ink);
  const int16_t colon_x = time_left + hours_width + COLON_WIDTH / 2;
  const int16_t colon_middle = static_cast<int16_t>(
      TIME_TOP + clock.glyphs['0' - clock.first_character].height / 2);
  canvas_.fillCircle(colon_x, colon_middle - COLON_SPREAD, COLON_RADIUS, ink);
  canvas_.fillCircle(colon_x, colon_middle + COLON_SPREAD, COLON_RADIUS, ink);

  // ---- what is coming up next (calendar or phone alarm), in 24-hour time
  // "14:00   Title": the three spaces leave room for a small square bullet.
  if (model.time_valid) {
    const uint32_t local = model.local_epoch;
    const uint32_t event =
        model.event_utc != 0
            ? utcToLocal(model.event_utc, model.utc_offset_seconds)
            : 0;
    const uint32_t alarm =
        model.next_alarm_utc != 0
            ? utcToLocal(model.next_alarm_utc, model.utc_offset_seconds)
            : 0;
    buffer[0] = '\0';
    if (event != 0 && event >= local && event - local <= 86400UL) {
      const LocalTime when = localTime(event);
      snprintf(buffer, sizeof(buffer), "%02u:%02u   %s", when.hour,
               when.minute, model.event_title);
    } else if (alarm != 0 && alarm >= local && alarm - local <= 86400UL) {
      const LocalTime when = localTime(alarm);
      snprintf(buffer, sizeof(buffer), "%02u:%02u   Alarm", when.hour,
               when.minute);
    }
    if (buffer[0] != '\0') {
      // Up to two lines; a long title is cut with "..." on the second.
      peek::Layout& layout = peek::scratch_a;
      layout.count = 0;
      const BitmapFont& font = WatchAssets::LakeNext16;
      const int16_t cap = peek::capHeight(font);
      peek::wrap(layout, font, buffer, EVENT_TOP, EVENT_LINE_HEIGHT, 2, 3,
                 EVENT_INSET);
      for (uint8_t i = 0; i < layout.count; ++i) {
        const peek::Line& line = layout.lines[i];
        const int16_t width = canvas_.fontTextWidth(font, line.text);
        const int16_t left = static_cast<int16_t>(120 - width / 2);
        // A strip of background keeps the text clear of the dusk bands.
        canvas_.fillRect(static_cast<int16_t>(left - 3),
                         static_cast<int16_t>(line.top - 2),
                         static_cast<int16_t>(width + 6),
                         static_cast<int16_t>(cap + 6), !ink);
        canvas_.fontText(font, line.text, left,
                         line.top - peek::capOffset(font), ink);
        if (i == 0 && strlen(line.text) > 8) {
          const int16_t bullet = static_cast<int16_t>(
              left + peek::spanWidth(font, line.text, 5) +
              peek::spanWidth(font, "   ", 3) / 2 - 1);
          canvas_.fillRect(bullet,
                           static_cast<int16_t>(line.top + cap / 2 - 1), 3, 3,
                           ink);
        }
      }
    }
  }
}

void WatchUi::drawLauncher(const WatchUiModel& model) {
  (void)model;
  int16_t current = static_cast<int16_t>(screen_);
  if (current < static_cast<int16_t>(WatchScreen::Notifications) ||
      current >= static_cast<int16_t>(WatchScreen::Count)) {
    screen_ = WatchScreen::Notifications;
    current = static_cast<int16_t>(screen_);
  }

  // A grid of app tiles, three across and two down: Next and Previous step
  // through them, and stepping past either end of a page lands on the
  // neighbouring page. The selected tile is filled; its name is underneath
  // and dots show the page.
  constexpr int16_t COLS = 3;
  constexpr int16_t ROWS = 2;
  constexpr int16_t PER_PAGE = COLS * ROWS;
  constexpr int16_t TILE = 52;
  constexpr int16_t GAP = 8;
  constexpr int16_t TOP = 52;
  constexpr int16_t RADIUS = 10;
  const int16_t first = static_cast<int16_t>(WatchScreen::Notifications);
  const int16_t apps = static_cast<int16_t>(WatchScreen::Count) - first;
  const int16_t pages = (apps + PER_PAGE - 1) / PER_PAGE;
  const int16_t selected = current - first;
  const int16_t page = selected / PER_PAGE;
  const int16_t on_page =
      apps - page * PER_PAGE < PER_PAGE ? apps - page * PER_PAGE : PER_PAGE;

  auto tile = [this](int16_t x, int16_t y, int16_t size, int16_t r,
                     bool black) {
    canvas_.fillRect(x + r, y, size - 2 * r, size, black);
    canvas_.fillRect(x, y + r, size, size - 2 * r, black);
    canvas_.fillCircle(x + r, y + r, r, black);
    canvas_.fillCircle(x + size - r - 1, y + r, r, black);
    canvas_.fillCircle(x + r, y + size - r - 1, r, black);
    canvas_.fillCircle(x + size - r - 1, y + size - r - 1, r, black);
  };

  for (int16_t i = 0; i < on_page; ++i) {
    const int16_t index = page * PER_PAGE + i;
    const int16_t row = i / COLS;
    const int16_t col = i % COLS;
    // A part-filled row is centred.
    const int16_t in_row =
        on_page - row * COLS < COLS ? on_page - row * COLS : COLS;
    const int16_t row_left = static_cast<int16_t>(
        120 - (in_row * TILE + (in_row - 1) * GAP) / 2);
    const int16_t x = static_cast<int16_t>(row_left + col * (TILE + GAP));
    const int16_t y = static_cast<int16_t>(TOP + row * (TILE + GAP));
    const bool on = index == selected;
    tile(x, y, TILE, RADIUS, true);
    if (!on) {
      tile(x + 2, y + 2, TILE - 4, RADIUS - 2, false);
    }
    canvas_.icon(SCREEN_ICONS[first + index], x + TILE / 2, y + TILE / 2, 28,
                 !on);
  }

  const int16_t bottom = TOP + ROWS * TILE + (ROWS - 1) * GAP;
  textAt(WatchAssets::LakeDate20, SCREEN_LABELS[current], 120, bottom + 10);

  constexpr int16_t DOT_GAP = 12;
  const int16_t dots_left =
      static_cast<int16_t>(120 - (pages - 1) * DOT_GAP / 2);
  for (int16_t p = 0; p < pages; ++p) {
    const int16_t cx = static_cast<int16_t>(dots_left + p * DOT_GAP);
    canvas_.fillCircle(cx, bottom + 42, 4);
    if (p != page) {
      canvas_.fillCircle(cx, bottom + 42, 2, false);
    }
  }
}

// ---- Shore theme pieces ------------------------------------------------

void WatchUi::textAt(const BitmapFont& font, const char* value,
                     int16_t center_x, int16_t cap_top, bool black) {
  canvas_.centeredFontText(font, value, center_x,
                           cap_top - peek::capOffset(font), black);
}

void WatchUi::leftTextAt(const BitmapFont& font, const char* value, int16_t x,
                         int16_t cap_top, bool black) {
  canvas_.fontText(font, value, x, cap_top - peek::capOffset(font), black);
}

void WatchUi::rightTextAt(const BitmapFont& font, const char* value,
                          int16_t right, int16_t cap_top, bool black) {
  canvas_.fontText(font, value,
                   static_cast<int16_t>(right - canvas_.fontTextWidth(font, value)),
                   cap_top - peek::capOffset(font), black);
}

void WatchUi::drawTitle(const char* title) {
  canvas_.centeredFittedFontText(
      WatchAssets::Ui16, title, 120, 20 - peek::capOffset(WatchAssets::Ui16),
      peek::chord(20, 15));
}

void WatchUi::drawCornerHint(const char* text, uint8_t corner, bool black) {
  textAt(WatchAssets::LakeReading18, text, (corner & 1U) != 0 ? 162 : 78,
         corner >= 2 ? 178 : 66, black);
}

void WatchUi::drawRim(uint16_t permille) {
  using Shade = MonochromeCanvas::Shade;
  const uint16_t clamped = permille > 1000 ? 1000 : permille;
  const float angle = clamped * (6.2831853f / 1000.0f);
  const float cosine = cosf(angle);
  const float sine = sinf(angle);
  // Annulus r = 110.5..116.5 (matches r = 111..116 rounded to pixels): visit
  // every pixel once so there are no gaps and dither never nibbles the filled
  // arc edge.
  constexpr int32_t INNER_SQ = 12211;
  constexpr int32_t OUTER_SQ = 13572;
  for (int16_t y = 3; y <= 237; ++y) {
    const int32_t dy = y - 120;
    const int32_t dy_sq = dy * dy;
    if (dy_sq > OUTER_SQ) {
      continue;
    }
    const int16_t x_outer =
        static_cast<int16_t>(sqrtf(static_cast<float>(OUTER_SQ - dy_sq)));
    const int16_t x_inner =
        dy_sq < INNER_SQ
            ? static_cast<int16_t>(sqrtf(static_cast<float>(INNER_SQ - dy_sq)))
            : -1;
    for (int16_t dx = -x_outer; dx <= x_outer; ++dx) {
      if (dx > -x_inner && dx < x_inner) {
        dx = static_cast<int16_t>(x_inner - 1);
        continue;
      }
      const int32_t d_sq = dx * dx + dy_sq;
      if (d_sq < INNER_SQ || d_sq > OUTER_SQ) {
        continue;
      }
      bool filled = false;
      if (clamped >= 1000) {
        filled = true;
      } else if (clamped > 0) {
        const bool past_ray =
            static_cast<float>(dx) * cosine + static_cast<float>(dy) * sine <=
            0.0f;
        filled = clamped <= 500 ? (dx >= 0 && past_ray) : (dx >= 0 || past_ray);
      }
      const int16_t x = static_cast<int16_t>(120 + dx);
      if (filled) {
        canvas_.pixel(x, y, true);
      } else {
        canvas_.shadeRect(x, y, 1, 1, Shade::Dither25);
      }
    }
  }
}

void WatchUi::drawPill(int16_t x, int16_t y, int16_t width, int16_t height,
                       bool black) {
  const int16_t radius = height / 2;
  canvas_.fillRect(x + radius, y, width - 2 * radius, height, black);
  canvas_.fillCircle(x + radius, y + radius, radius, black);
  canvas_.fillCircle(x + width - radius - 1, y + radius, radius, black);
}

// A 30 x 16 switch. inverted draws it white, for use on a selected row.
void WatchUi::drawSwitch(int16_t x, int16_t y, bool on, bool inverted) {
  const bool ink = !inverted;
  drawPill(x, y, 30, 16, ink);
  if (on) {
    canvas_.fillCircle(x + 22, y + 8, 5, !ink);
  } else {
    drawPill(x + 2, y + 2, 26, 12, !ink);
    canvas_.fillCircle(x + 8, y + 8, 4, ink);
  }
}

void WatchUi::drawProgress(int16_t x, int16_t y, int16_t width,
                           uint8_t percent, int16_t height) {
  canvas_.rect(x, y, width, height);
  const int16_t fill =
      static_cast<int16_t>((width - 4) * clampPercent(percent) / 100);
  canvas_.fillRect(x + 2, y + 2, fill, height - 4);
}

void WatchUi::drawNotifications(const WatchUiModel& model) {
  if (model.notification_count == 0) {
    drawTitle("MESSAGES");
    textAt(WatchAssets::LakeDate20, "ALL CLEAR", 120, 110);
    textAt(WatchAssets::Ui16, "No notifications", 120, 140);
    return;
  }
  const uint8_t index = notification_index_ < model.notification_count
                            ? notification_index_
                            : model.notification_count - 1;
  const WatchNotification& notification = model.notifications[index];
  char counter[8] = {};
  if (model.notification_count > 1) {
    snprintf(counter, sizeof(counter), "%u/%u", index + 1,
             model.notification_count);
  }
  drawNotification(notification, peek::CARD_BOTTOM, counter);
  textAt(WatchAssets::Ui16, "DISMISS", 120, 211);
}

// The newest notification, shown briefly over whatever screen is current
// when it arrives with an alert; any button closes it.
void WatchUi::drawNotificationPeek(const WatchUiModel& model) {
  drawNotification(model.notifications[0], peek::BOTTOM);
}

// One notification, for the pop-up and the Messages card: the app name at
// the top in capitals, the title on up to two lines and the body in the
// 20 px font. Short notifications move down towards the middle of the
// panel, where the lines are wider. Nothing is drawn below row bottom.
void WatchUi::drawNotification(const WatchNotification& notification,
                               int16_t bottom, const char* counter) {
  char app[sizeof(notification.app) + 10]{};
  const char* app_source =
      notification.app[0] != '\0' ? notification.app : "Message";
  for (size_t i = 0; i < sizeof(notification.app) - 1 && app_source[i] != '\0';
       ++i) {
    app[i] = static_cast<char>(toupper(static_cast<unsigned char>(app_source[i])));
  }
  if (counter != nullptr && counter[0] != '\0') {
    strncat(app, "  ", sizeof(app) - strlen(app) - 1);
    strncat(app, counter, sizeof(app) - strlen(app) - 1);
  }
  const BitmapFont& small = WatchAssets::Ui16;
  canvas_.centeredFittedFontText(
      small, app, 120, peek::APP_TOP - peek::capOffset(small),
      peek::chord(peek::APP_TOP, peek::capHeight(small) + 4));

  peek::Layout& base = peek::scratch_a;
  peek::Layout& moved = peek::scratch_b;
  peek::layout(base, notification, peek::TITLE_TOP, bottom);
  const peek::Layout* chosen = &base;
  if (base.count > 0) {
    const int16_t height =
        static_cast<int16_t>(peek::bottomOf(base) - peek::TITLE_TOP);
    const uint8_t base_cuts = peek::cutCount(base);
    for (int16_t start = static_cast<int16_t>(
             peek::TITLE_TOP + (bottom - peek::TITLE_TOP - height) / 2);
         start > peek::TITLE_TOP; start -= 2) {
      // Never move so far that more text gets cut off than at the top.
      peek::layout(moved, notification, start, bottom);
      if (peek::bottomOf(moved) <= bottom &&
          peek::cutCount(moved) <= base_cuts && moved.count <= base.count) {
        chosen = &moved;
        break;
      }
    }
  }
  for (uint8_t i = 0; i < chosen->count; ++i) {
    const peek::Line& line = chosen->lines[i];
    canvas_.centeredFontText(*line.font, line.text, 120,
                             line.top - peek::capOffset(*line.font));
  }
}

void WatchUi::drawCall(const WatchUiModel& model) {
  drawTitle("INCOMING CALL");
  canvas_.line(60, 44, 180, 44);
  peek::Layout& caller = peek::scratch_a;
  caller.count = 0;
  const uint8_t lines = peek::wrap(
      caller, WatchAssets::Bold22,
      model.call_caller[0] != '\0' ? model.call_caller : "UNKNOWN", 96, 26, 2,
      4, 16);
  const int16_t shift = lines == 1 ? 12 : 0;
  for (uint8_t i = 0; i < caller.count; ++i) {
    textAt(WatchAssets::Bold22, caller.lines[i].text, 120,
           static_cast<int16_t>(caller.lines[i].top + shift));
  }
  canvas_.line(60, 158, 180, 158);
  drawCornerHint("HIDE", model.home_corner);
  drawCornerHint("REJECT", model.select_corner);
}

void WatchUi::drawOta(const WatchUiModel& model) {
  char buffer[32];
  switch (model.ota_screen) {
    case OtaScreen::Confirm:
      drawTitle("FIRMWARE UPDATE");
      canvas_.line(60, 44, 180, 44);
      canvas_.centeredFittedFontText(
          WatchAssets::Bold22,
          model.ota_version[0] != '\0' ? model.ota_version : "NEW VERSION",
          120, 96 - peek::capOffset(WatchAssets::Bold22), 190);
      snprintf(buffer, sizeof(buffer), "%lu KB",
               static_cast<unsigned long>((model.ota_size + 1023UL) / 1024UL));
      textAt(WatchAssets::Ui16, buffer, 120, 126);
      canvas_.line(60, 158, 180, 158);
      drawCornerHint("DECLINE", model.home_corner);
      drawCornerHint("INSTALL", model.select_corner);
      break;
    case OtaScreen::Progress:
      canvas_.centeredFontText(WatchAssets::Ui16, "RECEIVING UPDATE", 120, 34);
      snprintf(buffer, sizeof(buffer), "%u%%", model.ota_percent);
      canvas_.centeredFontText(WatchAssets::Bold36, buffer, 120, 74);
      drawProgress(48, 128, 144, model.ota_percent, 12);
      canvas_.centeredFontText(WatchAssets::Ui16, "KEEP PHONE CLOSE", 120,
                               160);
      break;
    case OtaScreen::Verifying:
      canvas_.centeredFontText(WatchAssets::Ui16, "FIRMWARE UPDATE", 120, 60);
      canvas_.centeredFontText(WatchAssets::Bold22, "VERIFYING", 120, 100);
      break;
    case OtaScreen::Installing:
      canvas_.centeredFontText(WatchAssets::Ui16, "INSTALLING UPDATE", 120,
                               60);
      canvas_.centeredFontText(WatchAssets::Bold22, "ABOUT 30 S", 120, 96);
      canvas_.centeredFontText(WatchAssets::Ui16, "DO NOT UNPLUG", 120, 140);
      break;
    case OtaScreen::Failed:
      canvas_.centeredFontText(WatchAssets::Ui16, "FIRMWARE UPDATE", 120, 60);
      canvas_.centeredFontText(WatchAssets::Bold22, "FAILED", 120, 96);
      canvas_.centeredFittedFontText(WatchAssets::Ui16, model.ota_detail, 120,
                                     132, 180);
      canvas_.centeredFontText(WatchAssets::Ui16, "ANY BUTTON CLOSES", 120, 170);
      break;
    default:
      break;
  }
}

void WatchUi::drawTimer(const WatchUiModel& model) {
  // Remember what a run started from, for the rim (do not overwrite on pause).
  if (timer_total_seconds_ == 0 ||
      model.timer_remaining_seconds > timer_total_seconds_) {
    timer_total_seconds_ = model.timer_remaining_seconds;
  }
  const bool running = model.timer_running;
  if (running && timer_total_seconds_ > 0) {
    drawRim(static_cast<uint16_t>(
        (timer_total_seconds_ - model.timer_remaining_seconds) * 1000UL /
        timer_total_seconds_));
  }
  drawTitle("TIMER");
  char buffer[20];
  const uint32_t minutes = model.timer_remaining_seconds / 60;
  const uint32_t seconds = model.timer_remaining_seconds % 60;
  snprintf(buffer, sizeof(buffer), "%02lu:%02lu",
           static_cast<unsigned long>(minutes),
           static_cast<unsigned long>(seconds));
  textAt(WatchAssets::LakeClock62, buffer, 120, running ? 88 : 104);
  if (running) {
    snprintf(buffer, sizeof(buffer), "OF %lu MIN",
             static_cast<unsigned long>((timer_total_seconds_ + 59) / 60));
    textAt(WatchAssets::Ui16, buffer, 120, 142);
    drawCornerHint("PAUSE", model.select_corner);
  } else {
    // Next adds a minute and Previous takes one off.
    drawCornerHint("+1", model.next_corner);
    drawCornerHint("-1", model.previous_corner);
    drawCornerHint("START", model.select_corner);
    textAt(WatchAssets::Ui16,
           model.timer_remaining_seconds == 0 ? "DONE" : "MINUTES", 120, 158);
  }
}

void WatchUi::drawAlarms(const WatchUiModel& model) {
  drawTitle("ALARMS");
  // A small sunrise over the water.
  canvas_.line(84, 82, 156, 82);
  for (int16_t dy = 0; dy <= 12; ++dy) {
    const int16_t half =
        static_cast<int16_t>(floorf(sqrtf(static_cast<float>(144 - dy * dy))));
    canvas_.line(120 - half, 81 - dy, 120 + half, 81 - dy);
  }
  static constexpr int16_t RAYS[][4] = {
      {100, 64, 96, 60}, {120, 62, 120, 56}, {140, 64, 144, 60},
      {94, 74, 88, 72},  {146, 74, 152, 72},
  };
  for (const auto& ray : RAYS) {
    canvas_.line(ray[0], ray[1], ray[2], ray[3]);
  }
  for (int16_t x = 96; x < 146; x += 4) {
    canvas_.pixel(x, 86);
    canvas_.pixel(x + 2, 90);
  }

  // The phone's next alarm: the watch has none of its own. Time large, the
  // day under it.
  const uint32_t alarm =
      model.next_alarm_utc != 0 && model.time_valid
          ? utcToLocal(model.next_alarm_utc, model.utc_offset_seconds)
          : 0;
  if (alarm != 0 && alarm >= model.local_epoch) {
    const LocalTime when = localTime(alarm);
    char time_text[8];
    snprintf(time_text, sizeof(time_text), "%02u:%02u", when.hour,
             when.minute);
    textAt(WatchAssets::LakeClock62, time_text, 120, 102);
    const uint32_t today = model.local_epoch / 86400UL;
    const char* day = when.day_index == today       ? "TODAY"
                      : when.day_index == today + 1 ? "TOMORROW"
                                                    : WEEKDAYS[when.weekday];
    char line[24];
    snprintf(line, sizeof(line), "%s  ON THE PHONE", day);
    textAt(WatchAssets::Ui16, line, 120, 162);
  } else {
    textAt(WatchAssets::LakeDate20, "NO ALARM", 120, 112);
    textAt(WatchAssets::Ui16, "SET ONE ON THE PHONE", 120, 142);
  }
}

// Alarm or timer going off: white on black so it reads as an alert at a
// glance, the time big in the middle, and what each button does printed by
// that button.
void WatchUi::drawRinging(const WatchUiModel& model) {
  canvas_.clear(true);
  const bool timer = model.timer_ringing;
  textAt(WatchAssets::LakeReading18, timer ? "TIMER" : "ALARM", 120, 24,
         false);
  char buffer[8];
  if (timer) {
    snprintf(buffer, sizeof(buffer), "00:00");
  } else {
    snprintf(buffer, sizeof(buffer), "%02u:%02u", model.hour, model.minute);
  }
  textAt(WatchAssets::LakeClock62, buffer, 120, 96, false);
  textAt(WatchAssets::Ui16, timer ? "TIME'S UP" : "WAKE UP", 120, 152, false);

  if (timer) {
    textAt(WatchAssets::Ui16, "ANY BUTTON STOPS", 120, 186, false);
  } else {
    drawCornerHint("STOP", model.home_corner, false);
    drawCornerHint("SNOOZE", model.select_corner, false);
  }
}

void WatchUi::drawMusic(const WatchUiModel& model) {
  const bool playing = model.music_state == MusicState::Playing;
  drawTitle("MUSIC");
  if (model.music_state == MusicState::None) {
    textAt(WatchAssets::Bold22, "NOTHING", 120, 86);
    textAt(WatchAssets::Bold22, "PLAYING", 120, 108);
    textAt(WatchAssets::Ui16,
           model.bluetooth_connected ? "Start music on the phone"
                                     : "Connect the phone first",
           120, 146);
    return;
  }

  // Title on up to two lines, then the artist.
  peek::Layout& title = peek::scratch_a;
  title.count = 0;
  const uint8_t lines =
      peek::wrap(title, WatchAssets::Bold22, model.music_title, 60, 21, 2, 4);
  for (uint8_t i = 0; i < title.count; ++i) {
    textAt(WatchAssets::Bold22, title.lines[i].text, 120, title.lines[i].top);
  }
  const int16_t artist_top = static_cast<int16_t>(lines >= 2 ? 107 : 88);
  canvas_.centeredFittedFontText(
      WatchAssets::Ui16, model.music_artist, 120,
      artist_top - peek::capOffset(WatchAssets::Ui16), 176);

  // Progress: a thin line with a knob, times underneath.
  const uint32_t duration = model.music_duration_seconds;
  const uint32_t position =
      duration != 0 && model.music_position_seconds > duration
          ? duration
          : model.music_position_seconds;
  constexpr int16_t LINE_LEFT = 46;
  constexpr int16_t LINE_RIGHT = 194;
  const int16_t knob = static_cast<int16_t>(
      LINE_LEFT + (duration == 0 ? 0
                                 : static_cast<int32_t>(
                                       static_cast<uint64_t>(position) *
                                       (LINE_RIGHT - LINE_LEFT) / duration)));
  canvas_.fillRect(LINE_LEFT, 128, LINE_RIGHT - LINE_LEFT, 1);
  canvas_.fillRect(LINE_LEFT, 127, knob - LINE_LEFT, 3);
  canvas_.fillCircle(knob, 128, 4);
  char time_value[12];
  snprintf(time_value, sizeof(time_value), "%lu:%02lu",
           static_cast<unsigned long>(position / 60),
           static_cast<unsigned long>(position % 60));
  leftTextAt(WatchAssets::Ui16, time_value, LINE_LEFT, 136);
  if (duration != 0) {
    snprintf(time_value, sizeof(time_value), "%lu:%02lu",
             static_cast<unsigned long>(duration / 60),
             static_cast<unsigned long>(duration % 60));
    rightTextAt(WatchAssets::Ui16, time_value, LINE_RIGHT, 136);
  }

  using Point = MonochromeCanvas::PolygonPoint;
  using Shade = MonochromeCanvas::Shade;
  constexpr int16_t CY = 168;
  // Previous: bar then a left-pointing triangle; next mirrors it.
  canvas_.fillRect(64, CY - 8, 3, 17);
  const Point previous[] = {{81.5f, CY - 8.5f}, {81.5f, CY + 9.5f},
                            {67.0f, CY + 0.5f}};
  canvas_.fillPolygon(previous, 3, Shade::Black);
  canvas_.fillRect(173, CY - 8, 3, 17);
  const Point next[] = {{158.5f, CY - 8.5f}, {158.5f, CY + 9.5f},
                        {173.0f, CY + 0.5f}};
  canvas_.fillPolygon(next, 3, Shade::Black);

  // Play / pause: white symbol in a filled circle.
  canvas_.fillCircle(120, CY, 19);
  if (playing) {
    canvas_.fillRect(112, CY - 8, 5, 17, false);
    canvas_.fillRect(123, CY - 8, 5, 17, false);
  } else {
    // Its centroid sits on the circle centre, so it looks centred.
    const Point play[] = {{114.0f, CY - 9.5f}, {114.0f, CY + 10.5f},
                          {132.0f, CY + 0.5f}};
    canvas_.fillPolygon(play, 3, Shade::White);
  }
}


void WatchUi::drawActivity(const WatchUiModel& model) {
  constexpr uint32_t GOAL = 10000;
  if (!model.accelerometer_valid) {
    // No step counter: say so instead of showing a count that is not one.
    drawTitle("ACTIVITY");
    textAt(WatchAssets::LakeClock62, "--", 120, 68);
    textAt(WatchAssets::Ui16, "NO STEP SENSOR", 120, 122);
    return;
  }
  drawRim(static_cast<uint16_t>(
      model.steps >= GOAL ? 1000 : model.steps * 1000UL / GOAL));
  drawTitle("ACTIVITY");
  char buffer[24];
  snprintf(buffer, sizeof(buffer), "%lu",
           static_cast<unsigned long>(model.steps));
  // Five digits are too wide for the clock numerals at this height.
  if (canvas_.fontTextWidth(WatchAssets::LakeClock62, buffer) <= 176) {
    textAt(WatchAssets::LakeClock62, buffer, 120, 68);
  } else {
    textAt(WatchAssets::Bold36, buffer, 120, 80);
  }
  textAt(WatchAssets::Ui16, "STEPS  OF 10,000", 120, 122);
  canvas_.fillRect(70, 144, 100, 1);
  // About 0.74 m and 0.041 kcal a step.
  const uint32_t metres = model.steps * 74 / 100;
  snprintf(buffer, sizeof(buffer), "%lu.%lu KM",
           static_cast<unsigned long>(metres / 1000),
           static_cast<unsigned long>(metres % 1000 / 100));
  textAt(WatchAssets::LakeReading18, buffer, 74, 158);
  snprintf(buffer, sizeof(buffer), "%lu KCAL",
           static_cast<unsigned long>(model.steps * 41 / 1000));
  textAt(WatchAssets::LakeReading18, buffer, 165, 158);
  canvas_.fillRect(112, 154, 2, 22);
}

// Find Phone app: opening it rings the phone, select stops or rings again.
void WatchUi::drawFindPhone(const WatchUiModel& model) {
  const bool ringing = model.find_phone_active;
  drawTitle("FIND PHONE");

  // A phone, 40 x 68, with sound waves either side while it rings.
  constexpr int16_t PHONE_X = 100;
  constexpr int16_t PHONE_Y = 58;
  constexpr int16_t PHONE_W = 40;
  constexpr int16_t PHONE_H = 68;
  canvas_.fillRect(PHONE_X + 2, PHONE_Y, PHONE_W - 4, PHONE_H);
  canvas_.fillRect(PHONE_X, PHONE_Y + 2, PHONE_W, PHONE_H - 4);
  canvas_.fillRect(PHONE_X + 1, PHONE_Y + 1, PHONE_W - 2, PHONE_H - 2);
  canvas_.fillRect(PHONE_X + 4, PHONE_Y + 9, PHONE_W - 8, PHONE_H - 20, false);
  canvas_.fillRect(116, PHONE_Y + 4, 8, 2, false);    // speaker
  canvas_.fillCircle(120, PHONE_Y + PHONE_H - 6, 2, false);  // button
  if (ringing) {
    const int16_t center_y = PHONE_Y + PHONE_H / 2;
    for (int16_t wave = 0; wave < 3; ++wave) {
      const float radius = 30.0f + wave * 9.0f;
      for (int16_t step = -56; step <= 56; ++step) {
        const float angle = step * 0.01f;  // about +-32 degrees
        const int16_t dx = static_cast<int16_t>(lroundf(cosf(angle) * radius));
        const int16_t dy = static_cast<int16_t>(lroundf(sinf(angle) * radius));
        for (int16_t thick = 0; thick < 3; ++thick) {
          canvas_.pixel(120 + dx + thick, center_y + dy);
          canvas_.pixel(120 - dx - thick, center_y + dy);
        }
      }
    }
  }

  const char* state = ringing                      ? "RINGING"
                      : model.bluetooth_connected ? "NOT RINGING"
                                                  : "NOT CONNECTED";
  textAt(WatchAssets::LakeDate20, state, 120, 142);
  const char* hint = ringing ? "Stops by itself in 2 min"
                     : model.bluetooth_connected
                         ? "Ring it again any time"
                         : "Connect the phone first";
  canvas_.centeredFittedFontText(WatchAssets::Ui16, hint, 120,
                                 172 - peek::capOffset(WatchAssets::Ui16),
                                 184);
}

// Camera app: a remote shutter for the phone's camera screen.
void WatchUi::drawCamera(const WatchUiModel& model) {
  drawTitle("CAMERA");
  const CameraState state = model.camera_state;
  const bool ready = state == CameraState::Ready || state == CameraState::Saved;

  // Viewfinder corners.
  constexpr int16_t L = 56, T = 52, R = 184, B = 146, ARM = 14;
  canvas_.fillRect(L, T, ARM, 3);
  canvas_.fillRect(L, T, 3, ARM);
  canvas_.fillRect(R - ARM + 1, T, ARM, 3);
  canvas_.fillRect(R - 2, T, 3, ARM);
  canvas_.fillRect(L, B - 2, ARM, 3);
  canvas_.fillRect(L, B - ARM + 1, 3, ARM);
  canvas_.fillRect(R - ARM + 1, B - 2, ARM, 3);
  canvas_.fillRect(R - 2, B - ARM + 1, 3, ARM);

  // Shutter: solid when the phone is ready, an outline otherwise, with
  // what Select does written on it.
  constexpr int16_t CX = 120, CY = 99;
  canvas_.fillCircle(CX, CY, 26);
  canvas_.fillCircle(CX, CY, 22, false);
  if (ready) {
    canvas_.fillCircle(CX, CY, 22);
    textAt(WatchAssets::Ui16, "SNAP", CX, CY - 6, false);
  } else if ((state == CameraState::Closed || state == CameraState::Error) &&
             model.bluetooth_connected) {
    textAt(WatchAssets::Ui16, "OPEN", CX, CY - 6);
  } else if (state == CameraState::Countdown) {
    char seconds[6];
    snprintf(seconds, sizeof(seconds), "%u", model.camera_number);
    textAt(WatchAssets::LakeDate20, seconds, CX, CY - 7);
  }

  char line[24];
  const char* status = line;
  switch (state) {
    case CameraState::Opening:
      status = "OPENING...";
      break;
    case CameraState::Ready:
      status = "READY";
      break;
    case CameraState::Countdown:
      snprintf(line, sizeof(line), "IN %u S", model.camera_number);
      break;
    case CameraState::Saved:
      snprintf(line, sizeof(line), "SAVED  %u", model.camera_number);
      break;
    case CameraState::Error:
      status = model.camera_detail[0] != '\0' ? model.camera_detail : "FAILED";
      break;
    default:
      status = model.bluetooth_connected ? "CLOSED" : "NOT CONNECTED";
      break;
  }
  // Long phone messages drop to the smaller font rather than being cut.
  const BitmapFont& status_font =
      canvas_.fontTextWidth(WatchAssets::LakeReading18, status) <= 176
          ? WatchAssets::LakeReading18
          : WatchAssets::Ui16;
  canvas_.centeredFittedFontText(status_font, status, 120,
                                 160 - peek::capOffset(status_font), 184);

  char timer[24];
  if (model.camera_timer_seconds == 0) {
    snprintf(timer, sizeof(timer), "TIMER OFF");
  } else {
    snprintf(timer, sizeof(timer), "TIMER %u S", model.camera_timer_seconds);
  }
  textAt(WatchAssets::Ui16, timer, 120, 182);
}

void WatchUi::drawSettings(const WatchUiModel& model) {
  static constexpr const char* LABELS[SETTING_COUNT] = {
      "BLUETOOTH",  "QUIET",      "LED RING",    "VIBRATION",
      "ALERT TONE", "SECURE LINK", "FORGET PHONE",
  };
  if (selected_setting_ >= SETTING_COUNT) {
    selected_setting_ = 0;
  }
  // Scroll just far enough to keep the selected row in the window.
  if (selected_setting_ < settings_top_) {
    settings_top_ = selected_setting_;
  } else if (selected_setting_ >= settings_top_ + SETTING_VISIBLE) {
    settings_top_ =
        static_cast<uint8_t>(selected_setting_ - SETTING_VISIBLE + 1);
  }
  if (settings_top_ > SETTING_COUNT - SETTING_VISIBLE) {
    settings_top_ = SETTING_COUNT - SETTING_VISIBLE;
  }

  // The position goes in the title, where scroll arrows used to be.
  char title[20];
  snprintf(title, sizeof(title), "SETTINGS  %u/%u", selected_setting_ + 1,
           SETTING_COUNT);
  drawTitle(title);

  constexpr int16_t LABEL_X = 40;
  constexpr int16_t VALUE_RIGHT = 198;
  constexpr int16_t SWITCH_X = 168;
  for (uint8_t row = 0; row < SETTING_VISIBLE; ++row) {
    const uint8_t index = static_cast<uint8_t>(settings_top_ + row);
    const int16_t top = static_cast<int16_t>(52 + row * 28);
    const bool selected = inside_ && index == selected_setting_;
    if (selected) {
      drawPill(26, top - 6, 188, 26);
    }
    const char* label = (index == SETTING_FORGET_PHONE && forget_armed_)
                            ? "FORGET PHONE?"
                            : LABELS[index];
    leftTextAt(WatchAssets::Ui16, label, LABEL_X, top + 2, !selected);
    const char* value = nullptr;
    switch (index) {
      case SETTING_BLUETOOTH:
        value = model.bluetooth_connected ? "LINK"
                : model.bluetooth_enabled ? "ON"
                                          : "OFF";
        break;
      case SETTING_QUIET:
        drawSwitch(SWITCH_X, top - 1, model.quiet_mode, selected);
        break;
      case SETTING_LED_RING:
        drawSwitch(SWITCH_X, top - 1, model.led_ring_on, selected);
        break;
      case SETTING_VIBRATION:
        drawSwitch(SWITCH_X, top - 1, model.vibration_on, selected);
        break;
      case SETTING_ALERT_TONE:
        value = TONE_NAMES[model.alert_tone < TONE_NAME_COUNT
                               ? model.alert_tone
                               : 0];
        break;
      case SETTING_SECURE_LINK:
        if (model.secure_link_available) {
          drawSwitch(SWITCH_X, top - 1, model.secure_link, selected);
        } else {
          value = "N/A";
        }
        break;
      case SETTING_FORGET_PHONE:
        value = !model.phone_bonded ? "--" : forget_armed_ ? "YES" : "";
        break;
      default:
        break;
    }
    if (value != nullptr) {
      rightTextAt(WatchAssets::Ui16, value, VALUE_RIGHT, top + 2, !selected);
    }
  }
}
