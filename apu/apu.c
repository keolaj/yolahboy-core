#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "apu.h"

static bool duty_cycles[4][8] = {
	{ 0, 0, 0, 0, 0, 0, 0, 1 },
	{ 1, 0, 0, 0, 0, 0, 0, 1 },
	{ 1, 0, 0, 0, 0, 1, 1, 1 },
	{ 0, 1, 1, 1, 1, 1, 1, 0 }
};


void init_apu(Apu* apu, int sample_rate, int buffer_size) {
	memset(apu, 0, sizeof(Apu)); // This resets all Apu registers and controls
	
	apu->buffer = (float*)malloc(sizeof(float) * buffer_size * 2); // Allocate main buffers
	if (apu->buffer == NULL) {
		return;
	}

	memset(apu->buffer, 0, buffer_size * 2 * sizeof(float));

	apu->lfsr = 0x7FFF;

	apu->buffer_size = buffer_size;
	apu->sample_rate = sample_rate;
	apu->hp_charge_factor = (float)pow(0.999958, 4194304.0 / (double)sample_rate);
}

void apu_power_off(Apu* apu) {
	apu->nr52 = 0;
	apu->nr51 = 0;
	apu->nr50 = 0;
	apu->nr10 = 0; apu->nr11 = 0; apu->nr12 = 0; apu->nr13 = 0; apu->nr14 = 0;
	apu->nr21 = 0; apu->nr22 = 0; apu->nr23 = 0; apu->nr24 = 0;
	apu->nr30 = 0; apu->nr31 = 0; apu->nr32 = 0; apu->nr33 = 0; apu->nr34 = 0;
	apu->nr41 = 0; apu->nr42 = 0; apu->nr43 = 0; apu->nr44 = 0;
	apu->sweep_enabled = false;
	apu->sweep_period = 0;
	apu->sweep_negate = false;
	apu->sweep_shift = 0;
	apu->sweep_negate_used = false;
	memset(apu->channel, 0, sizeof(apu->channel));
}

void destroy_apu(Apu* apu) {
	if (apu->buffer != NULL) free(apu->buffer);
}

static int calc_sweep_freq(Apu* apu) {
	int delta = apu->sweep_freq_shadow >> apu->sweep_shift;
	int new_freq = apu->sweep_negate ? ((int)apu->sweep_freq_shadow - delta) : ((int)apu->sweep_freq_shadow + delta);
	if (apu->sweep_negate) apu->sweep_negate_used = true;
	if (new_freq > 2047) {
		apu->channel[0].enabled = false;
	}
	return new_freq;
}

void div_apu_step(Apu* apu, u8 cycles) {
	apu->div_apu_internal += cycles;
	while (apu->div_apu_internal >= 8192) {
		apu->div_apu_internal -= 8192;
		int step = apu->div_apu_counter;
		++apu->div_apu_counter;
		if (apu->div_apu_counter == 8) apu->div_apu_counter = 0;

		// Timer Controls
		if ((step & 1) == 0) { // length timer (steps 0, 2, 4, 6)
			for (int i = 0; i < 4; ++i) {
				u16 max_len = (i == 2) ? 256 : 64;
				if (apu->channel[i].length_enabled && apu->channel[i].length_timer < max_len) {
					++apu->channel[i].length_timer;
					if (apu->channel[i].length_timer >= max_len) {
						apu->channel[i].enabled = false;
					}
				}
			}
		}
		if (step == 7) { // envelope timer (channels 1, 2, 4 only)
			for (int i = 0; i < 4; ++i) {
				if (i == 2 || !apu->channel[i].enabled || apu->channel[i].env_sweep_pace == 0) {
					continue;
				}
				if (apu->channel[i].env_timer > 0) {
					--apu->channel[i].env_timer;
				}
				if (apu->channel[i].env_timer == 0) {
					apu->channel[i].env_timer = apu->channel[i].env_sweep_pace;
					if (!apu->channel[i].env_dir) { // decreasing volume envelope
						if (apu->channel[i].volume > 0) {
							--apu->channel[i].volume;
						}
					}
					else {
						if (apu->channel[i].volume < 0xF) {
							++apu->channel[i].volume;
						}
					}
				}
			}
		}
		if (step == 2 || step == 6) { // channel 1 frequency sweep
			if (apu->sweep_timer > 0) --apu->sweep_timer;
			if (apu->sweep_timer == 0) {
				apu->sweep_timer = (apu->sweep_period > 0) ? apu->sweep_period : 8;
				if (apu->sweep_enabled && apu->sweep_period > 0) {
					int new_freq = calc_sweep_freq(apu);
					if (new_freq <= 2047 && apu->sweep_shift > 0) {
						if (new_freq < 0) new_freq = 0;
						apu->sweep_freq_shadow = (u16)new_freq;
						apu->nr13 = (u8)(new_freq & 0xFF);
						apu->nr14 = (u8)((apu->nr14 & 0xF8) | ((new_freq >> 8) & 0x07));
						apu->channel[0].frequency = (2048 - new_freq) * 4;
						calc_sweep_freq(apu);
					}
				}
			}
		}
	}
}

