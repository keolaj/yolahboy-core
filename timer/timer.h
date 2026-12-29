#pragma once
#include "../global_definitions.h"

void init_timer(Timer* timer);
void timer_step(Emulator* emu, int t_cycles);
void timer_reset_div(Emulator* emu);
void timer_write_tac(Emulator* emu, u8 data);
void timer_write_tima(Emulator* emu, u8 data);