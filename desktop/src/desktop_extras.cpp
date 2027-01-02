/*****************************************************************************
**  THUG desktop -- whole files next to the exe                            **
**                                                                          **
**  Used by the Pro Skater 4 career save (desktop_th4_glue.cpp). The       **
**  pause-menu Extras toggles that used to live here were removed with     **
**  that menu (Marcus, 2026-11-09).                                        **
*****************************************************************************/

#include <SDL.h>
#include <stdio.h>
#include <string.h>
#include <string>
#include <stdlib.h>
#include <dirent.h>

#include "desktop_extras.h"

namespace
{
static std::string chemin( const char *nom = "thug_extras.txt" )
{
	char *base = SDL_GetBasePath();
	std::string p = std::string( base ? base : "" ) + nom;
	SDL_free( base );
	return p;
}

}

extern "C" void *extras_file_read( const char *file, unsigned *size )
{
	*size = 0;
	FILE *f = fopen( chemin( file ).c_str(), "rb" );
	if( !f ) return NULL;
	fseek( f, 0, SEEK_END );
	const long n = ftell( f );
	fseek( f, 0, SEEK_SET );
	void *d = n > 0 ? malloc( (size_t)n ) : NULL;
	if( d && fread( d, 1, (size_t)n, f ) != (size_t)n ) { free( d ); d = NULL; }
	fclose( f );
	if( d ) *size = (unsigned)n;
	return d;
}

extern "C" int extras_file_write( const char *file, const void *data, unsigned size )
{
	// written beside, then renamed over: a crash mid-write keeps the old one
	const std::string c = chemin( file ), t = c + ".tmp";
	FILE *f = fopen( t.c_str(), "wb" );
	if( !f ) return 0;
	const bool ok = fwrite( data, 1, size, f ) == size;
	if( fclose( f ) != 0 || !ok ) { remove( t.c_str()); return 0; }
	remove( c.c_str());
	return rename( t.c_str(), c.c_str()) == 0;
}

extern "C" int extras_file_remove( const char *file )
{
	return remove( chemin( file ).c_str()) == 0;
}

extern "C" int extras_file_list( const char *prefix, const char *suffix, void (*cb)( const char *name, void *u ), void *u )
{
	DIR *d = opendir( chemin( "" ).c_str());
	if( !d ) return 0;
	const size_t lp = strlen( prefix ), ls = strlen( suffix );
	int n = 0;
	while( struct dirent *e = readdir( d ))
	{
		const size_t l = strlen( e->d_name );
		if( l < lp + ls || strncmp( e->d_name, prefix, lp ) || strcmp( e->d_name + l - ls, suffix )) continue;
		cb( e->d_name, u );
		++n;
	}
	closedir( d );
	return n;
}

// Controls menu options (Marcus 2026-11-13): 0 = No Air Shuffles,
// 1 = No Flips/Rolls, 2 = No Wallplants (2026-11-14). Kept in
// thug_controls.txt beside the exe ("010").
#define DESKTOP_NB_OPTS 3
static int s_opts[DESKTOP_NB_OPTS];
static bool s_opts_lus = false;

static void opts_lire( void )
{
	if( s_opts_lus ) return;
	s_opts_lus = true;
	unsigned n = 0;
	char *d = (char *)extras_file_read( "thug_controls.txt", &n );
	for( unsigned i = 0; d && i < n && i < DESKTOP_NB_OPTS; ++i )
		s_opts[i] = d[i] == '1';
	free( d );
}

int desktop_rules_game( void );	// desktop_rules.cpp: 1-4 = that Pro Skater's career is on

extern "C" int desktop_control_opt( int i )
{
	opts_lire();
	// Pro Skater careers: that game's controls, so no THUG wallplants and
	// no THUG2 flips/rolls (Marcus 2026-11-28, 2027-01-01)
	if(( i == 1 || i == 2 ) && desktop_rules_game()) return 1;
	return i >= 0 && i < DESKTOP_NB_OPTS ? s_opts[i] : 0;
}

// Options a mode forces on: hidden from the Controls menu (Marcus
// 2026-11-28). 1/2 as above, 3 = the game's own No Walking.
extern "C" int desktop_control_opt_forced( int i )
{
	return ( i == 1 || i == 2 || i == 3 ) && desktop_rules_game();
}

extern "C" int desktop_control_opt_toggle( int i )
{
	opts_lire();
	if( i < 0 || i >= DESKTOP_NB_OPTS ) return 0;
	s_opts[i] = !s_opts[i];
	char t[DESKTOP_NB_OPTS];
	for( int k = 0; k < DESKTOP_NB_OPTS; ++k ) t[k] = (char)( '0' + s_opts[k] );
	extras_file_write( "thug_controls.txt", t, DESKTOP_NB_OPTS );
	return s_opts[i];
}