// CHANNEL FUNCTIONS
void trigger_channel(Channel* channel) {
	channel->enabled = channel->dac_enable;
	channel->frequency_timer = (channel->frequency > 0) ? channel->frequency : 4;
	channel->volume = channel->env_initial_volume;
	if (channel->length_timer >= 64) channel->length_timer = 0;
	channel->env_timer = (channel->env_sweep_pace > 0) ? channel->env_sweep_pace : 8;
}

void trigger_channel_1(Apu* apu) {
	trigger_channel(&apu->channel[0]);
	apu->sweep_freq_shadow = (u16)(apu->nr13 | ((apu->nr14 & 0x07) << 8));
	apu->sweep_timer = (apu->sweep_period > 0) ? apu->sweep_period : 8;
	apu->sweep_enabled = (apu->sweep_period > 0 || apu->sweep_shift > 0);
	apu->sweep_negate_used = false;
	if (apu->sweep_shift > 0) {
		calc_sweep_freq(apu);
	}
}

void trigger_channel_3(Channel* channel) {
	channel->enabled = channel->dac_enable;
	channel->frequency_timer = (channel->frequency > 0) ? channel->frequency : 2;
	if (channel->length_timer >= 256) channel->length_timer = 0;
}

void channel_1_step(Apu* apu, u8 cycles) {
	if (apu->channel[0].enabled) {
		apu->channel[0].frequency_timer -= cycles;
		int freq = (apu->channel[0].frequency > 0) ? apu->channel[0].frequency : 4;
		while (apu->channel[0].frequency_timer <= 0) {
			apu->channel[0].frequency_timer += freq;
			apu->channel[0].wave_index = (apu->channel[0].wave_index + 1) & 7;
		}
	}
}

float channel_1_sample(Apu* apu) {
	if (!apu->channel[0].dac_enable) return 0.0f;
	int dac_in = (apu->channel[0].enabled && duty_cycles[apu->channel[0].wave_select & 3][apu->channel[0].wave_index & 7]) ? apu->channel[0].volume : 0;
	return ((float)dac_in / 7.5f) - 1.0f;
}

void channel_2_step(Apu* apu, u8 cycles) {
	if (apu->channel[1].enabled) {
		apu->channel[1].frequency_timer -= cycles;
		int freq = (apu->channel[1].frequency > 0) ? apu->channel[1].frequency : 4;
		while (apu->channel[1].frequency_timer <= 0) {
			apu->channel[1].frequency_timer += freq;
			apu->channel[1].wave_index = (apu->channel[1].wave_index + 1) & 7;
		}
	}
}
float channel_2_sample(Apu* apu) {
	if (!apu->channel[1].dac_enable) return 0.0f;
	int dac_in = (apu->channel[1].enabled && duty_cycles[apu->channel[1].wave_select & 3][apu->channel[1].wave_index & 7]) ? apu->channel[1].volume : 0;
	return ((float)dac_in / 7.5f) - 1.0f;
}

void step_lfsr(Apu* apu) {
	//bool result = ((apu->lfsr & 2) >> 1) != (apu->lfsr & 1);
	u8 res = apu->lfsr & 1;
	res ^= (apu->lfsr >> 1) & 1;
	apu->lfsr >>= 1;
	apu->lfsr |= (res << 14);
	
	if (apu->lfsr_width) {
		apu->lfsr &= ~(1 << 6);	
		apu->lfsr |= (res << 6);
	}
}

void channel_3_step(Apu* apu, u8 cycles) {
	if (apu->channel[2].enabled) {
		apu->channel[2].frequency_timer -= cycles;
		int freq = (apu->channel[2].frequency > 0) ? apu->channel[2].frequency : 2;
		while (apu->channel[2].frequency_timer <= 0) {
			apu->channel[2].frequency_timer += freq;
			apu->channel[2].wave_index = (apu->channel[2].wave_index + 1) & 31;
		}
	}
}

u8 read_wave_ram(Apu* apu, u8 position) {
	u8 index = position / 2;
	u8 val = 0;
	if (position % 2 == 0) {
		val = (apu->wave_pattern_ram[index] & 0b11110000) >> 4;
	}
	else {
		val = apu->wave_pattern_ram[index] & 0b00001111;
	}
	return val;
}

