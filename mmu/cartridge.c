#include <stdlib.h>
#include "cartridge.h"

#define BANK_SELECT_HIGH 0x7FFF
#define BANK_SELECT_LOW 0x6000
#define RAM_BANK_HIGH 0x5FFF
#define RAM_BANK_LOW 0x4000
#define RAM_ENABLE_HIGH 0x1FFF
#define RAM_ENABLE_LOW 0x0000
#define ROM_BANK_HIGH 0x3FFF
#define ROM_BANK_LOW 0x2000

bool cart_has_battery(u8 type) {
	return type == MBC1_RAM_BATTERY ||
		type == MBC3_TIMER_BATTERY ||
		type == MBC3_TIMER_RAM_BATTERY ||
		type == MBC3_RAM_BATTERY;
}

bool cart_has_rtc(u8 type) {
	return type == MBC3_TIMER_BATTERY || type == MBC3_TIMER_RAM_BATTERY;
}

void cart_step(Cartridge* cart, u8 cycles) {
	if (cart == NULL || !cart_has_rtc(cart->type)) return;
	if (cart->rtc.days_high & 0x40) return; // halted

	cart->rtc.cycle_counter += cycles;
	while (cart->rtc.cycle_counter >= 4194304) {
		cart->rtc.cycle_counter -= 4194304;
		cart->rtc.seconds = (cart->rtc.seconds + 1) & 0x3F;
		if (cart->rtc.seconds == 60) {
			cart->rtc.seconds = 0;
			cart->rtc.minutes = (cart->rtc.minutes + 1) & 0x3F;
			if (cart->rtc.minutes == 60) {
				cart->rtc.minutes = 0;
				cart->rtc.hours = (cart->rtc.hours + 1) & 0x1F;
				if (cart->rtc.hours == 24) {
					cart->rtc.hours = 0;
					u16 days = (u16)cart->rtc.days_low | (u16)((cart->rtc.days_high & 1) << 8);
					++days;
					if (days >= 512) {
						days = 0;
						cart->rtc.days_high |= 0x80;
					}
					cart->rtc.days_low = (u8)(days & 0xFF);
					cart->rtc.days_high = (u8)((cart->rtc.days_high & 0xFE) | ((days >> 8) & 1));
				}
			}
		}
	}
}

u8 cart_read8(Cartridge* cart, u16 address) {
	if (cart->rom == NULL || cart->rom_size <= 0) return 0xFF;
	switch (cart->type) {
	case ROM_ONLY: {
		if (address < 0x8000) {
			return cart->rom[address];
		}
		return 0xFF;
	}
	case MBC1:
	case MBC1_RAM:
	case MBC1_RAM_BATTERY: {
		if (address < 0x4000) { // bank 0
			if (cart->banking_mode == BANKMODESIMPLE) {
				return cart->rom[address];
			}
			else {
				u8 current_bank = (cart->ram_bank << 5);
				u8 num_banks = (cart->rom_size / BANKSIZE);
				current_bank &= (num_banks - 1);
				int offset = current_bank * BANKSIZE;
				return cart->rom[offset + address];
			}
		}
		if (address < 0x8000) { // selectable rom bank (this is working so far)
			u8 current_bank = cart->rom_bank;
			u8 num_banks = (cart->rom_size / BANKSIZE);
			current_bank |= (cart->ram_bank << 5);
			current_bank &= (num_banks - 1);

			int offset = current_bank * BANKSIZE;
			u16 newaddr = address - 0x4000;
			return cart->rom[offset + newaddr];
		}
		if (address >= 0xA000 && address < 0xC000) { // ram read
			if (cart->ram_enabled && cart->ram != NULL) {
				int newaddr = address - 0xA000;
				if (cart->banking_mode == BANKMODEADVANCED) {
					int num_banks = cart->ram_size / 0x2000;
					int current_bank = cart->ram_bank & (num_banks - 1);
					int offset = (current_bank * 0x2000);
					newaddr += offset;
					return cart->ram[newaddr];
				}
				else {
					return cart->ram[newaddr];
				}
			}
			else { // if ram disabled return 0xFF
				return 0xFF;
			}
		}
		return 0xFF;
	}
	case MBC3_TIMER_BATTERY:
	case MBC3_TIMER_RAM_BATTERY:
	case MBC3:
	case MBC3_RAM:
	case MBC3_RAM_BATTERY: {
		switch (address & 0xF000) {
		case 0x0000:
		case 0x1000:
		case 0x2000:
		case 0x3000:
			return cart->rom[address];
		case 0x4000:
		case 0x5000:
		case 0x6000:
		case 0x7000:
		{
			u32 num_banks = (u32)(cart->rom_size / BANKSIZE);
			u32 current_bank = cart->rom_bank;
			if (current_bank == 0) current_bank = 1;
			if (num_banks > 0) current_bank %= num_banks;

			u32 offset = current_bank * BANKSIZE;
			u16 newaddr = address - 0x4000;
			return cart->rom[offset + newaddr];
		}
		case 0xA000:
		case 0xB000:
			if (!cart->ram_enabled) {
				return 0xFF;
			}
			if (cart->ram_bank >= 0x08 && cart->ram_bank <= 0x0C) {
				if (!cart_has_rtc(cart->type)) return 0xFF;
				switch (cart->ram_bank) {
				case 0x08: return cart->rtc.latched_seconds;
				case 0x09: return cart->rtc.latched_minutes;
				case 0x0A: return cart->rtc.latched_hours;
				case 0x0B: return cart->rtc.latched_days_low;
				case 0x0C: return cart->rtc.latched_days_high;
				}
			}
			if (cart->ram != NULL && cart->ram_size > 0 && cart->ram_bank <= 0x07) {
				int num_banks = cart->ram_size / 0x2000;
				int current_bank = (num_banks > 0) ? (cart->ram_bank % num_banks) : 0;
				int offset = current_bank * 0x2000;
				int newaddr = address - 0xA000;
				return cart->ram[offset + newaddr];
			}
			return 0xFF;
		}
		return 0xFF;
	}
	}
	return 0xFF;
}

