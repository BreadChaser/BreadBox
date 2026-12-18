#pragma once

#include <cstring>
#include "Nes_Mapper.h"

// Magic Kid Googoo

class Mapper190: public Nes_Mapper {
	struct {
		uint8_t prg, prg_set, chr_set, chr [4];
	} regs;

public:
	Mapper190()
	{
		register_state( &regs, sizeof regs );
	}

	virtual void reset_state()
	{
		memset( &regs, 0, sizeof regs );
	}

	virtual void apply_mapping()
	{
		mirror_vert();
		enable_sram();
		set_prg_bank( 0xc000, bank_16k, 0);
		if ( regs.prg_set )
			set_prg_bank( 0x8000, bank_16k, regs.prg );
		for ( int i = 0; i < 4; i++ )
			if ( regs.chr_set & (1 << i) )
				set_chr_bank( i * 0x800, bank_2k, regs.chr [i] );
	}

	virtual void write(nes_time_t, nes_addr_t addr, int data)
	{
		switch ( addr >> 12 )
		{
			case 0x8:
			case 0x9:
			case 0xc:
			case 0xd:
				regs.prg = ( ( addr >> 11 ) & 8 ) | ( data & 7 );
				regs.prg_set = 1;
				set_prg_bank( 0x8000, bank_16k, regs.prg );
				break;
			case 0xa:
			case 0xb:
				switch ( addr & 3 )
				{
					case 0:
						regs.chr [0] = data;
						regs.chr_set |= 1;
						set_chr_bank( 0x0000, bank_2k, data );
						break;
					case 1:
						regs.chr [1] = data;
						regs.chr_set |= 2;
						set_chr_bank( 0x0800, bank_2k, data );
						break;
					case 2:
						regs.chr [2] = data;
						regs.chr_set |= 4;
						set_chr_bank( 0x1000, bank_2k, data );
						break;
					case 3:
						regs.chr [3] = data;
						regs.chr_set |= 8;
						set_chr_bank( 0x1800, bank_2k, data );
						break;
				}
				break;
		}
	}
};

