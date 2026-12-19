
// Nes_Emu 0.7.0. http://www.slack.net/~ant/

#include "Nes_Cart.h"
#include "../../nes_header.h"

#include <stdlib.h>
#include <string.h>

/* Copyright (C) 2004-2006 Shay Green. This module is free software; you
can redistribute it and/or modify it under the terms of the GNU Lesser
General Public License as published by the Free Software Foundation; either
version 2.1 of the License, or (at your option) any later version. This
module is distributed in the hope that it will be useful, but WITHOUT ANY
WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS
FOR A PARTICULAR PURPOSE. See the GNU Lesser General Public License for
more details. You should have received a copy of the GNU Lesser General
Public License along with this module; if not, write to the Free Software
Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA 02111-1307 USA */

#include "blargg_source.h"

char const Nes_Cart::not_ines_file [] = "Not an iNES file";

Nes_Cart::Nes_Cart()
{
	prg_ = NULL;
	chr_ = NULL;
	clear();
}

Nes_Cart::~Nes_Cart()
{
	clear();
}

void Nes_Cart::clear()
{
	if ( prg_ )
		free( prg_ );
	prg_ = NULL;
	
	if ( chr_ )
		free( chr_ );
	chr_ = NULL;
	
	prg_size_ = 0;
	chr_size_ = 0;
	mapper = 0;
	pal_ = false;
}

long Nes_Cart::round_to_bank_size( long n )
{
	n += bank_size - 1;
	return n - n % bank_size;
}

const char * Nes_Cart::resize_prg( long size )
{
	if ( size != prg_size_ )
	{
		// padding allows CPU to always read operands of instruction, which
		// might go past end of data
		void* p = realloc( prg_, round_to_bank_size( size ) + 2 );
		CHECK_ALLOC( p || !size );
		prg_ = (uint8_t*) p;
		prg_size_ = size;
	}
	return 0;
}

const char * Nes_Cart::resize_chr( long size )
{
	if ( size != chr_size_ )
	{
		void* p = realloc( chr_, round_to_bank_size( size ) );
		CHECK_ALLOC( p || !size );
		chr_ = (uint8_t*) p;
		chr_size_ = size;
	}
	return 0;
}

// iNES reading

const char * Nes_Cart::load_ines( Auto_File_Reader in, bool pal )
{
	RETURN_ERR( in.open() );

	uint8_t data [BB_NES_HEADER_BYTES];
	uint64_t file_size = in->remain();
	RETURN_ERR( in->read( data, sizeof data ) );

	bb_nes_header h;
	if ( !bb_nes_header_read( data, sizeof data, file_size, &h ) )
		return not_ines_file;
	if ( !bb_nes_layout_supported( &h ) )
		return "Unsupported cartridge layout";
	set_mapper( h.flags6, h.flags7 );
	pal_ = pal;

	if ( h.trainer_bytes )
		RETURN_ERR( in->skip( h.trainer_bytes ) );

	RETURN_ERR( resize_prg( h.prg_bytes ) );
	RETURN_ERR( resize_chr( h.chr_bytes ) );
	
	RETURN_ERR( in->read( prg(), prg_size() ) );
	RETURN_ERR( in->read( chr(), chr_size() ) );
	
	return 0;
}
