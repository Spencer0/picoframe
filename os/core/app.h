// The home screen and its apps. The platform calls these; they call plat.h.
#pragma once
#include <stdint.h>

enum { DOWN, MOVE, UP };

typedef struct {
    void (*open)(uint64_t now);
    void (*touch)(int type, int x, int y, uint64_t now);
    int (*draw)(uint64_t now, int force); // 1 if it changed the picture
} App;

extern const App home_app, clock_app, g2048_app, weather_app, monitor_app, code_app, settings_app;
enum { HOME, CLOCK, G2048, WEATHER, MONITOR, CODE, SETTINGS, APPS };
extern const char *const app_names[APPS]; // for the command line

void app_start(int which, uint64_t now);
void app_switch(int which);
int app_current(void);
void app_touch(int type, int x, int y, uint64_t now);
void app_line(const char *line); // one line of text from the PC bridge
void weather_line(const char *line);
void code_line(const char *line);
void weather_icon(float cx, float cy, float s, int code, int day);
int app_tilt(int up, uint64_t now); // up: -1000 to 1000, gravity along the screen. 1 when upside down
void app_redraw(void);              // draw everything next time
int app_draw(uint64_t now); // times are microseconds from any fixed point

void draw_home_button(int a, int pressed);
int hits(int x, int y, int rx, int ry, int rw, int rh);
char *put_num(char *s, unsigned v, int min_digits); // returns the end
void sky(int minute_of_day, uint32_t *top, uint32_t *bottom);

// 2048 rules, separate from drawing so they can be tested on the PC.
typedef struct { uint8_t from, to, val, merged; } Slide;
int g2048_move(uint8_t cells[16], int dir, Slide *s, int *count, unsigned *gain); // 1 if anything moved
int g2048_stuck(const uint8_t cells[16]);
