// The home screen and its apps. The platform calls these; they call plat.h.
#pragma once
#include <stdint.h>

enum { DOWN, MOVE, UP };

typedef struct {
    void (*open)(uint64_t now);
    void (*touch)(int type, int x, int y, uint64_t now);
    int (*draw)(uint64_t now, int force); // 1 if it changed the picture
} App;

extern const App home_app, clock_app, g2048_app, weather_app, monitor_app, code_app, settings_app, web_app, snake_app, hue_app, draw_app;
enum { HOME, CLOCK, G2048, WEATHER, MONITOR, CODE, SETTINGS, WEB, SNAKE, HUE, DRAW, APPS };
void hue_poll(uint64_t now, int watched); // watched: 1 while the lights are on the screen
void hue_bulb(int cx, int cy, float s, uint32_t c, int a);
int snake_over(void); // for the tests
int app_on(int which);            // 0 if it was switched off in Settings: then it is not on the home screen
void app_set(int which, int on);
int home_card(int i, const char **name, uint32_t *color); // the app on card i, whether on or off; -1 after the last
extern const char *const app_names[APPS]; // for the command line

void app_start(int which, uint64_t now);
void app_switch(int which);
int app_current(void);
void app_touch(int type, int x, int y, uint64_t now);
void app_line(const char *line); // one line of text from the PC bridge
void weather_line(const char *line);
int weather_place(const char *text); // latitude, longitude and name: where the frame is. 0 if that is not a place
const char *weather_at(int lon); // where the frame is, in degrees; "" if it was not told
int weather_say(char *out, int size); // the forecast, to be read out. 0 if there is none
void weather_days(int x, int y, int w); // five days side by side, 140 high
int weather_news(void); // another number after each change
int weather_card(int x, int y, int w, int h, int in, int alpha); // on the home screen. 0 if there is nothing to show
void weather_poll(uint64_t now, int calm);
void code_line(const char *line);
void weather_row(int cx, int y);
void weather_icon(float cx, float cy, float s, int code, int day);
int app_turned(void); // 1 if it was upside down last time, for the first picture
int app_tilt(int up, uint64_t now); // up: -1000 to 1000, gravity along the screen. 1 when upside down
int app_secret(void); // 1 while a password is being typed: keep touches out of the log
int settings_secret(void);
int code_secret(void);
void app_redraw(void);              // draw everything next time
int app_draw(uint64_t now); // times are microseconds from any fixed point

// For a change to a small part of the picture: ask for each part, the most urgent first.
void redraw(int x, int y, int w, int h);
void redraw_all(void);
int redraw_next(int force); // in draw: limits drawing to the next part, 0 if there is none

// The keyboard fills the screen from KB_Y down.
enum { K_SHIFT = 1, K_BACK, K_SYM, K_SEND, K_HIDE, KB_Y = 440 };
void keys_reset(void);
int keys_down(int x, int y, uint64_t now); // the character, or one of the above; 0 between the keys
void keys_up(void);
int keys_repeat(uint64_t now); // 1 each time a held Delete should delete again
void keys_draw(const char *send, const char *hide, uint32_t color, uint32_t lit, int dim);

void draw_home_button(int a, int pressed);
int hits(int x, int y, int rx, int ry, int rw, int rh);
char *put_num(char *s, unsigned v, int min_digits); // returns the end
void sky(int minute_of_day, uint32_t *top, uint32_t *bottom);

// The screensaver. It lies over the app that is open.
enum { SAVER_OFF, SAVER_WEATHER, SAVER_NEWS, SAVER_SHOW, SAVERS };
int saver_which(int to);   // -1 only asks
int saver_minutes(int to); // without a touch, until it starts. 0 only asks
int saver_on(void);
void saver_show(uint64_t now);
void saver_awake(uint64_t now); // as if touched
void saver_poll(uint64_t now, int allowed);
int saver_touch(int type, uint64_t now); // 1 if the touch was for the saver
int saver_draw(uint64_t now, int force);
void show_open(uint64_t now); // the full program, still being tried out
int show_draw(uint64_t now, int force);
int weather_code(void);
void weather_hours(int x, int y, int w); // the next twelve, 145 high
void news_open(uint64_t now);
int news_draw(uint64_t now, int force);
enum { ANCHORS = 8 };
void news_anchor(int who, float cx, float cy, float s, int mouth, int blink, float hx, float hy);

void web_lost(void); // before http_get, when the Web app does not show
int web_busy(void); // still loading or rolling
void web_go(const char *url);
void web_show(const char *html, int n);

// 2048 rules, separate from drawing so they can be tested on the PC.
typedef struct { uint8_t from, to, val, merged; } Slide;
int g2048_move(uint8_t cells[16], int dir, Slide *s, int *count, unsigned *gain); // 1 if anything moved
int g2048_stuck(const uint8_t cells[16]);
