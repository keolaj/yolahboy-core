#include <stdlib.h>
#include <string.h>
#include "timer.h"

Timer* create_timer() {
	Timer* ret = (Timer*)malloc(sizeof(Timer));
	if (ret == NULL) {
		return NULL;
	}
	memset(ret, 0, sizeof(Timer));
	return ret;
}

void init_timer(Timer* timer) {
	memset(timer, 0, sizeof(Timer));
}

static void timer_update_edge(Emulator* emu) {
	u8 tac = emu->mmu.memory[TAC];
	bool tac_enable = (tac & (1 << 2)) != 0;
	u8 tac_mode = tac & 3;
	int bit_check = 9;
	switch (tac_mode) {
	case 0: bit_check = 9; break;
	case 1: bit_check = 3; break;
	case 2: bit_check = 5; break;
	case 3: bit_check = 7; break;
	}

	bool and_result = tac_enable && ((emu->timer.clock & (1 << bit_check)) != 0);
	if (emu->timer.old_and && !and_result) {
		if (emu->mmu.memory[TIMA] == 255) {
			emu->mmu.memory[TIMA] = 0;
			emu->timer.overflow_pending = true;
			emu->timer.overflow_delay = 4;
		}
		else {
			(emu->mmu.memory[TIMA])++;
		}
	}
	emu->timer.old_and = and_result;
}

void timer_reset_div(Emulator* emu) {
	emu->timer.clock = 0;
	emu->mmu.memory[DIV] = 0;
	timer_update_edge(emu);
}

void timer_write_tac(Emulator* emu, u8 data) {
	emu->mmu.memory[TAC] = data & 0x07;
	timer_update_edge(emu);
}

void timer_write_tima(Emulator* emu, u8 data) {
	emu->mmu.memory[TIMA] = data;
	if (emu->timer.overflow_pending) {
		emu->timer.overflow_pending = false;
		emu->timer.overflow_delay = 0;
	}
}

void timer_step(Emulator* emu, int t_cycles) {
	for (int i = 0; i < t_cycles; ++i) {
		if (emu->timer.overflow_pending) {
			--emu->timer.overflow_delay;
			if (emu->timer.overflow_delay <= 0) {
				emu->timer.overflow_pending = false;
				emu->mmu.memory[TIMA] = emu->mmu.memory[TMA];
				emu->mmu.memory[IF] |= TIMER_INTERRUPT;
			}
		}

		++emu->timer.clock;
		timer_update_edge(emu);
	}
	emu->mmu.memory[DIV] = (u8)(emu->timer.clock >> 8);
}
