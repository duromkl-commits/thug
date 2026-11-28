/*****************************************************************************
**  THUG desktop port -- Extra Games (PS1 inside THUG)                      **
**                                                                          **
**  Options > Extra Games lists the discs in <game>\roms\PlayStation and    **
**  plays them in THUG's own window through a libretro core loaded from     **
**  cores\swanstation_libretro.dll (SwanStation, GPL, a DuckStation fork,   **
**  software renderer). Like the Bink movies, it is blocking: the game      **
**  waits until the player holds the PS button (or Esc) for a second.       **
**  Frames go through the normal present (scaling, PS2-look pass), sound    **
**  goes out its own SDL device, the pad is read through the same sceCtrl   **
**  the game uses (pad + keyboard). Leaving suspends the game to            **
**  roms\PlayStation\saves\<disc>.state; memory cards live there too.       **
*****************************************************************************/

#ifdef _WIN32
#include <windows.h>
#endif

#include "psp2_shim.h"
#include "libretro.h"
#include "desktop_config.h"
#include <SDL.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <string>
#include <vector>
#include <algorithm>

extern "C" void vita_log_printf( const char *sys, const char *fmt, ... );
#define RLOG( ... ) vita_log_printf( "RETRO", __VA_ARGS__ )

extern "C" void desktop_host_path( const char *vita, char *out, size_t out_size );
extern "C" void desktop_retro_frame( const unsigned char *rgba, int w, int h, float aspect );
extern "C" void desktop_pump_events( void );
extern "C" int desktop_pad_guide( void );
extern "C" void desktop_pad_rumble( float low, float high );
extern "C" void desktop_watchdog_beat( void );