float channel_3_sample(Apu* apu) {
	if (!apu->channel[2].dac_enable) return 0.0f;
	int dac_in = 0;
	if (apu->channel[2].enabled) {
		u8 shift = (apu->channel[2].volume == 0) ? 4 : (apu->channel[2].volume - 1);
		dac_in = read_wave_ram(apu, apu->channel[2].wave_index) >> shift;
	}
	return ((float)dac_in / 7.5f) - 1.0f;
}

void channel_4_step(Apu* apu, u8 cycles) {
	if (apu->channel[3].enabled && apu->lfsr_clock_shift < 14) {
		apu->channel[3].frequency_timer -= cycles;
		int freq = (apu->channel[3].frequency > 0) ? apu->channel[3].frequency : 8;
		while (apu->channel[3].frequency_timer <= 0) {
			apu->channel[3].frequency_timer += freq;
			step_lfsr(apu);
		}
	}
}

float channel_4_sample(Apu* apu) {
	if (!apu->channel[3].dac_enable) return 0.0f;
	int dac_in = 0;
	if (apu->channel[3].enabled) {
		if (apu->channel[3].volume > 0xF || apu->channel[3].volume < 0) {
			apu->channel[3].volume = 0x0;
		}
		dac_in = (apu->lfsr & 0x1) ? 0 : apu->channel[3].volume;
	}
	return ((float)dac_in / 7.5f) - 1.0f;
}

static inline float clampf(float x, float lower, float upper) {
	if (x < lower) return lower;
	if (x > upper) return upper;
	return x;
}

// BUFFER FUNCTIONS
void write_channels_to_buffer(Apu* apu) {
	float avg_l = (apu->mix_accum_cycles > 0) ? (float)(apu->mix_accum_left / apu->mix_accum_cycles) : 0.0f;
	float avg_r = (apu->mix_accum_cycles > 0) ? (float)(apu->mix_accum_right / apu->mix_accum_cycles) : 0.0f;
	apu->mix_accum_left = 0.0;
	apu->mix_accum_right = 0.0;
	apu->mix_accum_cycles = 0;

	// High-pass DC blocker (prevents clicks/pops on channel enable/disable)
	float out_l = avg_l - apu->hp_capacitor_left;
	apu->hp_capacitor_left = avg_l - out_l * apu->hp_charge_factor;
	float out_r = avg_r - apu->hp_capacitor_right;
	apu->hp_capacitor_right = avg_r - out_r * apu->hp_charge_factor;

	apu->buffer[apu->buffer_position * 2] = clampf(out_l, -1.0f, 1.0f);
	apu->buffer[(apu->buffer_position * 2) + 1] = clampf(out_r, -1.0f, 1.0f);
	++apu->buffer_position;
}

void handle_buffers(Apu* apu, u8 cycles) {
	float left = 0.0f;
	float right = 0.0f;
	if (apu->nr52 & 0b10000000) {
		float ch1 = channel_1_sample(apu);
		float ch2 = channel_2_sample(apu);
		float ch3 = channel_3_sample(apu);
		float ch4 = channel_4_sample(apu);

		if (apu->nr51 & 0x10) left += ch1;
		if (apu->nr51 & 0x20) left += ch2;
		if (apu->nr51 & 0x40) left += ch3;
		if (apu->nr51 & 0x80) left += ch4;

		if (apu->nr51 & 0x01) right += ch1;
		if (apu->nr51 & 0x02) right += ch2;
		if (apu->nr51 & 0x04) right += ch3;
		if (apu->nr51 & 0x08) right += ch4;

		float left_vol = (float)(((apu->nr50 >> 4) & 7) + 1) / 8.0f;
		float right_vol = (float)((apu->nr50 & 7) + 1) / 8.0f;
		left = (left * 0.25f) * left_vol;
		right = (right * 0.25f) * right_vol;
	}
	apu->mix_accum_left += (double)left * cycles;
	apu->mix_accum_right += (double)right * cycles;
	apu->mix_accum_cycles += cycles;

	apu->sample_counter += (apu->sample_rate * (cycles));
	while (apu->sample_counter >= 1048576 * 4) {
		apu->sample_counter -= 1048576 * 4;
		write_channels_to_buffer(apu);
		if (apu->buffer_position >= apu->buffer_size) {
			apu->buffer_position = 0;
			apu->buffer_full = true;
		}
	}
}

float* get_buffer(Apu* apu) {
	return apu->buffer;
}

void apu_step(Apu* apu, u8 cycles) {
	apu->buffer_full = false;
	if (apu->nr52 & 0b10000000) { // audio enabled
		div_apu_step(apu, cycles);

		channel_1_step(apu, cycles);
		channel_2_step(apu, cycles);
		channel_3_step(apu, cycles);
		channel_4_step(apu, cycles);
	}
	handle_buffers(apu, cycles);
	apu->clock += cycles;
}