void cart_write8(Cartridge* cart, u16 address, u8 data) {

	if (address <= 0x1FFF) { // ram enable register
		cart->ram_enabled = (data & 0x0F) == 0xA;
		return;
	}
	if (address >= 0x2000 && address <= 0x3FFF) { // rom bank number
		switch (cart->type) {
		case ROM_ONLY:
			return;
		case MBC1:
		case MBC1_RAM:
		case MBC1_RAM_BATTERY:
			data = data & 0b00011111;
			if (data == 0 || data == 0x20 || data == 0x40 || data == 0x60) data += 1;
			cart->rom_bank = data;
			return;
		case MBC3_TIMER_BATTERY:
		case MBC3_TIMER_RAM_BATTERY:
		case MBC3:
		case MBC3_RAM:
		case MBC3_RAM_BATTERY:
			if (cart->num_rom_banks <= 128) data &= 0x7F;
			if (data == 0) data = 1;
			cart->rom_bank = data;
			return;
		default:
			return;
		}
	}
	if (address >= 0x4000 && address <= 0x5FFF) { // ram bank number or upper bits of rom bank number
		switch (cart->type) {
		case ROM_ONLY:
			return;
		case MBC1:
		case MBC1_RAM:
		case MBC1_RAM_BATTERY: {
			cart->ram_bank = (data & 0b00000011);
			return;
		}
		case MBC3_TIMER_BATTERY:
		case MBC3_TIMER_RAM_BATTERY:
		case MBC3:
		case MBC3_RAM:
		case MBC3_RAM_BATTERY: {
			if (data <= 0x07 || (data >= 0x08 && data <= 0x0C)) {
				cart->ram_bank = data;
			}
			return;
		}
		}
	}
	if (address >= 0x6000 && address <= 0x7FFF) { // bank mode select / RTC latch
		if (cart->type == ROM_ONLY) return;
		switch (cart->type) {
		case MBC1:
		case MBC1_RAM:
		case MBC1_RAM_BATTERY: {
			if ((data & 0b00000001) == 1) {
				cart->banking_mode = BANKMODEADVANCED;
			}
			else {
				cart->banking_mode = BANKMODESIMPLE;
			}
			return;
		}
		case MBC3_TIMER_BATTERY:
		case MBC3_TIMER_RAM_BATTERY: {
			if (cart->rtc.latch_state == 0x00 && data == 0x01) {
				cart->rtc.latched_seconds = cart->rtc.seconds;
				cart->rtc.latched_minutes = cart->rtc.minutes;
				cart->rtc.latched_hours = cart->rtc.hours;
				cart->rtc.latched_days_low = cart->rtc.days_low;
				cart->rtc.latched_days_high = cart->rtc.days_high;
			}
			cart->rtc.latch_state = data;
			return;
		}
		}
		return;
	}
	if (address >= 0xA000 && address <= 0xBFFF) { // ram / rtc write
		switch (cart->type) {
		case ROM_ONLY:
			return;
		case MBC1:
		case MBC1_RAM:
		case MBC1_RAM_BATTERY: {
			if (cart->ram_enabled && cart->ram != NULL && cart->ram_size > 0) {
				if (cart->banking_mode == BANKMODESIMPLE) {
					int newaddr = address - 0xA000;
					cart->ram[newaddr] = data;
				}
				else {
					int num_banks = cart->ram_size / 0x2000;
					int current_bank = cart->ram_bank & (num_banks - 1);
					int offset = current_bank * 0x2000;
					int newaddr = address - 0xA000;
					cart->ram[offset + newaddr] = data;
				}
			}
			return;
		}
		case MBC3_TIMER_BATTERY:
		case MBC3_TIMER_RAM_BATTERY:
		case MBC3:
		case MBC3_RAM:
		case MBC3_RAM_BATTERY: {
			if (!cart->ram_enabled) return;
			if (cart->ram_bank >= 0x08 && cart->ram_bank <= 0x0C) {
				if (!cart_has_rtc(cart->type)) return;
				switch (cart->ram_bank) {
				case 0x08: cart->rtc.seconds = data & 0x3F; cart->rtc.cycle_counter = 0; break;
				case 0x09: cart->rtc.minutes = data & 0x3F; break;
				case 0x0A: cart->rtc.hours = data & 0x1F; break;
				case 0x0B: cart->rtc.days_low = data; break;
				case 0x0C: cart->rtc.days_high = data & 0xC1; break;
				}
				return;
			}
			if (cart->ram != NULL && cart->ram_size > 0 && cart->ram_bank <= 0x07) {
				int newaddr = address - 0xA000;
				int num_banks = cart->ram_size / 0x2000;
				int current_bank = (num_banks > 0) ? (cart->ram_bank % num_banks) : 0;
				int offset = current_bank * 0x2000;
				cart->ram[offset + newaddr] = data;
			}
			return;
		}
		}
	}
}