namespace
{

// ---------------------------------------------------------------------------
// Paths
// ---------------------------------------------------------------------------

std::string hote( const std::string &vita )
{
	char b[1024];
	desktop_host_path( vita.c_str(), b, sizeof( b ));
	return b;
}

std::string dossier_roms( void ) { return hote( "ux0:data/thug/roms/PlayStation" ); }
std::string dossier_saves( void ) { return dossier_roms() + "\\saves"; }

std::string sans_ext( const std::string &f )
{
	const size_t p = f.rfind( '.' );
	return p == std::string::npos ? f : f.substr( 0, p );
}

bool existe( const std::string &f )
{
	FILE *e = fopen( f.c_str(), "rb" );
	if( !e ) return false;
	fclose( e );
	return true;
}

bool dossier_existe( const std::string &d )
{
#ifdef _WIN32
	const DWORD a = GetFileAttributesA( d.c_str());
	return a != INVALID_FILE_ATTRIBUTES && ( a & FILE_ATTRIBUTE_DIRECTORY );
#else
	return false;
#endif
}

std::string dossier_exe( void )
{
#ifdef _WIN32
	char b[MAX_PATH];
	const DWORD n = GetModuleFileNameA( NULL, b, sizeof( b ));
	std::string s( b, n );
	const size_t p = s.find_last_of( "\\/" );
	return p == std::string::npos ? std::string( "." ) : s.substr( 0, p );
#else
	return ".";
#endif
}

std::string bios_dir( void )
{
	const char *ini = desktop_config().ps1_bios;
	if( ini && *ini && dossier_existe( ini ))
		return ini;
	return hote( "ux0:data/thug/roms/bios" );
}

// ---------------------------------------------------------------------------
// The core
// ---------------------------------------------------------------------------

struct Core
{
#ifdef _WIN32
	HMODULE dll;
#endif
	void     (*init)( void );
	void     (*deinit)( void );
	void     (*get_system_av_info)( retro_system_av_info * );
	void     (*set_environment)( retro_environment_t );
	void     (*set_video_refresh)( retro_video_refresh_t );
	void     (*set_audio_sample)( retro_audio_sample_t );
	void     (*set_audio_sample_batch)( retro_audio_sample_batch_t );
	void     (*set_input_poll)( retro_input_poll_t );
	void     (*set_input_state)( retro_input_state_t );
	void     (*set_controller_port_device)( unsigned, unsigned );
	void     (*run)( void );
	size_t   (*serialize_size)( void );
	bool     (*serialize)( void *, size_t );
	bool     (*unserialize)( const void *, size_t );
	bool     (*load_game)( const retro_game_info * );
	void     (*unload_game)( void );
};

Core C;
bool s_core_pret = false;

// What the frontend hands the core.
std::string s_sys, s_save;
retro_pixel_format s_fmt = RETRO_PIXEL_FORMAT_0RGB1555;
float s_aspect = 4.0f / 3.0f;
std::vector<unsigned char> s_rgba;
bool s_image = false;
int s_fw = 0, s_fh = 0;

// Pad, sampled once per frame.
unsigned s_boutons = 0;		// RETRO_DEVICE_ID_JOYPAD_* bits
short s_axes[4];		// LX LY RX RY, libretro range

// Sound: 44.1 kHz stereo from the core, resampled a hair either way to
// keep the device queue near its target (the console runs at 59.8x Hz,
// THUG presents at its own rate).
SDL_AudioDeviceID s_dev = 0;
int s_taux = 44100;
std::vector<short> s_in;	// this frame's samples
double s_phase = 0.0;
short s_der[2];			// last input frame (interpolation across batches)

// Rumble, 0..1.
float s_vib[2];

void log_cb( enum retro_log_level niv, const char *fmt, ... )
{
	if( niv < RETRO_LOG_INFO ) return;
	char b[1024];
	va_list a;
	va_start( a, fmt );
	vsnprintf( b, sizeof( b ), fmt, a );
	va_end( a );
	size_t n = strlen( b );
	while( n && ( b[n - 1] == '\n' || b[n - 1] == '\r' )) b[--n] = 0;
	RLOG( "%s", b );
}

bool rumble_cb( unsigned port, enum retro_rumble_effect e, uint16_t force )
{
	if( port != 0 ) return false;
	s_vib[e == RETRO_RUMBLE_STRONG ? 0 : 1] = force / 65535.0f;
	desktop_pad_rumble( s_vib[0], s_vib[1] );
	return true;
}

// Core options: software renderer, a DualShock in analog mode with the
// left stick also working as the d-pad, no on-screen messages.
const char *option( const char *k )
{
	static const struct { const char *k, *v; } t[] = {
		{ "swanstation_GPU_Renderer", "Software" },
		{ "swanstation_CPU_ExecutionMode", "CachedInterpreter" },
		{ "swanstation_Controller1_ForceAnalog", "true" },
		{ "swanstation_Controller1_AnalogDPadInDigitalMode", "true" },
		{ "swanstation_Controller_EnableRumble", "true" },
		{ "swanstation_Display_ShowOSDMessages", "false" },
		{ "swanstation_BIOS_PatchFastBoot", "true" },	// skip the PlayStation logo (Marcus)
		{ "swanstation_MemoryCards_Card1Type", "PerGameTitle" },
		{ "swanstation_MemoryCards_Card2Type", "None" },
		{ NULL, NULL } };
	for( int i = 0; t[i].k; ++i )
		if( !strcmp( t[i].k, k )) return t[i].v;
	return NULL;
}

bool env_cb( unsigned cmd, void *data )
{
	switch( cmd & 0xffff )
	{
		case RETRO_ENVIRONMENT_GET_LOG_INTERFACE & 0xffff:
			((retro_log_callback *)data )->log = log_cb;
			return true;
		case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT:
		{
			const retro_pixel_format f = *(const retro_pixel_format *)data;
			if( f != RETRO_PIXEL_FORMAT_0RGB1555 && f != RETRO_PIXEL_FORMAT_RGB565 && f != RETRO_PIXEL_FORMAT_XRGB8888 )
				return false;
			s_fmt = f;
			return true;
		}
		case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY:
			*(const char **)data = s_sys.c_str();
			return true;
		case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY:
		case RETRO_ENVIRONMENT_GET_CORE_ASSETS_DIRECTORY:
			*(const char **)data = s_save.c_str();
			return true;
		case RETRO_ENVIRONMENT_GET_VARIABLE:
		{
			retro_variable *v = (retro_variable *)data;
			v->value = v->key ? option( v->key ) : NULL;
			return v->value != NULL;
		}
		case RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE:
			*(bool *)data = false;
			return true;
		case RETRO_ENVIRONMENT_SET_VARIABLES:
		case RETRO_ENVIRONMENT_SET_SUPPORT_NO_GAME:
		case RETRO_ENVIRONMENT_SET_INPUT_DESCRIPTORS:
		case RETRO_ENVIRONMENT_SET_CONTROLLER_INFO:
		case RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY:
		case RETRO_ENVIRONMENT_SET_DISK_CONTROL_INTERFACE:
		case RETRO_ENVIRONMENT_SET_DISK_CONTROL_EXT_INTERFACE:
			return true;
		case RETRO_ENVIRONMENT_GET_CAN_DUPE:
			*(bool *)data = true;
			return true;
		case RETRO_ENVIRONMENT_GET_INPUT_BITMASKS:
			return true;
		case RETRO_ENVIRONMENT_GET_RUMBLE_INTERFACE:
			((retro_rumble_interface *)data )->set_rumble_state = rumble_cb;
			return true;
		case RETRO_ENVIRONMENT_SET_GEOMETRY:
		{
			const retro_game_geometry *g = (const retro_game_geometry *)data;
			if( g->aspect_ratio > 0.1f ) s_aspect = g->aspect_ratio;
			return true;
		}
		case RETRO_ENVIRONMENT_SET_SYSTEM_AV_INFO:
		{
			const retro_system_av_info *i = (const retro_system_av_info *)data;
			if( i->geometry.aspect_ratio > 0.1f ) s_aspect = i->geometry.aspect_ratio;
			return true;
		}
		case RETRO_ENVIRONMENT_SET_MESSAGE:
			RLOG( "core: %s", ((const retro_message *)data )->msg );
			return true;
		case RETRO_ENVIRONMENT_SET_MESSAGE_EXT:
			RLOG( "core: %s", ((const retro_message_ext *)data )->msg );
			return true;
		default:
			return false;	// HW render, core option v1/v2, etc.: not offered
	}
}

void video_cb( const void *px, unsigned w, unsigned h, size_t pitch )
{
	if( !px || !w || !h ) return;		// dupe: keep the last frame
	s_rgba.resize((size_t)w * h * 4 );
	unsigned char *d = &s_rgba[0];
	for( unsigned y = 0; y < h; ++y )
	{
		const unsigned char *l = (const unsigned char *)px + y * pitch;
		if( s_fmt == RETRO_PIXEL_FORMAT_XRGB8888 )
		{
			const uint32_t *s = (const uint32_t *)l;
			for( unsigned x = 0; x < w; ++x, d += 4 )
			{
				const uint32_t c = s[x];
				d[0] = (unsigned char)( c >> 16 ); d[1] = (unsigned char)( c >> 8 ); d[2] = (unsigned char)c; d[3] = 255;
			}
		}
		else
		{
			const uint16_t *s = (const uint16_t *)l;
			const bool r565 = s_fmt == RETRO_PIXEL_FORMAT_RGB565;
			for( unsigned x = 0; x < w; ++x, d += 4 )
			{
				const unsigned c = s[x];
				unsigned r, g, b;
				if( r565 ) { r = c >> 11; g = ( c >> 5 ) & 63; b = c & 31; g = ( g << 2 ) | ( g >> 4 ); }
				else       { r = ( c >> 10 ) & 31; g = ( c >> 5 ) & 31; b = c & 31; g = ( g << 3 ) | ( g >> 2 ); }
				d[0] = (unsigned char)(( r << 3 ) | ( r >> 2 )); d[1] = (unsigned char)g; d[2] = (unsigned char)(( b << 3 ) | ( b >> 2 )); d[3] = 255;
			}
		}
	}
	s_image = true;
	s_fw = w; s_fh = h;
}

void audio_batch_cb_push( const int16_t *d, size_t n )
{
	s_in.insert( s_in.end(), d, d + n * 2 );
}

size_t audio_batch_cb( const int16_t *d, size_t n )
{
	audio_batch_cb_push( d, n );
	return n;
}

void audio_cb( int16_t l, int16_t r )
{
	s_in.push_back( l );
	s_in.push_back( r );
}

// This frame's samples out to the device, stretched by a fraction of a
// percent towards a 80 ms queue.
void son_envoyer( void )
{
	const size_t n = s_in.size() / 2;
	if( !s_dev || !n ) { s_in.clear(); return; }
	const double cible = s_taux * 0.08;
	double q = (double)SDL_GetQueuedAudioSize( s_dev ) / 4.0;
	if( q > s_taux * 0.3 ) { SDL_ClearQueuedAudio( s_dev ); q = 0; }
	double e = ( cible - q ) / cible;
	e = e < -1 ? -1 : e > 1 ? 1 : e;
	const double pas = 1.0 / ( 1.0 + 0.005 * e );	// input frames per output frame
	static std::vector<short> out;
	out.clear();
	while( s_phase < (double)n )
	{
		const int i = (int)s_phase;
		const double f = s_phase - i;
		for( int c = 0; c < 2; ++c )
		{
			const double a = i == 0 ? s_der[c] : s_in[( i - 1 ) * 2 + c];
			const double b = s_in[i * 2 + c];
			out.push_back((short)( a + ( b - a ) * f ));
		}
		s_phase += pas;
	}
	s_phase -= (double)n;
	s_der[0] = s_in[( n - 1 ) * 2];
	s_der[1] = s_in[( n - 1 ) * 2 + 1];
	s_in.clear();
	if( !out.empty())
		SDL_QueueAudio( s_dev, &out[0], (Uint32)( out.size() * sizeof( short )));
}

// Pad: THUG's own sceCtrl read (controller + keyboard) as a DualShock.
const struct { unsigned sce; unsigned id; } s_carte[] = {
	{ SCE_CTRL_CROSS, RETRO_DEVICE_ID_JOYPAD_B }, { SCE_CTRL_SQUARE, RETRO_DEVICE_ID_JOYPAD_Y },
	{ SCE_CTRL_SELECT, RETRO_DEVICE_ID_JOYPAD_SELECT }, { SCE_CTRL_START, RETRO_DEVICE_ID_JOYPAD_START },
	{ SCE_CTRL_UP, RETRO_DEVICE_ID_JOYPAD_UP }, { SCE_CTRL_DOWN, RETRO_DEVICE_ID_JOYPAD_DOWN },
	{ SCE_CTRL_LEFT, RETRO_DEVICE_ID_JOYPAD_LEFT }, { SCE_CTRL_RIGHT, RETRO_DEVICE_ID_JOYPAD_RIGHT },
	{ SCE_CTRL_CIRCLE, RETRO_DEVICE_ID_JOYPAD_A }, { SCE_CTRL_TRIANGLE, RETRO_DEVICE_ID_JOYPAD_X },
	{ SCE_CTRL_L1, RETRO_DEVICE_ID_JOYPAD_L }, { SCE_CTRL_R1, RETRO_DEVICE_ID_JOYPAD_R },
	{ SCE_CTRL_LTRIGGER, RETRO_DEVICE_ID_JOYPAD_L2 }, { SCE_CTRL_RTRIGGER, RETRO_DEVICE_ID_JOYPAD_R2 },
	{ SCE_CTRL_L3, RETRO_DEVICE_ID_JOYPAD_L3 }, { SCE_CTRL_R3, RETRO_DEVICE_ID_JOYPAD_R3 },
};

const unsigned COMBO_SORTIE = SCE_CTRL_L1 | SCE_CTRL_R1 | SCE_CTRL_LTRIGGER | SCE_CTRL_RTRIGGER | SCE_CTRL_L3 | SCE_CTRL_R3;
unsigned s_sce = 0;
bool s_echap = false;

void pad_lire( void )
{
	SceCtrlData c;
	sceCtrlPeekBufferPositive( 0, &c, 1 );
	unsigned b = c.buttons;
	const Uint8 *k = SDL_GetKeyboardState( NULL );
	s_echap = k && k[SDL_SCANCODE_ESCAPE];
	if( s_echap ) b &= ~SCE_CTRL_START;	// Esc is Start in THUG; here it leaves
	s_sce = b;
	unsigned r = 0;
	for( size_t i = 0; i < sizeof( s_carte ) / sizeof( s_carte[0] ); ++i )
		if( b & s_carte[i].sce ) r |= 1u << s_carte[i].id;
	s_boutons = r;
	const unsigned char a[4] = { c.lx, c.ly, c.rx, c.ry };
	for( int i = 0; i < 4; ++i )
	{
		int v = ( (int)a[i] - 128 ) * 258;
		s_axes[i] = (short)( v < -32767 ? -32767 : v > 32767 ? 32767 : v );
	}
}

void poll_cb( void ) {}

int16_t state_cb( unsigned port, unsigned dev, unsigned index, unsigned id )
{
	if( port != 0 ) return 0;
	if( dev == RETRO_DEVICE_JOYPAD || ( dev & RETRO_DEVICE_MASK ) == RETRO_DEVICE_JOYPAD )
		return id == RETRO_DEVICE_ID_JOYPAD_MASK ? (int16_t)s_boutons : (int16_t)(( s_boutons >> id ) & 1 );
	if(( dev & RETRO_DEVICE_MASK ) == RETRO_DEVICE_ANALOG )
	{
		if( index == RETRO_DEVICE_INDEX_ANALOG_BUTTON )
			return (( s_boutons >> id ) & 1 ) ? 0x7fff : 0;
		const int a = ( index == RETRO_DEVICE_INDEX_ANALOG_RIGHT ? 2 : 0 ) + ( id == RETRO_DEVICE_ID_ANALOG_Y ? 1 : 0 );
		return s_axes[a];
	}
	return 0;
}

template<class T> bool sym( T &f, const char *n )
{
#ifdef _WIN32
	f = (T)(void *)GetProcAddress( C.dll, n );
#endif
	if( !f ) RLOG( "core: %s missing", n );
	return f != NULL;
}

bool core_charger( void )
{
	if( s_core_pret ) return true;
#ifdef _WIN32
	const std::string f = dossier_exe() + "\\cores\\swanstation_libretro.dll";
	C.dll = LoadLibraryA( f.c_str());
	if( !C.dll ) { RLOG( "no core at %s (error %lu)", f.c_str(), GetLastError()); return false; }
#else
	return false;
#endif
	bool ok = sym( C.init, "retro_init" ) && sym( C.deinit, "retro_deinit" )
		&& sym( C.get_system_av_info, "retro_get_system_av_info" ) && sym( C.set_environment, "retro_set_environment" )
		&& sym( C.set_video_refresh, "retro_set_video_refresh" ) && sym( C.set_audio_sample, "retro_set_audio_sample" )
		&& sym( C.set_audio_sample_batch, "retro_set_audio_sample_batch" ) && sym( C.set_input_poll, "retro_set_input_poll" )
		&& sym( C.set_input_state, "retro_set_input_state" ) && sym( C.set_controller_port_device, "retro_set_controller_port_device" )
		&& sym( C.run, "retro_run" ) && sym( C.serialize_size, "retro_serialize_size" ) && sym( C.serialize, "retro_serialize" )
		&& sym( C.unserialize, "retro_unserialize" ) && sym( C.load_game, "retro_load_game" ) && sym( C.unload_game, "retro_unload_game" );
	if( !ok ) return false;
	C.set_environment( env_cb );
	C.init();
	C.set_video_refresh( video_cb );
	C.set_audio_sample( audio_cb );
	C.set_audio_sample_batch( audio_batch_cb );
	C.set_input_poll( poll_cb );
	C.set_input_state( state_cb );
	s_core_pret = true;
	return true;
}

std::vector<std::string> s_jeux;

bool ext_ok( const std::string &f, bool *bin )
{
	const size_t p = f.rfind( '.' );
	if( p == std::string::npos ) return false;
	std::string e = f.substr( p + 1 );
	for( size_t i = 0; i < e.size(); ++i ) e[i] = (char)tolower( (unsigned char)e[i] );
	*bin = e == "bin";
	return e == "chd" || e == "cue" || e == "pbp" || e == "m3u" || e == "iso" || e == "bin";
}

bool lire_fichier( const std::string &f, std::vector<unsigned char> &o )
{
	FILE *e = fopen( f.c_str(), "rb" );
	if( !e ) return false;
	fseek( e, 0, SEEK_END );
	const long n = ftell( e );
	fseek( e, 0, SEEK_SET );
	o.resize( n > 0 ? (size_t)n : 0 );
	const bool ok = n > 0 && fread( &o[0], 1, (size_t)n, e ) == (size_t)n;
	fclose( e );
	return ok;
}

}	// namespace

