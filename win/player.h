/* The emulator thread of the Windows player: pacing, sound, microphone. The window only queues events and reads copies. */
#pragma once
#include <windows.h>
#include <string>
extern "C" {
#include "t10session.h"
}

struct Info { int state = T10S_BOOTING, speed = 0; bool loaded = false, held = false; uint8_t light[7] = {}; t10track track = {}; char note[160] = "", ui[T10FW_NAME] = ""; };

bool player_start(const std::string &firmware, const std::string &data, const std::string &user, const std::string &ui, int start_volume, bool resume, bool log);
void player_stop();                                     /* saves; returns when everything is written */
void player_button(int button, bool down);
void player_cycle();
void player_select(const std::string &ui);
void player_start_volume(int v);
bool player_screen(uint32_t pix[T10S_W * T10S_H], uint32_t *serial);         /* true if the picture is a new one */
void player_status(Info *s);
