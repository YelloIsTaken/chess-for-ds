#ifndef MODES_H
#define MODES_H

#include <stdbool.h>

void play_vs_cpu(void);
void play_local(void);
void lichess_menu(void);
// Plays a lichess game until it ends or the user leaves.
void online_game(const char *game_id);
// daily = true for the daily puzzle, else a new puzzle
void puzzle_mode(bool daily);
void help_screen(void);

// Shared helper: shows a progress message on the bottom screen
void progress_msg(const char *msg);
// Connects WiFi using config.ini or the console's saved settings
#include <stddef.h>
bool ensure_wifi(char *err, size_t errlen);

#endif