// The discs in roms\PlayStation, sorted; a .bin with a .cue of its own name
// is left to the .cue.
extern "C" int desktop_retro_count( void )
{
	s_jeux.clear();
#ifdef _WIN32
	std::vector<std::string> tous;
	WIN32_FIND_DATAA fd;
	HANDLE h = FindFirstFileA(( dossier_roms() + "\\*" ).c_str(), &fd );
	if( h != INVALID_HANDLE_VALUE )
	{
		do
			if( !( fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY ))
				tous.push_back( fd.cFileName );
		while( FindNextFileA( h, &fd ));
		FindClose( h );
	}
	for( size_t i = 0; i < tous.size(); ++i )
	{
		bool bin = false;
		if( !ext_ok( tous[i], &bin )) continue;
		if( bin )
		{
			const std::string b = sans_ext( tous[i] );
			bool cue = false;
			for( size_t j = 0; j < tous.size(); ++j )
				if( !strcasecmp( tous[j].c_str(), ( b + ".cue" ).c_str())) cue = true;
			if( cue ) continue;
		}
		s_jeux.push_back( tous[i] );
	}
	// By name without the extension: "Pro Skater" before "Pro Skater 2"
	// (with it, '.' sorts after ' ').
	std::sort( s_jeux.begin(), s_jeux.end(), []( const std::string &a, const std::string &b )
	{
		return strcasecmp( sans_ext( a ).c_str(), sans_ext( b ).c_str()) < 0;
	});
#endif
	return (int)s_jeux.size();
}

extern "C" const char *desktop_retro_file( int i )
{
	return i >= 0 && i < (int)s_jeux.size() ? s_jeux[i].c_str() : "";
}

static std::string fichier_etat( const char *file )
{
	return dossier_saves() + "\\" + sans_ext( file ) + ".state";
}

extern "C" int desktop_retro_has_state( const char *file )
{
	return file && *file && existe( fichier_etat( file ));
}

// Plays one disc until the player leaves. resume: carry on from the state
// saved last time. Returns 0 if it could not start.
extern "C" int desktop_retro_run( const char *file, int resume )
{
	if( !file || !*file ) return 0;
	const std::string rom = dossier_roms() + "\\" + file;
	if( !existe( rom )) { RLOG( "no disc %s", rom.c_str()); return 0; }
	s_sys = bios_dir();
	s_save = dossier_saves();
#ifdef _WIN32
	CreateDirectoryA( s_save.c_str(), NULL );
#endif
	desktop_watchdog_beat();
	if( !core_charger()) return 0;

	retro_game_info gi;
	memset( &gi, 0, sizeof( gi ));
	gi.path = rom.c_str();
	RLOG( "starting %s (BIOS folder %s)", file, s_sys.c_str());
	if( !C.load_game( &gi ))
	{
		RLOG( "core refused %s (missing BIOS?)", file );
		return 0;
	}
	desktop_watchdog_beat();
	C.set_controller_port_device( 0, RETRO_DEVICE_SUBCLASS( RETRO_DEVICE_ANALOG, 0 ));	// DualShock
	C.set_controller_port_device( 1, RETRO_DEVICE_NONE );
	retro_system_av_info av;
	memset( &av, 0, sizeof( av ));
	C.get_system_av_info( &av );
	s_aspect = av.geometry.aspect_ratio > 0.1f ? av.geometry.aspect_ratio : 4.0f / 3.0f;
	s_taux = av.timing.sample_rate > 8000 ? (int)( av.timing.sample_rate + 0.5 ) : 44100;
	RLOG( "%.3f fps, %d Hz, aspect %.3f", av.timing.fps, s_taux, s_aspect );

	SDL_AudioSpec want, got;
	SDL_zero( want );
	want.freq = s_taux;
	want.format = AUDIO_S16SYS;
	want.channels = 2;
	want.samples = 512;
	s_dev = SDL_OpenAudioDevice( NULL, 0, &want, &got, 0 );
	if( !s_dev ) RLOG( "no sound device: %s", SDL_GetError());
	s_in.clear();
	s_phase = 0.0;
	s_der[0] = s_der[1] = 0;
	s_vib[0] = s_vib[1] = 0;
	s_image = false;

	const std::string etat = fichier_etat( file );
	if( resume )
	{
		std::vector<unsigned char> b;
		pad_lire();
		C.run();
		s_in.clear();
		if( lire_fichier( etat, b ) && C.unserialize( &b[0], b.size()))
			RLOG( "resumed from %s", etat.c_str());
		else
			RLOG( "could not resume from %s, started fresh", etat.c_str());
	}
	if( s_dev ) SDL_PauseAudioDevice( s_dev, 0 );

	// Leave: L1+R1+L2+R2+L3+R3 held 3 s (like OPL's pad reset), Esc or the
	// PS button held 1 s.
	const Uint64 freq = SDL_GetPerformanceFrequency();
	Uint64 combo = 0, touche = 0;
	int images = 0;
	for( ;; )
	{
		desktop_pump_events();
		pad_lire();
		const Uint64 t = SDL_GetPerformanceCounter();
		if(( s_sce & COMBO_SORTIE ) == COMBO_SORTIE ) { if( !combo ) combo = t; } else combo = 0;
		if( s_echap || desktop_pad_guide()) { if( !touche ) touche = t; } else touche = 0;
		if(( combo && t - combo >= freq * 3 ) || ( touche && t - touche >= freq ))
			break;
		C.run();
		son_envoyer();
		if( s_image )
			desktop_retro_frame( &s_rgba[0], s_fw, s_fh, s_aspect );	// presents + paces
		else
			SDL_Delay( 16 );
		++images;
	}

	// Suspend.
	const size_t n = C.serialize_size();
	if( n )
	{
		std::vector<unsigned char> b( n );
		FILE *f = C.serialize( &b[0], n ) ? fopen( etat.c_str(), "wb" ) : NULL;
		if( f )
		{
			fwrite( &b[0], 1, n, f );
			fclose( f );
			RLOG( "suspended to %s", etat.c_str());
		}
	}
	C.unload_game();	// writes the memory card
	desktop_pad_rumble( 0, 0 );
	if( s_dev ) { SDL_CloseAudioDevice( s_dev ); s_dev = 0; }
	RLOG( "%s: %d frames", file, images );
	return 1;
}
