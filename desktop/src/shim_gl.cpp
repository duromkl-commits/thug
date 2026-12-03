/*****************************************************************************
**  THUG desktop -- window, OpenGL context and vitaGL replacement           **
**  desktop/src/shim_gl.cpp                                                 **
**                                                                          **
**  The game draws into an offscreen "screen" (colour + depth/stencil) that **
**  it believes is the Vita's 960x544 framebuffer. Viewport, scissor and    **
**  pixel-read coordinates given in those units are scaled to the real      **
**  size, so the render resolution is free. At swap the screen is scaled    **
**  into the window, keeping its aspect ratio.                              **
*****************************************************************************/

#define DESKTOP_GL_IMPL
#include <vitaGL.h>
#include <SDL.h>
#ifdef _WIN32
#include <windows.h>
#endif

#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <string.h>
#include <string>
#include <vector>
#include <map>

#include "desktop_config.h"
#include <time.h>
#include <sys/stat.h>
#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STBIW_WINDOWS_UTF8
#include "../third_party/stb_image_write.h"

extern "C" void vita_log_printf( const char *sys, const char *fmt, ... );
#define DLOG( ... ) vita_log_printf( "DSK", __VA_ARGS__ )

bool cg_to_glsl( const char *p_src, bool vertex, std::string &out, std::string &err );
extern "C" void desktop_pump_events( void );
extern "C" int desktop_chaos_lag( void );	// desktop_demented.cpp: Chaos LAG!!! fps, 0 when off

// -- Loaded entry points ----------------------------------------------------------
#define DESKTOP_GL_DEFINE( type, name ) type dgl_##name = NULL;
DESKTOP_GL_FUNCS( DESKTOP_GL_DEFINE )
#undef DESKTOP_GL_DEFINE

static SDL_Window   *s_window = NULL;
static SDL_GLContext s_context = NULL;

// Virtual screen (what the game thinks it renders to) and real target.
static const int VIRT_W = 960, VIRT_H = 544;
static int    s_rt_w = 960, s_rt_h = 544;
static GLuint s_fbo = 0, s_fbo_resolve = 0;
static GLuint s_rb_color = 0, s_rb_depth = 0, s_tex_resolve = 0;
static int    s_msaa = 0;
static GLuint s_bound_fb = 0;		// as the game sees it: 0 = screen
// vitaGL's flag: the display is bound (p_ombre picks its clip-rect y convention by it).
extern "C" { GLboolean is_rendering_display = GL_TRUE; }

extern "C" int desktop_window_width( void )  { int w = 0, h = 0; if( s_window ) SDL_GL_GetDrawableSize( s_window, &w, &h ); return w; }
extern "C" int desktop_window_height( void ) { int w = 0, h = 0; if( s_window ) SDL_GL_GetDrawableSize( s_window, &w, &h ); return h; }
extern "C" int desktop_render_width( void )  { return s_rt_w; }
extern "C" int desktop_render_height( void ) { return s_rt_h; }
extern "C" SDL_Window *desktop_sdl_window( void ) { return s_window; }

extern "C" int desktop_gl_load( void )
{
	int missing = 0;
	// (GLX hands out a pointer for any name, so a hit proves nothing; a miss does.)
#define DESKTOP_GL_LOAD( type, name ) \
	if( !strstr( #name, "_real" )) { \
		dgl_##name = (type)SDL_GL_GetProcAddress( #name ); \
		if( !dgl_##name ) { DLOG( "!! OpenGL function missing: %s", #name ); ++missing; } }
	DESKTOP_GL_FUNCS( DESKTOP_GL_LOAD )
#undef DESKTOP_GL_LOAD
	// The *_real names are wrapped; load them under their GL names.
	dgl_glCreateShader_real    = (PFNGLCREATESHADERPROC)SDL_GL_GetProcAddress( "glCreateShader" );
	dgl_glShaderSource_real    = (PFNGLSHADERSOURCEPROC)SDL_GL_GetProcAddress( "glShaderSource" );
	dgl_glBindFramebuffer_real = (PFNGLBINDFRAMEBUFFERPROC)SDL_GL_GetProcAddress( "glBindFramebuffer" );
	if( !dgl_glCreateShader_real || !dgl_glShaderSource_real || !dgl_glBindFramebuffer_real )
	{
		DLOG( "!! OpenGL function missing: glCreateShader, glShaderSource or glBindFramebuffer" );
		++missing;
	}
	return missing;
}

// -- Offscreen screen ---------------------------------------------------------------
static bool screen_targets_create( void )
{
	GLint max_samples = 0;
	glGetIntegerv( GL_MAX_SAMPLES, &max_samples );
	if( s_msaa > max_samples ) s_msaa = max_samples;

	dgl_glGenFramebuffers( 1, &s_fbo );
	dgl_glGenRenderbuffers( 1, &s_rb_color );
	dgl_glGenRenderbuffers( 1, &s_rb_depth );
	dgl_glBindRenderbuffer( GL_RENDERBUFFER, s_rb_color );
	if( s_msaa > 1 )
		dgl_glRenderbufferStorageMultisample( GL_RENDERBUFFER, s_msaa, GL_RGBA8, s_rt_w, s_rt_h );
	else
		dgl_glRenderbufferStorage( GL_RENDERBUFFER, GL_RGBA8, s_rt_w, s_rt_h );
	dgl_glBindRenderbuffer( GL_RENDERBUFFER, s_rb_depth );
	if( s_msaa > 1 )
		dgl_glRenderbufferStorageMultisample( GL_RENDERBUFFER, s_msaa, GL_DEPTH24_STENCIL8, s_rt_w, s_rt_h );
	else
		dgl_glRenderbufferStorage( GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, s_rt_w, s_rt_h );
	dgl_glBindRenderbuffer( GL_RENDERBUFFER, 0 );
	dgl_glBindFramebuffer_real( GL_FRAMEBUFFER, s_fbo );
	dgl_glFramebufferRenderbuffer( GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, s_rb_color );
	dgl_glFramebufferRenderbuffer( GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, s_rb_depth );
	dgl_glFramebufferRenderbuffer( GL_FRAMEBUFFER, GL_STENCIL_ATTACHMENT, GL_RENDERBUFFER, s_rb_depth );
	GLenum st = dgl_glCheckFramebufferStatus( GL_FRAMEBUFFER );
	if( st != GL_FRAMEBUFFER_COMPLETE )
	{
		DLOG( "!! screen framebuffer incomplete (0x%x)", (unsigned)st );
		return false;
	}

	// Single-sample copy of the screen: blit source when MSAA is on, and
	// the texture post effects (SSAO, ...) will read.
	glGenTextures( 1, &s_tex_resolve );
	glBindTexture( GL_TEXTURE_2D, s_tex_resolve );
	glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR );
	glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR );
	glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE );
	glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE );
	glTexImage2D( GL_TEXTURE_2D, 0, GL_RGBA8, s_rt_w, s_rt_h, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL );
	glBindTexture( GL_TEXTURE_2D, 0 );
	dgl_glGenFramebuffers( 1, &s_fbo_resolve );
	dgl_glBindFramebuffer_real( GL_FRAMEBUFFER, s_fbo_resolve );
	dgl_glFramebufferTexture2D( GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, s_tex_resolve, 0 );

	dgl_glBindFramebuffer_real( GL_FRAMEBUFFER, s_fbo );
	s_bound_fb = 0;
	is_rendering_display = GL_TRUE;
	glViewport( 0, 0, s_rt_w, s_rt_h );
	return true;
}

// -- vgl* ------------------------------------------------------------------------
extern "C" void desktop_crash_handler_install( void );
extern "C" void desktop_watchdog_beat( void );
static void cadence_vsync( void );

static bool   s_mode_pair = false;
static Uint32 s_plein = SDL_WINDOW_FULLSCREEN_DESKTOP;

extern "C" int desktop_max_fps( void );

// The frame rate (max_fps, 60 by default) shows evenly on a multiple of it
// (59/119 count: 59.94 Hz).
static bool multiple_60( int hz )
{
	const int b = desktop_max_fps();
	const int n = ( hz + b / 2 ) / b;
	return n >= 1 && abs( hz - n * b ) <= 1;
}

#ifdef _WIN32
// Borderless: the window stays a plain borderless window and the desktop
// itself runs at an even rate while the game is open (CDS_FULLSCREEN: a
// temporary change Windows undoes when the game exits).
static bool s_bureau_change = false;

static void bureau_restaure( void )
{
	if( s_bureau_change )
		ChangeDisplaySettingsExW( NULL, NULL, NULL, 0, NULL );
	s_bureau_change = false;
}

static void bureau_pair( void )
{
	const int voulu = desktop_config().refresh_rate;
	DEVMODEW d;
	memset( &d, 0, sizeof( d ));
	d.dmSize = sizeof( d );
	if( voulu == 0 || !EnumDisplaySettingsW( NULL, ENUM_CURRENT_SETTINGS, &d ))
		return;
	const int hz = (int)d.dmDisplayFrequency;
	if( voulu < 0 ? multiple_60( hz ) : abs( hz - voulu ) <= 1 )
		return;
	DEVMODEW m, choix;
	int meilleur = 0;
	for( DWORD i = 0; ; ++i )
	{
		memset( &m, 0, sizeof( m ));
		m.dmSize = sizeof( m );
		if( !EnumDisplaySettingsW( NULL, i, &m )) break;
		if( m.dmPelsWidth != d.dmPelsWidth || m.dmPelsHeight != d.dmPelsHeight || m.dmBitsPerPel != d.dmBitsPerPel )
			continue;
		const int f = (int)m.dmDisplayFrequency;
		const bool ok = voulu < 0 ? ( multiple_60( f ) && f <= hz ) : abs( f - voulu ) <= 1;
		if( ok && f > meilleur ) { meilleur = f; choix = m; }
	}
	if( !meilleur )
	{
		DLOG( "display: no %s rate at %lux%lu, staying at %d Hz", voulu < 0 ? "60-multiple" : "requested",
		      d.dmPelsWidth, d.dmPelsHeight, hz );
		return;
	}
	choix.dmFields = DM_PELSWIDTH | DM_PELSHEIGHT | DM_BITSPERPEL | DM_DISPLAYFREQUENCY;
	if( ChangeDisplaySettingsExW( NULL, &choix, NULL, CDS_FULLSCREEN, NULL ) == DISP_CHANGE_SUCCESSFUL )
	{
		s_bureau_change = true;
		atexit( bureau_restaure );
		DLOG( "display: desktop switched from %d to %d Hz while the game runs (borderless)", hz, meilleur );
	}
	else
		DLOG( "display: %d Hz refused, staying at %d Hz", meilleur, hz );
}
#endif

// refresh_rate: a display mode at the desktop's resolution with a rate 60
// divides into, when the desktop's isn't one (auto), or the asked rate.
// The highest such rate not above the desktop's: 120 on 144 or 165 Hz.
static bool mode_pair( SDL_DisplayMode *out )
{
	const int voulu = desktop_config().refresh_rate;
	SDL_DisplayMode d;
	if( voulu == 0 || SDL_GetDesktopDisplayMode( 0, &d ) != 0 || d.refresh_rate <= 0 )
		return false;
	if( voulu < 0 ? multiple_60( d.refresh_rate ) : abs( d.refresh_rate - voulu ) <= 1 )
		return false;
	bool trouve = false;
	const int n = SDL_GetNumDisplayModes( 0 );
	for( int i = 0; i < n; ++i )
	{
		SDL_DisplayMode m;
		if( SDL_GetDisplayMode( 0, i, &m ) != 0 || m.w != d.w || m.h != d.h )
			continue;
		const bool ok = voulu < 0 ? ( multiple_60( m.refresh_rate ) && m.refresh_rate <= d.refresh_rate )
		                          : abs( m.refresh_rate - voulu ) <= 1;
		if( ok && ( !trouve || m.refresh_rate > out->refresh_rate ))
		{
			*out = m;
			trouve = true;
		}
	}
	if( !trouve )
		DLOG( "display: no %s mode at %dx%d, staying at %d Hz", voulu < 0 ? "60-multiple" : "requested",
		      d.w, d.h, d.refresh_rate );
	return trouve;
}
static void cadence_mesure( void );
static void cadence_attendre( void );
static void tampons_envoyer( void );

extern "C" GLboolean vglInitExtended( int, int width, int height, int, SceGxmMultisampleMode )
{
	if( s_window )
		return GL_FALSE;
	desktop_crash_handler_install();
	const DesktopConfig &cfg = desktop_config();

#ifdef _WIN32
	if( cfg.fullscreen == 1 )
		bureau_pair();
#endif
	if( SDL_InitSubSystem( SDL_INIT_VIDEO ) != 0 )
	{
		DLOG( "!! SDL video: %s", SDL_GetError());
		exit( 1 );
	}
	SDL_GL_SetAttribute( SDL_GL_CONTEXT_MAJOR_VERSION, 2 );
	SDL_GL_SetAttribute( SDL_GL_CONTEXT_MINOR_VERSION, 1 );
	SDL_GL_SetAttribute( SDL_GL_DOUBLEBUFFER, 1 );
	SDL_GL_SetAttribute( SDL_GL_DEPTH_SIZE, 0 );
	SDL_GL_SetAttribute( SDL_GL_STENCIL_SIZE, 0 );

	Uint32 flags = SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI;
	SDL_DisplayMode mode_ecran;
	s_mode_pair = cfg.fullscreen == 2 && mode_pair( &mode_ecran );
	s_plein = ( cfg.fullscreen == 1 && !s_mode_pair ) ? SDL_WINDOW_FULLSCREEN_DESKTOP : SDL_WINDOW_FULLSCREEN;
	if( cfg.fullscreen && !s_mode_pair ) flags |= s_plein;
	// Window size: the configured one, never larger than the screen
	// (a 1920x1080 window on a 1440x1080 desktop shows only part of the game).
	int win_w = cfg.window_w, win_h = cfg.window_h;
	SDL_Rect ecran;
	if( SDL_GetDisplayUsableBounds( 0, &ecran ) != 0 )
	{
		SDL_DisplayMode m;
		if( SDL_GetDesktopDisplayMode( 0, &m ) == 0 ) { ecran.w = m.w; ecran.h = m.h; }
		else { ecran.w = 1280; ecran.h = 720; }
	}
	if( cfg.fullscreen == 1 || win_w <= 0 || win_h <= 0 )
	{
		SDL_DisplayMode m;
		if( SDL_GetDesktopDisplayMode( 0, &m ) == 0 ) { win_w = m.w; win_h = m.h; }
		else { win_w = ecran.w; win_h = ecran.h; }
	}
	if( cfg.fullscreen == 0 )
	{
		if( win_w > ecran.w ) win_w = ecran.w;
		if( win_h > ecran.h ) win_h = ecran.h;
	}
	if( s_mode_pair ) { win_w = mode_ecran.w; win_h = mode_ecran.h; }
	s_window = SDL_CreateWindow( "Tony Hawk's Underground", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
	                             win_w, win_h, flags );
	if( !s_window )
	{
		DLOG( "!! window: %s", SDL_GetError());
		exit( 1 );
	}
	if( s_mode_pair )
	{
		// Exclusive fullscreen in the even-rate mode; borderless if refused.
		if( SDL_SetWindowDisplayMode( s_window, &mode_ecran ) != 0
		 || SDL_SetWindowFullscreen( s_window, SDL_WINDOW_FULLSCREEN ) != 0 )
		{
			DLOG( "display: %d Hz refused (%s), staying at the desktop's rate", mode_ecran.refresh_rate, SDL_GetError());
			s_mode_pair = false;
			s_plein = SDL_WINDOW_FULLSCREEN_DESKTOP;
			SDL_SetWindowFullscreen( s_window, cfg.fullscreen == 2 ? SDL_WINDOW_FULLSCREEN : SDL_WINDOW_FULLSCREEN_DESKTOP );
		}
		else
			DLOG( "display: switched to %dx%d at %d Hz for even frame pacing", mode_ecran.w, mode_ecran.h, mode_ecran.refresh_rate );
	}
	s_context = SDL_GL_CreateContext( s_window );
	if( !s_context )
	{
		DLOG( "!! OpenGL context: %s", SDL_GetError());
		exit( 1 );
	}
	DLOG( "GL_VENDOR=%s", (const char *)glGetString( GL_VENDOR ));
	DLOG( "GL_RENDERER=%s", (const char *)glGetString( GL_RENDERER ));
	DLOG( "GL_VERSION=%s", (const char *)glGetString( GL_VERSION ));
	cadence_vsync();
	if( desktop_gl_load() != 0 )
	{
		DLOG( "!! this GPU driver lacks OpenGL functions the game needs" );
		exit( 1 );
	}

	// Render size: explicit, or the window's size at the Vita's aspect ratio.
	if( cfg.render_w > 0 && cfg.render_h > 0 )
	{
		s_rt_w = cfg.render_w;
		s_rt_h = cfg.render_h;
	}
	else
	{
		int dw = desktop_window_width(), dh = desktop_window_height();
		if( dw <= 0 || dh <= 0 ) { dw = width; dh = height; }
		// 4:3 (the game drawn like the PS2/Xbox originals, its 960x544 Vita
		// coordinates stretched to 4:3) or the Vita's own shape.
		const int aw = desktop_ecran_43() ? 4 : VIRT_W, ah = desktop_ecran_43() ? 3 : VIRT_H;
		s_rt_h = dh;
		s_rt_w = ( dh * aw + ah / 2 ) / ah;
		if( s_rt_w > dw ) { s_rt_w = dw; s_rt_h = ( dw * ah + aw / 2 ) / aw; }
	}
	s_msaa = cfg.msaa;
	DLOG( "window %dx%d, render %dx%d, MSAA %d", desktop_window_width(), desktop_window_height(), s_rt_w, s_rt_h, s_msaa );
	if( !screen_targets_create())
		exit( 1 );
	glClearColor( 0, 0, 0, 1 );
	glClear( GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT );
	return GL_FALSE;
}

extern "C" GLboolean vglInit( int legacy_pool_size )
{
	return vglInitExtended( legacy_pool_size, 960, 544, 0, SCE_GXM_MULTISAMPLE_NONE );
}

// Hook for post effects (SSAO etc.) run on the finished 3D image.
extern "C" void (*g_desktop_post_hook)( GLuint resolve_tex, int w, int h );
void (*g_desktop_post_hook)( GLuint, int, int ) = NULL;

// Display gamma ramp (Code/Gfx/Vita/p_gamma.cpp hands it over each frame): on
// Vita it is a full-screen pass from a 960x544 texture; here it is applied
// while scaling the finished image into the window. k = 1/gamma per channel,
// same formula as the Vita shader (the Xbox gamma table).
static float  s_gamma_k[3] = { 1.0f, 1.0f, 1.0f };
static GLuint s_gamma_prog = 0;
static GLint  s_gamma_loc_reve = -1;
static GLint  s_gamma_loc_seis = -1;
extern "C" int desktop_chaos_dream( float *amp, float *t, float *teinte );	// desktop_demented.cpp
extern "C" float desktop_chaos_ghost( void );	// desktop_demented.cpp: Chaos Heavy Ghosting, 0 = off
extern "C" float desktop_chaos_seisme( void );	// desktop_demented.cpp: Chaos Earthquake strength, 0 = off
// SetScreenBlur from the game's scripts (PS2 ghosting): previous frame weight
static float s_flou_script = 0.0f;
extern "C" void desktop_set_screen_blur( int amount )
{
	if( amount < 0 ) amount = 0;
	if( amount > 255 ) amount = 255;
	s_flou_script = amount / 255.0f;
}
static GLint  s_gamma_loc_k = -1, s_gamma_loc_zoom = -1, s_gamma_loc_tram = -1, s_gamma_loc_grille = -1, s_gamma_loc_taille = -1, s_gamma_loc_tv = -1, s_gamma_loc_sat = -1;
static bool   s_gamma_echec = false;

static bool s_letterbox = false;

extern "C" void desktop_set_letterbox( int on )
{
	s_letterbox = on != 0;
}

extern "C" void desktop_set_gamma( float kr, float kg, float kb )
{
	s_gamma_k[0] = kr; s_gamma_k[1] = kg; s_gamma_k[2] = kb;
}

static bool gamma_prog( void )
{
	if( s_gamma_prog || s_gamma_echec )
		return s_gamma_prog != 0;
	static const char *vs =
		"#version 120\n"
		"varying vec2 t;\n"
		"void main() { t = gl_MultiTexCoord0.xy; gl_Position = gl_Vertex; }\n";
	static const char *fs =
		"#version 120\n"
		"uniform sampler2D img;\n"
		"uniform vec3 k;\n"
		"uniform vec2 zoom;\n"		// overscan: the picture shrunk inside a black border
		"uniform float tram;\n"		// colour levels per channel after the dither (32 = PS2 16-bit), 0 = off
		"uniform vec3 grille;\n"		// window x, y of the picture, size of one dither cell in pixels
		"uniform vec3 taille;\n"		// picture width, height in pixels; softening (0-1)
		"uniform float tv;\n"		// 1 = TV video levels (PS2 output)
		"uniform float sat;\n"		// colour saturation, 1 = unchanged
		"uniform vec3 reve;\n"		// Demented Chaos: wave size, time, hue turn (radians)
		"uniform vec4 seis;\n"		// Demented Chaos Earthquake: offset x, y, tilt (radians), zoom (1 = off)
		"varying vec2 t;\n"
		// 4x4 Bayer matrix (the ordered dither Aseprite uses): every
		// threshold once, spread as evenly as possible, so a flat colour
		// between two levels turns into a fine even weave, not stray dots.
		"float bayer(vec2 p) {\n"
		"	int i = int(mod(p.x, 4.0)) + 4 * int(mod(p.y, 4.0));\n"
		"	float m[16];\n"
		"	m[0] = 0.0; m[1] = 8.0; m[2] = 2.0; m[3] = 10.0;\n"
		"	m[4] = 12.0; m[5] = 4.0; m[6] = 14.0; m[7] = 6.0;\n"
		"	m[8] = 3.0; m[9] = 11.0; m[10] = 1.0; m[11] = 9.0;\n"
		"	m[12] = 15.0; m[13] = 7.0; m[14] = 13.0; m[15] = 5.0;\n"
		"	float v = 0.0;\n"
		"	for (int j = 0; j < 16; ++j) if (j == i) v = m[j];\n"
		"	return (v + 0.5) / 16.0;\n"
		"}\n"
	// One window pixel of the finished picture.
		"vec3 px(vec2 f) {\n"
		"	vec2 u = 0.5 + ((f - grille.xy) / taille.xy - 0.5) * zoom;\n"
		"	if (seis.w > 1.0) {\n"
		"		vec2 d = u - 0.5;\n"
		"		float a = taille.x / taille.y;\n"
		"		d.x *= a;\n"
		"		float cs = cos(seis.z), sn = sin(seis.z);\n"
		"		d = vec2(d.x * cs - d.y * sn, d.x * sn + d.y * cs) / seis.w;\n"
		"		d.x /= a;\n"
		"		u = 0.5 + d + seis.xy;\n"
		"	}\n"
		"	if (reve.x > 0.0) u += reve.x * vec2(sin(u.y * 17.0 + reve.y * 1.7), 0.6 * sin(u.x * 13.0 + reve.y * 1.3));\n"
		"	if (u.x < 0.0 || u.x > 1.0 || u.y < 0.0 || u.y > 1.0) return vec3(0.0);\n"
		"	vec3 c = texture2D(img, u).rgb;\n"
		"	if (reve.z != 0.0) {\n"
		"		float y = dot(c, vec3(0.299, 0.587, 0.114));\n"
		"		float i = dot(c, vec3(0.596, -0.274, -0.322)), q = dot(c, vec3(0.211, -0.523, 0.312));\n"
		"		float cs = cos(reve.z), sn = sin(reve.z);\n"
		"		float i2 = i * cs - q * sn, q2 = i * sn + q * cs;\n"
		"		c = clamp(vec3(y + 0.956 * i2 + 0.621 * q2, y - 0.272 * i2 - 0.647 * q2, y - 1.106 * i2 + 1.703 * q2), 0.0, 1.0);\n"
		"	}\n"
		"	vec3 o = floor(256.0 * pow(c * (255.0 / 256.0), k) + 0.001);\n"
		"	o = min(o, 255.0);\n"
		// A touch of the PS2's video-out look: whites not quite white, mid-tones very slightly lifted. The full
		// 16-235 range with a 1.15 lift matched the capture's numbers but
		// looked flat and washed out on a PC screen (Marcus).
		"	float l = dot(o, vec3(0.299, 0.587, 0.114));\n"
		"	o = clamp(mix(vec3(l), o, sat), 0.0, 255.0);\n"
		"	if (tv > 0.5) {\n"
		"		o = 247.0 * pow(o / 255.0, vec3(1.0 / 1.05));\n"
		// Deeper blacks (Marcus: ~20% darker): the darks scaled down by up
		// to 20%, fading out by the mid-tones.
		"		o *= mix(vec3(0.8), vec3(1.0), smoothstep(0.0, 128.0, o));\n"
		"	}\n"
		"	if (tram > 1.5) {\n"
		// Whole screen pixels per cell, counted from the picture's corner:
		// a cell size that isn't a whole number of pixels breaks the
		// pattern into uneven specks (what the last build did).
		"		vec2 p = floor((f - grille.xy) / grille.z);\n"
		"		float n = tram - 1.0;\n"
		"		o = floor(o * (n / 255.0) + bayer(p)) * (255.0 / n);\n"
		"	}\n"
		"	return min(o, 255.0) / 255.0;\n"
		"}\n"
		"void main() {\n"
		"	vec2 f = gl_FragCoord.xy;\n"
		"	vec3 c = px(f);\n"
		// Softening over everything, dither included, like the PS2's video
		// out: a 3x3 tent. At full strength it all but dissolves the dither
		// weave (2-pixel cells), leaving it as faint as on the PS2 capture.
		"	if (taille.z > 0.0) {\n"
		"		vec3 e = px(f + vec2(1.0, 0.0)) + px(f - vec2(1.0, 0.0)) + px(f + vec2(0.0, 1.0)) + px(f - vec2(0.0, 1.0));\n"
		"		vec3 d = px(f + vec2(1.0, 1.0)) + px(f - vec2(1.0, 1.0)) + px(f + vec2(1.0, -1.0)) + px(f - vec2(1.0, -1.0));\n"
		"		c = mix(c, (4.0 * c + 2.0 * e + d) / 16.0, taille.z);\n"
		"	}\n"
		"	gl_FragColor = vec4(c, 1.0);\n"
		"}\n";
	GLuint sh[2] = { dgl_glCreateShader_real( GL_VERTEX_SHADER ), dgl_glCreateShader_real( GL_FRAGMENT_SHADER ) };
	const char *src[2] = { vs, fs };
	GLuint p = glCreateProgram();
	for( int i = 0; i < 2; ++i )
	{
		dgl_glShaderSource_real( sh[i], 1, &src[i], NULL );
		glCompileShader( sh[i] );
		glAttachShader( p, sh[i] );
	}
	dgl_glLinkProgram( p );
	GLint ok = 0;
	glGetProgramiv( p, GL_LINK_STATUS, &ok );
	if( !ok )
	{
		DLOG( "!! gamma pass: program refused, gamma ignored" );
		s_gamma_echec = true;
		return false;
	}
	s_gamma_prog = p;
	s_gamma_loc_k = glGetUniformLocation( p, "k" );
	s_gamma_loc_zoom = glGetUniformLocation( p, "zoom" );
	s_gamma_loc_tram = glGetUniformLocation( p, "tram" );
	s_gamma_loc_grille = glGetUniformLocation( p, "grille" );
	s_gamma_loc_taille = glGetUniformLocation( p, "taille" );
	s_gamma_loc_tv = glGetUniformLocation( p, "tv" );
	s_gamma_loc_sat = glGetUniformLocation( p, "sat" );
	s_gamma_loc_reve = glGetUniformLocation( p, "reve" );
	s_gamma_loc_seis = glGetUniformLocation( p, "seis" );
	GLint avant = 0;
	glGetIntegerv( GL_CURRENT_PROGRAM, &avant );
	glUseProgram( p );
	glUniform1i( glGetUniformLocation( p, "img" ), 0 );
	glUseProgram( avant );
	return true;
}

// Draws s_tex_resolve into the window's (x, y, w, h) through the ramp.
static GLuint desktop_fantome( void );

static void gamma_draw( int x, int y, int w, int h, GLuint img )
{
	GLint prog = 0, act = 0, tex = 0, vp[4];
	glGetIntegerv( GL_CURRENT_PROGRAM, &prog );
	glGetIntegerv( GL_ACTIVE_TEXTURE, &act );
	glGetIntegerv( GL_VIEWPORT, vp );
	glActiveTexture( GL_TEXTURE0 );
	glGetIntegerv( GL_TEXTURE_BINDING_2D, &tex );
	glPushAttrib( GL_ENABLE_BIT );
	glDisable( GL_DEPTH_TEST );
	glDisable( GL_CULL_FACE );
	glDisable( GL_BLEND );
	glDisable( GL_ALPHA_TEST );
	glDisable( GL_STENCIL_TEST );
	GLint buf = 0;
	glGetIntegerv( GL_ARRAY_BUFFER_BINDING, &buf );
	glBindBuffer( GL_ARRAY_BUFFER, 0 );

	glViewport( x, y, w, h );
	glUseProgram( s_gamma_prog );
	glUniform3f( s_gamma_loc_k, s_gamma_k[0], s_gamma_k[1], s_gamma_k[2] );
	{
		const DesktopConfig &cfg = desktop_config();
		float os = cfg.overscan < 0.0f ? 0.0f : cfg.overscan > 0.15f ? 0.15f : cfg.overscan;
		// Like the PS2 on a capture card (Marcus's footage): black bars of
		// about 4% of the width each side and a bit less top and bottom.
		glUniform2f( s_gamma_loc_zoom, 1.0f / ( 1.0f - 2.0f * os ), 1.0f / ( 1.0f - 1.6f * os ));
		// PS2 16-bit colour: 32 levels per channel.
		int bits = cfg.dither_bits < 2 ? 2 : cfg.dither_bits > 8 ? 8 : cfg.dither_bits;
		glUniform1f( s_gamma_loc_tram, cfg.ps2_dither ? (float)( 1 << bits ) : 0.0f );
		// Cells the size of a PS2 pixel (448 lines), rounded to whole
		// window pixels: 2 at 1080, 1 at 720.
		float cell = (float)(int)( h / 448.0f + 0.5f );
		glUniform3f( s_gamma_loc_grille, (float)x, (float)y, cell < 1.0f ? 1.0f : cell );
		float doux = cfg.soften < 0.0f ? 0.0f : cfg.soften > 1.0f ? 1.0f : cfg.soften;
		glUniform3f( s_gamma_loc_taille, (float)w, (float)h, doux );
		glUniform1f( s_gamma_loc_tv, cfg.tv_levels ? 1.0f : 0.0f );
		glUniform1f( s_gamma_loc_sat, cfg.saturation < 0.0f ? 0.0f : cfg.saturation > 2.0f ? 2.0f : cfg.saturation );
		float ra = 0.0f, rt = 0.0f, rh = 0.0f;
		if( !desktop_chaos_dream( &ra, &rt, &rh )) ra = rt = rh = 0.0f;
		glUniform3f( s_gamma_loc_reve, ra, rt, rh );
	}
	glBindTexture( GL_TEXTURE_2D, img );
	// Demented Chaos EARTHQUAKE!!!: the whole picture (game, HUD, cutscenes)
	// jolts and tilts, zoomed in just enough that no edge shows (done in the
	// shader: it reads the picture by window pixel, not by the quad)
	{
		float sx = 0.0f, sy = 0.0f, sr = 0.0f, sz = 1.0f;
		const float q = desktop_chaos_seisme();
		if( q > 0.0f )
		{
			const float t = (float)SDL_GetTicks() / 1000.0f;
			sx = q * 0.03f * ( 0.6f * sinf( t * 37.0f ) + 0.4f * sinf( t * 23.0f + 1.3f ));
			sy = q * 0.03f * ( 0.6f * sinf( t * 41.0f + 0.7f ) + 0.4f * sinf( t * 29.0f ));
			sr = q * 0.025f * sinf( t * 17.0f );
			const float asp = h > 0 ? (float)w / (float)h : 1.0f;
			sz = 1.0f + ( asp + 1.0f / asp ) * fabsf( sr ) + 2.2f * q * 0.03f + 0.001f;
		}
		glUniform4f( s_gamma_loc_seis, sx, sy, sr, sz );
	}
	const float qx[4] = { -1, 1, -1, 1 }, qy[4] = { -1, -1, 1, 1 };
	glBegin( GL_TRIANGLE_STRIP );
	glTexCoord2f( 0, 0 ); glVertex2f( qx[0], qy[0] );
	glTexCoord2f( 1, 0 ); glVertex2f( qx[1], qy[1] );
	glTexCoord2f( 0, 1 ); glVertex2f( qx[2], qy[2] );
	glTexCoord2f( 1, 1 ); glVertex2f( qx[3], qy[3] );
	glEnd();

	glBindBuffer( GL_ARRAY_BUFFER, buf );
	glPopAttrib();
	glBindTexture( GL_TEXTURE_2D, tex );
	glActiveTexture( act );
	glUseProgram( prog );
	glViewport( vp[0], vp[1], vp[2], vp[3] );
}

// Photo mode (desktop_photo_glue.cpp): the next presented frame, as shown
// (after the PS2-look pass), saved to photos\thug_<date>_<time>.png next to
// the exe; then two white frames as a flash.
static bool s_photo = false;
static int  s_photo_flash = 0;
static char s_photo_nom[64] = "";

extern "C" void desktop_photo_shot( void ) { s_photo = true; }
extern "C" const char *desktop_photo_last( void ) { return s_photo_nom; }

static void photo_ecrit( int x, int y, int w, int h )
{
	if( w <= 0 || h <= 0 ) return;
	std::vector<unsigned char> px( (size_t)w * h * 3 );
	glPixelStorei( GL_PACK_ALIGNMENT, 1 );
	glReadBuffer( GL_BACK );
	glReadPixels( x, y, w, h, GL_RGB, GL_UNSIGNED_BYTE, &px[0] );
	glPixelStorei( GL_PACK_ALIGNMENT, 4 );
	char *base = SDL_GetBasePath();
	std::string dossier = std::string( base ? base : "" ) + "photos";
	SDL_free( base );
#ifdef _WIN32
	CreateDirectoryA( dossier.c_str(), NULL );
#else
	mkdir( dossier.c_str(), 0755 );
#endif
	time_t t = time( NULL );
	struct tm *lt = localtime( &t );
	char nom[64];
	strftime( nom, sizeof( nom ), "thug_%Y%m%d_%H%M%S", lt );
	std::string f = dossier + "/" + nom + ".png";
	for( int k = 2; k < 100; ++k )
	{
		FILE *e = fopen( f.c_str(), "rb" );
		if( !e ) break;
		fclose( e );
		char suffixe[16];
		snprintf( suffixe, sizeof( suffixe ), "_%d", k );
		f = dossier + "/" + nom + suffixe + ".png";
	}
	stbi_flip_vertically_on_write( 1 );
	const int ok = stbi_write_png( f.c_str(), w, h, 3, &px[0], w * 3 );
	snprintf( s_photo_nom, sizeof( s_photo_nom ), "%s", ok ? f.substr( dossier.size() + 1 ).c_str() : "" );
	fprintf( stderr, "photo: %s %s\n", f.c_str(), ok ? "saved" : "FAILED" );
}

static float s_reve_tmp[3];

extern "C" void vglSwapBuffers( GLboolean )
{
	if( !s_window )
		return;
	tampons_envoyer();
	GLboolean scissor = glIsEnabled( GL_SCISSOR_TEST );
	if( scissor ) glDisable( GL_SCISSOR_TEST );

	int dw = desktop_window_width(), dh = desktop_window_height();
	// Fit, centred, keep the aspect ratio of the render target.
	int w = dw, h = ( dw * s_rt_h ) / s_rt_w;
	if( h > dh ) { h = dh; w = ( dh * s_rt_w ) / s_rt_h; }
	int x = ( dw - w ) / 2, y = ( dh - h ) / 2;
	// Cutscene letterbox on a 4:3 picture: the game renders 16:9 (aspect and
	// angle set by screen_setup_letterbox) and, like the PS2, the whole frame
	// is squeezed into a 16:9 band with black bars.
	if( s_letterbox && desktop_ecran_43())
	{
		const int nh = h * 3 / 4;
		y += ( h - nh ) / 2;
		h = nh;
	}

	dgl_glBindFramebuffer_real( GL_READ_FRAMEBUFFER, s_fbo );
	dgl_glBindFramebuffer_real( GL_DRAW_FRAMEBUFFER, 0 );
	glClearColor( 0, 0, 0, 1 );
	glClear( GL_COLOR_BUFFER_BIT );
	const DesktopConfig &cfg = desktop_config();
	const bool gamma = ( s_gamma_k[0] != 1.0f || s_gamma_k[1] != 1.0f || s_gamma_k[2] != 1.0f
	                     || cfg.ps2_dither || cfg.overscan > 0.0f || cfg.soften > 0.0f || cfg.ghosting > 0.0f || desktop_chaos_ghost() > 0.0f || desktop_chaos_seisme() > 0.0f || s_flou_script > 0.0f
	                     || cfg.tv_levels || cfg.saturation != 1.0f || desktop_chaos_dream( &s_reve_tmp[0], &s_reve_tmp[1], &s_reve_tmp[2] ))
	                   && gamma_prog();
	if( gamma )
	{
		dgl_glBindFramebuffer_real( GL_DRAW_FRAMEBUFFER, s_fbo_resolve );
		dgl_glBlitFramebuffer( 0, 0, s_rt_w, s_rt_h, 0, 0, s_rt_w, s_rt_h, GL_COLOR_BUFFER_BIT, GL_NEAREST );
		const GLuint img = desktop_fantome();
		dgl_glBindFramebuffer_real( GL_FRAMEBUFFER, 0 );
		gamma_draw( x, y, w, h, img );
	}
	else if( s_msaa > 1 || ( w != s_rt_w || h != s_rt_h ))
	{
		// MSAA needs a same-size resolve before a scaled blit.
		dgl_glBindFramebuffer_real( GL_DRAW_FRAMEBUFFER, s_fbo_resolve );
		dgl_glBlitFramebuffer( 0, 0, s_rt_w, s_rt_h, 0, 0, s_rt_w, s_rt_h, GL_COLOR_BUFFER_BIT, GL_NEAREST );
		dgl_glBindFramebuffer_real( GL_READ_FRAMEBUFFER, s_fbo_resolve );
		dgl_glBindFramebuffer_real( GL_DRAW_FRAMEBUFFER, 0 );
		dgl_glBlitFramebuffer( 0, 0, s_rt_w, s_rt_h, x, y, x + w, y + h, GL_COLOR_BUFFER_BIT, GL_LINEAR );
	}
	else
		dgl_glBlitFramebuffer( 0, 0, s_rt_w, s_rt_h, x, y, x + w, y + h, GL_COLOR_BUFFER_BIT, GL_NEAREST );

	if( s_photo )
	{
		s_photo = false;
		dgl_glBindFramebuffer_real( GL_FRAMEBUFFER, 0 );
		photo_ecrit( x, y, w, h );
		s_photo_flash = 2;
	}
	else if( s_photo_flash > 0 )
	{
		--s_photo_flash;
		dgl_glBindFramebuffer_real( GL_FRAMEBUFFER, 0 );
		glClearColor( 1, 1, 1, 1 );
		glClear( GL_COLOR_BUFFER_BIT );
	}

	cadence_attendre();
	{
		// Demented Chaos LAG!!!: frames held to 5-20 fps (the game steps by the
		// real time, so it's choppy, not slowed down)
		static Uint64 s_lag_der = 0;
		const int lag = desktop_chaos_lag();
		const Uint64 f = SDL_GetPerformanceFrequency(), t = SDL_GetPerformanceCounter();
		if( lag > 0 && s_lag_der )
		{
			const Uint64 voulu = f / (Uint64)lag;
			if( t - s_lag_der < voulu ) SDL_Delay( (Uint32)(( voulu - ( t - s_lag_der )) * 1000 / f ));
		}
		s_lag_der = SDL_GetPerformanceCounter();
	}
	SDL_GL_SwapWindow( s_window );
	desktop_watchdog_beat();
	cadence_mesure();
	dgl_glBindFramebuffer_real( GL_FRAMEBUFFER, s_bound_fb ? s_bound_fb : s_fbo );
	if( scissor ) glEnable( GL_SCISSOR_TEST );
	desktop_pump_events();
}

// Bink movies (movie_player.cpp): one decoded RGBA frame drawn over the
// whole render target, aspect kept, then presented like a game frame (same
// scaling and PS2-look pass).
static GLuint s_film_prog = 0, s_film_tex = 0;
static int    s_film_w = 0, s_film_h = 0;
static float  s_film_aspect = 0.0f;	// > 0: shape to show it at (emulated consoles), else w / h

extern "C" void desktop_movie_frame( const unsigned char *rgba, int w, int h )
{
	if( !s_window )
		return;
	if( !s_film_prog )
	{
		static const char *vs =
			"#version 120\n"
			"varying vec2 t;\n"
			"void main() { t = gl_MultiTexCoord0.xy; gl_Position = gl_Vertex; }\n";
		static const char *fs =
			"#version 120\n"
			"uniform sampler2D img;\n"
			"varying vec2 t;\n"
			"void main() { gl_FragColor = vec4(texture2D(img, t).rgb, 1.0); }\n";
		GLuint sh[2] = { dgl_glCreateShader_real( GL_VERTEX_SHADER ), dgl_glCreateShader_real( GL_FRAGMENT_SHADER ) };
		const char *src[2] = { vs, fs };
		GLuint p = glCreateProgram();
		for( int i = 0; i < 2; ++i )
		{
			dgl_glShaderSource_real( sh[i], 1, &src[i], NULL );
			glCompileShader( sh[i] );
			glAttachShader( p, sh[i] );
		}
		dgl_glLinkProgram( p );
		GLint ok = 0;
		glGetProgramiv( p, GL_LINK_STATUS, &ok );
		if( !ok )
		{
			DLOG( "!! movie: program refused" );
			return;
		}
		s_film_prog = p;
	}
	GLint prog = 0, act = 0, tex = 0, vp[4], buf = 0;
	glGetIntegerv( GL_CURRENT_PROGRAM, &prog );
	glGetIntegerv( GL_ACTIVE_TEXTURE, &act );
	glGetIntegerv( GL_VIEWPORT, vp );
	glActiveTexture( GL_TEXTURE0 );
	glGetIntegerv( GL_TEXTURE_BINDING_2D, &tex );
	glGetIntegerv( GL_ARRAY_BUFFER_BINDING, &buf );
	glPushAttrib( GL_ENABLE_BIT );
	glDisable( GL_DEPTH_TEST );
	glDisable( GL_CULL_FACE );
	glDisable( GL_BLEND );
	glDisable( GL_ALPHA_TEST );
	glDisable( GL_STENCIL_TEST );
	glDisable( GL_SCISSOR_TEST );
	glBindBuffer( GL_ARRAY_BUFFER, 0 );

	if( !s_film_tex )
		glGenTextures( 1, &s_film_tex );
	glBindTexture( GL_TEXTURE_2D, s_film_tex );
	glPixelStorei( GL_UNPACK_ALIGNMENT, 4 );
	glPixelStorei( GL_UNPACK_ROW_LENGTH, 0 );
	if( w != s_film_w || h != s_film_h )
	{
		glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR );
		glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR );
		glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE );
		glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE );
		glTexImage2D( GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba );
		s_film_w = w; s_film_h = h;
	}
	else
		glTexSubImage2D( GL_TEXTURE_2D, 0, 0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, rgba );

	dgl_glBindFramebuffer_real( GL_FRAMEBUFFER, s_fbo );
	glViewport( 0, 0, s_rt_w, s_rt_h );
	glClearColor( 0, 0, 0, 1 );
	glClear( GL_COLOR_BUFFER_BIT );
	// Fit inside the render target, which the present scales to 4:3 or 16:9.
	const float cible = desktop_ecran_43() ? 4.0f / 3.0f : 16.0f / 9.0f;
	const float film = s_film_aspect > 0.0f ? s_film_aspect : (float)w / (float)h;
	float sx = 1.0f, sy = 1.0f;
	if( film > cible ) sy = cible / film; else sx = film / cible;
	glUseProgram( s_film_prog );
	glUniform1i( glGetUniformLocation( s_film_prog, "img" ), 0 );
	glBegin( GL_TRIANGLE_STRIP );
	glTexCoord2f( 0, 1 ); glVertex2f( -sx, -sy );
	glTexCoord2f( 1, 1 ); glVertex2f(  sx, -sy );
	glTexCoord2f( 0, 0 ); glVertex2f( -sx,  sy );
	glTexCoord2f( 1, 0 ); glVertex2f(  sx,  sy );
	glEnd();

	glBindBuffer( GL_ARRAY_BUFFER, buf );
	glPopAttrib();
	glBindTexture( GL_TEXTURE_2D, tex );
	glActiveTexture( act );
	glUseProgram( prog );
	glViewport( vp[0], vp[1], vp[2], vp[3] );
	const bool lb = s_letterbox;
	s_letterbox = false;
	vglSwapBuffers( GL_FALSE );
	s_letterbox = lb;
}

// Extra Games (retro_frontend.cpp): a console frame shown at the console's
// picture shape (a PS1 512x240 frame is still 4:3 on the TV).
extern "C" void desktop_retro_frame( const unsigned char *rgba, int w, int h, float aspect )
{
	s_film_aspect = aspect;
	desktop_movie_frame( rgba, w, h );
	s_film_aspect = 0.0f;
}


// Frame pacing. The game's logic advances one step per displayed frame and
// expects the Vita's 60 Hz (or 30 with swap interval 2). On a 144 Hz monitor
// vsync alone would run it 2.4x too fast, so frames are paced by the clock;
// vsync is kept only when the refresh rate is a multiple of the target rate.
static bool   s_vsync_rythme = false;	// vsync paces the frames itself
static int    s_intervalle = 1;		// Vita vsyncs per frame (1 = 60 fps, 2 = 30)
static Uint64 s_prochaine = 0;		// perf-counter time the next frame may show
static int    s_hz = 0;			// display refresh rate
static int    s_vblanks_par_image = 0;	// vsync paced: refreshes per frame
static Uint64 s_derniere = 0;		// perf-counter time of the last present
static double s_pas = 1.0 / 60.0;	// time the last frame was on screen, seconds

// How long the frame just presented stays on screen, which is how far the
// game should step. Measured CPU time jitters by a millisecond or two around
// the true value (timer sleeps, driver queueing); stepping by it makes motion
// wobble against a display that shows frames at exact intervals. So it is
// snapped to what the display actually does: whole refreshes with vsync,
// whole pacing periods with the timer.
static void cadence_mesure( void )
{
	const Uint64 f = SDL_GetPerformanceFrequency();
	const Uint64 t = SDL_GetPerformanceCounter();
	const double dt = s_derniere ? (double)( t - s_derniere ) / (double)f : 1.0 / 60.0;
	s_derniere = t;
	double unite;
	if( s_vsync_rythme && s_hz > 0 )
		unite = 1.0 / s_hz;
	else
		unite = s_intervalle / (double)desktop_max_fps();
	// Snapped only when the time is near a whole number of them: a frame
	// that genuinely ran late (no vsync to wait for) keeps its real length,
	// or the game would fall behind the clock.
	const double r = dt / unite;
	double n = floor( r + 0.5 );
	if( n < 1.0 ) n = 1.0;
	if( s_vsync_rythme && n < s_vblanks_par_image ) n = s_vblanks_par_image;
	s_pas = ( fabs( r - n ) < 0.25 ) ? n * unite : dt;
}

extern "C" double desktop_frame_step( void ) { return s_pas; }

// Fullscreen flag Alt+Enter goes back to.
extern "C" Uint32 desktop_fullscreen_flag( void ) { return s_plein; }

extern "C" void desktop_cadence_refresh( void ) { if( s_window ) cadence_vsync(); }

static void cadence_vsync( void )
{
	const DesktopConfig &cfg = desktop_config();
	int hz = 0;
	SDL_DisplayMode m;
	if( s_window && SDL_GetCurrentDisplayMode( SDL_GetWindowDisplayIndex( s_window ), &m ) == 0 )
		hz = m.refresh_rate;
	const int fps = desktop_max_fps() / s_intervalle;
	// 59 Hz is how Windows reports 59.94 Hz (and 119 for 119.88): close
	// enough to vsync at, since the game steps by elapsed time.
	const int n = ( hz + fps / 2 ) / fps;
	s_hz = hz;
	s_vsync_rythme = cfg.vsync && n >= 1 && abs( hz - n * fps ) <= 1
	                 && SDL_GL_SetSwapInterval( n ) == 0;
	s_vblanks_par_image = s_vsync_rythme ? n : 0;
	if( !s_vsync_rythme )
		SDL_GL_SetSwapInterval( 0 );
	DLOG( "frame pacing: %d fps, display %d Hz, vsync %s", fps, hz,
	      s_vsync_rythme ? "on" : "off (timer)" );
}

static void cadence_attendre( void )
{
	if( s_vsync_rythme )
		return;
	const Uint64 f = SDL_GetPerformanceFrequency();
	const Uint64 periode = f * s_intervalle / desktop_max_fps();
	Uint64 t = SDL_GetPerformanceCounter();
	if( s_prochaine == 0 || t > s_prochaine + periode * 4 )
		s_prochaine = t;			// first frame, or far behind (loading): restart
	while( t < s_prochaine )
	{
		const Uint64 reste_ms = ( s_prochaine - t ) * 1000 / f;
		if( reste_ms > 2 )
			SDL_Delay( (Uint32)( reste_ms - 1 ));
		t = SDL_GetPerformanceCounter();
	}
	s_prochaine += periode;
}

extern "C" void desktop_swap_interval( int n )
{
	s_intervalle = ( n >= 2 ) ? 2 : 1;
	cadence_vsync();
}

extern "C" size_t vglMemFree( vglMemType ) { return 512u * 1024u * 1024u; }
extern "C" void vglSetVertexBufferSize( uint32_t ) {}
extern "C" void vglSetFragmentBufferSize( uint32_t ) {}
extern "C" void vglSetVDMBufferSize( uint32_t ) {}
extern "C" void vglSetParamBufferSize( uint32_t ) {}
extern "C" void vglUseCachedMem( GLboolean ) {}
extern "C" void vglLazyFree( void *addr ) { free( addr ); }
extern "C" void *vglReserveVertexUniformBuffer( void *, unsigned int ) { return NULL; }
extern "C" void vglGetShaderBinary( GLuint, GLsizei, GLsizei *length, void * ) { if( length ) *length = 0; }
extern "C" void glShaderBinary( GLsizei, const GLuint *, GLenum, const void *, GLsizei ) {}

// Texture data pointer: only a diagnostic command reads it ("texsum").
static std::vector<unsigned char> s_tex_readback;
extern "C" void *vglGetTexDataPointer( GLenum target )
{
	GLint w = 0, h = 0;
	glGetTexLevelParameteriv( target, 0, GL_TEXTURE_WIDTH, &w );
	glGetTexLevelParameteriv( target, 0, GL_TEXTURE_HEIGHT, &h );
	if( w <= 0 || h <= 0 )
		return NULL;
	s_tex_readback.resize( (size_t)w * h * 4 + 16384 );
	glGetTexImage( target, 0, GL_RGBA, GL_UNSIGNED_BYTE, &s_tex_readback[0] );
	return &s_tex_readback[0];
}

// "GXM descriptor" of the bound texture: a stable handle naming the GL
// texture. The desktop draw paths bind gl_name.
static std::map<GLuint, SceGxmTexture *> s_gxm_tex;
extern "C" SceGxmTexture *vglGetGxmTexture( GLenum target )
{
	GLint name = 0;
	glGetIntegerv( GL_TEXTURE_BINDING_2D, &name );
	if( name <= 0 )
		return NULL;
	SceGxmTexture *&p = s_gxm_tex[(GLuint)name];
	if( !p )
		p = (SceGxmTexture *)calloc( 1, sizeof( SceGxmTexture ));
	GLint w = 0, h = 0, f = 0;
	glGetTexLevelParameteriv( target, 0, GL_TEXTURE_WIDTH, &w );
	glGetTexLevelParameteriv( target, 0, GL_TEXTURE_HEIGHT, &h );
	glGetTexLevelParameteriv( target, 0, GL_TEXTURE_INTERNAL_FORMAT, &f );
	p->gl_name = (GLuint)name;
	p->width = (unsigned)w;
	p->height = (unsigned)h;
	p->format = (unsigned)f;
	return p;
}

extern "C" unsigned int sceGxmTextureGetWidth( const SceGxmTexture *t )  { return t ? t->width : 0; }
extern "C" unsigned int sceGxmTextureGetHeight( const SceGxmTexture *t ) { return t ? t->height : 0; }
extern "C" SceGxmTextureFormat sceGxmTextureGetFormat( const SceGxmTexture *t )
{
	// 0x0C000000 = Vita 32-bit RGBA family, which is what texsum checks for.
	return ( t && ( t->format == GL_RGBA8 || t->format == GL_RGBA )) ? 0x0C000000 : 0;
}

// -- Region clip (shadow pass) -> scissor --------------------------------------
SceGxmContext *gxm_context = NULL;
extern "C" int sceGxmSetRegionClip( SceGxmContext *, int mode, unsigned int x0, unsigned int y0,
                                    unsigned int x1, unsigned int y1 )
{
	if( mode == SCE_GXM_REGION_CLIP_OUTSIDE )
	{
		// GXM: inclusive pixel rectangle, y down from the top on the display.
		// vitaGL FBOs are stored flipped, so there the caller already passes GL y.
		glEnable( GL_SCISSOR_TEST );
		const GLint gy = is_rendering_display ? (GLint)( VIRT_H - 1 - y1 ) : (GLint)y0;
		desktop_glScissor( (GLint)x0, gy, (GLsizei)( x1 - x0 + 1 ), (GLsizei)( y1 - y0 + 1 ));
	}
	else
		glDisable( GL_SCISSOR_TEST );
	return 0;
}

// -- Coordinate-scaling wrappers ------------------------------------------------------
static inline bool on_screen( void ) { return s_bound_fb == 0; }
static inline int sx( int v ) { return (int)(( (long long)v * s_rt_w + VIRT_W / 2 ) / VIRT_W ); }
static inline int sy( int v ) { return (int)(( (long long)v * s_rt_h + VIRT_H / 2 ) / VIRT_H ); }

// Viewport and scissor as the game set them (screen = Vita 960x544
// coordinates). Like vitaGL, they are state that follows the game across
// render-target switches: p_ombre.cpp restores the screen viewport while its
// shadow map is still bound, then binds the screen. So the real GL values are
// recomputed for whichever target is bound.
static GLint s_vp[4] = { 0, 0, VIRT_W, VIRT_H };
static GLint s_sc[4] = { 0, 0, VIRT_W, VIRT_H };

static void appliquer_vp( void )
{
	const GLint x = s_vp[0], y = s_vp[1], w = s_vp[2], h = s_vp[3];
	if( on_screen())
		glViewport( sx( x ), sy( y ), sx( x + w ) - sx( x ), sy( y + h ) - sy( y ));
	else
		glViewport( x, y, w, h );
}

static void appliquer_sc( void )
{
	const GLint x = s_sc[0], y = s_sc[1], w = s_sc[2], h = s_sc[3];
	if( on_screen())
		glScissor( sx( x ), sy( y ), sx( x + w ) - sx( x ), sy( y + h ) - sy( y ));
	else
		glScissor( x, y, w, h );
}

extern "C" void desktop_glViewport( GLint x, GLint y, GLsizei w, GLsizei h )
{
	s_vp[0] = x; s_vp[1] = y; s_vp[2] = w; s_vp[3] = h;
	appliquer_vp();
}

extern "C" void desktop_glScissor( GLint x, GLint y, GLsizei w, GLsizei h )
{
	s_sc[0] = x; s_sc[1] = y; s_sc[2] = w; s_sc[3] = h;
	appliquer_sc();
}

extern "C" void desktop_glGetIntegerv( GLenum pname, GLint *v )
{
	if( pname == GL_FRAMEBUFFER_BINDING )
	{
		*v = (GLint)s_bound_fb;
		return;
	}
	if( pname == GL_VIEWPORT || pname == GL_SCISSOR_BOX )
	{
		const GLint *src = ( pname == GL_VIEWPORT ) ? s_vp : s_sc;
		for( int i = 0; i < 4; ++i ) v[i] = src[i];
		return;
	}
	glGetIntegerv( pname, v );
}

extern "C" void desktop_glReadPixels( GLint x, GLint y, GLsizei w, GLsizei h, GLenum format, GLenum type, void *pixels )
{
	if( !on_screen())
	{
		glReadPixels( x, y, w, h, format, type, pixels );
		return;
	}
	// The game samples the screen at Vita coordinates (probes, screenshots).
	// MSAA buffers can't be read directly: resolve first.
	GLuint src = s_fbo;
	if( s_msaa > 1 )
	{
		dgl_glBindFramebuffer_real( GL_READ_FRAMEBUFFER, s_fbo );
		dgl_glBindFramebuffer_real( GL_DRAW_FRAMEBUFFER, s_fbo_resolve );
		dgl_glBlitFramebuffer( 0, 0, s_rt_w, s_rt_h, 0, 0, s_rt_w, s_rt_h, GL_COLOR_BUFFER_BIT, GL_NEAREST );
		src = s_fbo_resolve;
	}
	dgl_glBindFramebuffer_real( GL_FRAMEBUFFER, src );
	if( w == 1 && h == 1 )
		glReadPixels( sx( x ), sy( y ), 1, 1, format, type, pixels );
	else
	{
		// Nearest sampling of the full-size image back to w x h.
		std::vector<unsigned char> full( (size_t)s_rt_w * s_rt_h * 4 );
		glReadPixels( 0, 0, s_rt_w, s_rt_h, GL_RGBA, GL_UNSIGNED_BYTE, &full[0] );
		unsigned char *o = (unsigned char *)pixels;
		for( int j = 0; j < h; ++j )
			for( int i = 0; i < w; ++i )
			{
				const int fx = sx( x + i ) < s_rt_w ? sx( x + i ) : s_rt_w - 1;
				const int fy = sy( y + j ) < s_rt_h ? sy( y + j ) : s_rt_h - 1;
				memcpy( o + ((size_t)j * w + i ) * 4, &full[((size_t)fy * s_rt_w + fx ) * 4], 4 );
			}
	}
	dgl_glBindFramebuffer_real( GL_FRAMEBUFFER, s_fbo );
}

extern "C" void desktop_glBindFramebuffer( GLenum target, GLuint fb )
{
	const bool changement = ( fb != s_bound_fb );
	s_bound_fb = fb;
	is_rendering_display = fb ? GL_FALSE : GL_TRUE;
	dgl_glBindFramebuffer_real( target, fb ? fb : s_fbo );
	if( changement )
	{
		appliquer_vp();
		appliquer_sc();
	}
}

extern "C" GLuint desktop_screen_fbo( void ) { return s_fbo; }
extern "C" GLuint desktop_screen_resolve( int *w, int *h )
{
	dgl_glBindFramebuffer_real( GL_READ_FRAMEBUFFER, s_fbo );
	dgl_glBindFramebuffer_real( GL_DRAW_FRAMEBUFFER, s_fbo_resolve );
	dgl_glBlitFramebuffer( 0, 0, s_rt_w, s_rt_h, 0, 0, s_rt_w, s_rt_h, GL_COLOR_BUFFER_BIT, GL_NEAREST );
	dgl_glBindFramebuffer_real( GL_FRAMEBUFFER, s_bound_fb ? s_bound_fb : s_fbo );
	if( w ) *w = s_rt_w;
	if( h ) *h = s_rt_h;
	return s_tex_resolve;
}

// -- Shaders: Cg stages translated to GLSL ---------------------------------------------
static std::map<GLuint, bool> s_cg_vertex;		// shader -> is a Cg vertex shader

extern "C" GLuint desktop_glCreateShader( GLenum type )
{
	if( type == GL_CG_VERTEX_SHADER_EXT || type == GL_CG_FRAGMENT_SHADER_EXT )
	{
		const bool vs = ( type == GL_CG_VERTEX_SHADER_EXT );
		GLuint sh = dgl_glCreateShader_real( vs ? GL_VERTEX_SHADER : GL_FRAGMENT_SHADER );
		s_cg_vertex[sh] = vs;
		return sh;
	}
	return dgl_glCreateShader_real( type );
}

extern "C" void desktop_glShaderSource( GLuint shader, GLsizei count, const GLchar *const *string, const GLint *length )
{
	std::map<GLuint, bool>::iterator it = s_cg_vertex.find( shader );
	if( it == s_cg_vertex.end())
	{
		dgl_glShaderSource_real( shader, count, string, length );
		return;
	}
	std::string cg;
	for( GLsizei i = 0; i < count; ++i )
		cg += ( length && length[i] >= 0 ) ? std::string( string[i], length[i] ) : std::string( string[i] );
	std::string glsl, err;
	if( !cg_to_glsl( cg.c_str(), it->second, glsl, err ))
	{
		DLOG( "!! Cg translation failed (%s): %s", err.c_str(), cg.c_str());
		glsl = it->second ? "#version 120\nvoid main(){ gl_Position = vec4(2.0,2.0,2.0,1.0); }\n"
		                  : "#version 120\nvoid main(){ discard; }\n";
	}
	const GLchar *p = glsl.c_str();
	dgl_glShaderSource_real( shader, 1, &p, NULL );
	if( desktop_config().dump_shaders )
	{
		static int n = 0;
		DLOG( "shader %d (%s):\n%s", n++, it->second ? "vertex" : "fragment", p );
	}
}

extern "C" void desktop_glLinkProgram( GLuint program )
{
	dgl_glLinkProgram( program );
	GLint ok = 0;
	dgl_glGetProgramiv( program, GL_LINK_STATUS, &ok );
	if( !ok )
	{
		char log[2048];
		GLsizei n = 0;
		dgl_glGetProgramInfoLog( program, sizeof( log ) - 1, &n, log );
		log[( n > 0 && n < (GLsizei)sizeof( log )) ? n : 0] = 0;
		DLOG( "!! program link failed: %s", log );
	}
}

// -- CPU copies of buffers (see desktop_buffer_data in vitaGL.h) -------------------
struct SCopieTampon
{
	std::vector<unsigned char> octets;
	bool sale;			// handed out since the last upload: may have been written
};
static std::map<GLuint, SCopieTampon> s_copies;
static std::vector<GLuint> s_sales;

static GLuint tampon_lie( GLenum target )
{
	GLint n = 0;
	glGetIntegerv( target == GL_ELEMENT_ARRAY_BUFFER ? GL_ELEMENT_ARRAY_BUFFER_BINDING : GL_ARRAY_BUFFER_BINDING, &n );
	return (GLuint)n;
}

extern "C" unsigned char *desktop_buffer_data( GLuint name )
{
	if( !name )
		return NULL;
	std::map<GLuint, SCopieTampon>::iterator it = s_copies.find( name );
	if( it == s_copies.end())
	{
		GLint avant = 0, taille = 0;
		glGetIntegerv( GL_ARRAY_BUFFER_BINDING, &avant );
		glBindBuffer( GL_ARRAY_BUFFER, name );
		glGetBufferParameteriv( GL_ARRAY_BUFFER, GL_BUFFER_SIZE, &taille );
		SCopieTampon &c = s_copies[name];
		c.sale = false;
		if( taille > 0 )
		{
			c.octets.resize( (size_t)taille );
			glGetBufferSubData( GL_ARRAY_BUFFER, 0, taille, &c.octets[0] );
		}
		glBindBuffer( GL_ARRAY_BUFFER, (GLuint)avant );
		it = s_copies.find( name );
	}
	if( it->second.octets.empty())
		return NULL;
	if( !it->second.sale )
	{
		it->second.sale = true;
		s_sales.push_back( name );
	}
	return &it->second.octets[0];
}

extern "C" void desktop_glBufferData( GLenum target, GLsizeiptr size, const void *data, GLenum usage )
{
	glBufferData( target, size, data, usage );
	if( s_copies.empty())
		return;
	std::map<GLuint, SCopieTampon>::iterator it = s_copies.find( tampon_lie( target ));
	if( it == s_copies.end())
		return;
	it->second.octets.assign( (size_t)size, 0 );
	if( data && size > 0 )
		memcpy( &it->second.octets[0], data, (size_t)size );
}

extern "C" void desktop_glBufferSubData( GLenum target, GLintptr offset, GLsizeiptr size, const void *data )
{
	glBufferSubData( target, offset, size, data );
	if( s_copies.empty())
		return;
	std::map<GLuint, SCopieTampon>::iterator it = s_copies.find( tampon_lie( target ));
	if( it != s_copies.end() && (size_t)( offset + size ) <= it->second.octets.size())
		memcpy( &it->second.octets[(size_t)offset], data, (size_t)size );
}

extern "C" void desktop_glDeleteBuffers( GLsizei n, const GLuint *buffers )
{
	for( GLsizei i = 0; i < n; ++i )
		s_copies.erase( buffers[i] );
	glDeleteBuffers( n, buffers );
}

// End of frame: copies handed out this frame go back to the GPU.
static void tampons_envoyer( void )
{
	if( s_sales.empty())
		return;
	GLint avant = 0;
	glGetIntegerv( GL_ARRAY_BUFFER_BINDING, &avant );
	for( size_t i = 0; i < s_sales.size(); ++i )
	{
		std::map<GLuint, SCopieTampon>::iterator it = s_copies.find( s_sales[i] );
		if( it == s_copies.end())
			continue;
		it->second.sale = false;
		if( it->second.octets.empty())
			continue;
		glBindBuffer( GL_ARRAY_BUFFER, it->first );
		glBufferSubData( GL_ARRAY_BUFFER, 0, (GLsizeiptr)it->second.octets.size(), &it->second.octets[0] );
	}
	s_sales.clear();
	glBindBuffer( GL_ARRAY_BUFFER, (GLuint)avant );
}

// ---------------------------------------------------------------------------
// SSAO: ambient occlusion from the depth buffer, multiplied onto the 3D image
// after the world's opaque pass (before translucents and the 2D). The world
// projection comes from the engine (desktop_ssao_projection); AO is computed
// at half size and blurred with depth-aware weights when it is applied.
// ---------------------------------------------------------------------------

static float  s_proj[4] = { 0, 0, 4.0f, 100000.0f };	// tanH, tanV, near, far
static bool   s_proj_ok = false;
static GLuint s_ao_dep_tex = 0, s_ao_dep_fbo = 0, s_ao_tex = 0, s_ao_fbo = 0;
static GLuint s_ao_prog = 0, s_ao_mix = 0;
static GLint  s_ao_l_proj = -1, s_ao_l_par = -1, s_ao_l_tx = -1;
static GLint  s_mix_l_proj = -1, s_mix_l_hx = -1;
static int    s_ao_etat = 0;		// 0 not tried, 1 ready, -1 off

extern "C" void desktop_ssao_projection( float f, float aspect, float znear, float zfar )
{
	if( f <= 0.0f || aspect <= 0.0f )
		return;
	s_proj[0] = aspect / f;
	s_proj[1] = 1.0f / f;
	s_proj[2] = znear;
	s_proj[3] = zfar;
	s_proj_ok = true;
}

#define AO_GLSL_COMMUN \
	"#version 120\n" \
	"uniform sampler2D dep;\n" \
	"uniform vec4 proj;\n" \
	"varying vec2 t;\n" \
	"float lin(float d) { float z = d * 2.0 - 1.0;\n" \
	"	return 2.0 * proj.z * proj.w / ((proj.w + proj.z) - z * (proj.w - proj.z)); }\n" \
	"vec3 pos(vec2 uv) { float z = lin(texture2D(dep, uv).r);\n" \
	"	return vec3((uv * 2.0 - 1.0) * proj.xy * z, -z); }\n"

static const char *s_ao_vs =
	"#version 120\n"
	"varying vec2 t;\n"
	"void main() { t = gl_MultiTexCoord0.xy; gl_Position = gl_Vertex; }\n";

static const char *s_ao_fs =
	AO_GLSL_COMMUN
	"uniform vec3 par;\n"		// radius, strength, fade distance
	"uniform vec2 tx;\n"		// one full-size texel
	"void main() {\n"
	"	float d = texture2D(dep, t).r;\n"
	"	vec3 P = pos(t);\n"
	"	float z = -P.z;\n"
	"	if (d >= 0.99999 || z > par.z) { gl_FragColor = vec4(1.0); return; }\n"
	// Normal from the neighbours on the nearer side (no smearing across edges),
	// 3 texels away: one texel apart, depth steps on ground seen at a low
	// angle tilt the normal row by row -- horizontal bands of false occlusion.
	"	vec2 e = 3.0 * tx;\n"
	"	vec3 pr = pos(t + vec2(e.x, 0.0)) - P, pl = P - pos(t - vec2(e.x, 0.0));\n"
	"	vec3 pu = pos(t + vec2(0.0, e.y)) - P, pd = P - pos(t - vec2(0.0, e.y));\n"
	"	vec3 dx = abs(pr.z) < abs(pl.z) ? pr : pl;\n"
	"	vec3 dy = abs(pu.z) < abs(pd.z) ? pu : pd;\n"
	"	vec3 N = normalize(cross(dx, dy));\n"
	"	if (dot(N, P) > 0.0) N = -N;\n"
	"	vec2 r = min(vec2(0.15), 0.5 * par.x / (z * proj.xy));\n"
	"	float a = 6.2831853 * fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))));\n"
	"	float occ = 0.0;\n"
	"	for (int i = 0; i < 12; ++i) {\n"
	"		float k = (float(i) + 0.5) / 12.0;\n"
	"		float g = a + float(i) * 2.3999632;\n"
	"		vec3 v = pos(t + vec2(cos(g), sin(g)) * r * sqrt(k)) - P;\n"
	"		float l = length(v) + 0.001;\n"
	"		occ += max(0.0, (dot(v, N) - 0.001 * z) / l - 0.1) * (1.0 - smoothstep(0.6 * par.x, par.x, l));\n"
	"	}\n"
	"	float ao = 1.0 - par.y * min(1.0, occ / 3.0);\n"
	"	ao = mix(ao, 1.0, smoothstep(0.6 * par.z, par.z, z));\n"
	"	gl_FragColor = vec4(vec3(clamp(ao, 0.0, 1.0)), 1.0);\n"
	"}\n";

static const char *s_mix_fs =
	AO_GLSL_COMMUN
	"uniform sampler2D ao;\n"
	"uniform vec2 hx;\n"		// one half-size texel
	"void main() {\n"
	"	float zc = lin(texture2D(dep, t).r);\n"
	"	float s = 0.0, w = 0.0;\n"
	"	for (int j = -2; j <= 2; ++j)\n"
	"		for (int i = -2; i <= 2; ++i) {\n"
	"			vec2 o = vec2(float(i), float(j)) * hx;\n"
	"			float zs = lin(texture2D(dep, t + o).r);\n"
	"			float k = exp(-abs(zs - zc) / (0.03 * zc));\n"
	"			s += texture2D(ao, t + o).r * k;\n"
	"			w += k;\n"
	"		}\n"
	"	float a = s / max(w, 0.0001);\n"
	"	gl_FragColor = vec4(a, a, a, 1.0);\n"
	"}\n";

static GLuint ao_lier( const char *vs, const char *fs, const char *nom )
{
	GLuint sh[2] = { dgl_glCreateShader_real( GL_VERTEX_SHADER ), dgl_glCreateShader_real( GL_FRAGMENT_SHADER ) };
	const char *src[2] = { vs, fs };
	GLuint p = glCreateProgram();
	for( int i = 0; i < 2; ++i )
	{
		dgl_glShaderSource_real( sh[i], 1, &src[i], NULL );
		glCompileShader( sh[i] );
		GLint ok = 0;
		glGetShaderiv( sh[i], GL_COMPILE_STATUS, &ok );
		if( !ok )
		{
			char log[1024] = "";
			glGetShaderInfoLog( sh[i], sizeof( log ), NULL, log );
			DLOG( "!! SSAO %s shader: %s", nom, log );
			return 0;
		}
		glAttachShader( p, sh[i] );
	}
	dgl_glLinkProgram( p );
	GLint ok = 0;
	glGetProgramiv( p, GL_LINK_STATUS, &ok );
	if( !ok )
	{
		DLOG( "!! SSAO %s program refused", nom );
		return 0;
	}
	return p;
}

// Single-sample copy of the scene depth, shared by SSAO and the sun shadows.
static int s_dep_etat = 0;		// 0 not tried, 1 ready, -1 failed

static bool dep_pret( void )
{
	if( s_dep_etat )
		return s_dep_etat > 0;
	s_dep_etat = -1;
	GLint tex = 0;
	glGetIntegerv( GL_TEXTURE_BINDING_2D, &tex );
	glGenTextures( 1, &s_ao_dep_tex );
	glBindTexture( GL_TEXTURE_2D, s_ao_dep_tex );
	glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST );
	glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST );
	glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE );
	glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE );
	glTexImage2D( GL_TEXTURE_2D, 0, GL_DEPTH24_STENCIL8, s_rt_w, s_rt_h, 0, GL_DEPTH_STENCIL, GL_UNSIGNED_INT_24_8, NULL );
	glBindTexture( GL_TEXTURE_2D, tex );
	dgl_glGenFramebuffers( 1, &s_ao_dep_fbo );
	dgl_glBindFramebuffer_real( GL_FRAMEBUFFER, s_ao_dep_fbo );
	dgl_glFramebufferTexture2D( GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_TEXTURE_2D, s_ao_dep_tex, 0 );
	glDrawBuffer( GL_NONE );
	glReadBuffer( GL_NONE );
	const GLenum st = dgl_glCheckFramebufferStatus( GL_FRAMEBUFFER );
	dgl_glBindFramebuffer_real( GL_FRAMEBUFFER, s_fbo );
	if( st != GL_FRAMEBUFFER_COMPLETE )
	{
		DLOG( "!! depth copy target incomplete (0x%x)", (unsigned)st );
		return false;
	}
	s_dep_etat = 1;
	return true;
}

// Depth copy (resolves MSAA: one sample per pixel). Leaves s_fbo bound.
static void copier_profondeur( void )
{
	dgl_glBindFramebuffer_real( GL_READ_FRAMEBUFFER, s_fbo );
	dgl_glBindFramebuffer_real( GL_DRAW_FRAMEBUFFER, s_ao_dep_fbo );
	dgl_glBlitFramebuffer( 0, 0, s_rt_w, s_rt_h, 0, 0, s_rt_w, s_rt_h, GL_DEPTH_BUFFER_BIT, GL_NEAREST );
	dgl_glBindFramebuffer_real( GL_FRAMEBUFFER, s_fbo );
}

static bool ao_pret( void )
{
	if( s_ao_etat )
		return s_ao_etat > 0;
	s_ao_etat = -1;
	const DesktopConfig &cfg = desktop_config();
	if( !cfg.ssao )
		return false;

	s_ao_prog = ao_lier( s_ao_vs, s_ao_fs, "occlusion" );
	s_ao_mix  = ao_lier( s_ao_vs, s_mix_fs, "blur" );
	if( !s_ao_prog || !s_ao_mix )
		return false;
	GLint avant = 0;
	glGetIntegerv( GL_CURRENT_PROGRAM, &avant );
	glUseProgram( s_ao_prog );
	glUniform1i( glGetUniformLocation( s_ao_prog, "dep" ), 0 );
	s_ao_l_proj = glGetUniformLocation( s_ao_prog, "proj" );
	s_ao_l_par  = glGetUniformLocation( s_ao_prog, "par" );
	s_ao_l_tx   = glGetUniformLocation( s_ao_prog, "tx" );
	glUseProgram( s_ao_mix );
	glUniform1i( glGetUniformLocation( s_ao_mix, "dep" ), 0 );
	glUniform1i( glGetUniformLocation( s_ao_mix, "ao" ), 1 );
	s_mix_l_proj = glGetUniformLocation( s_ao_mix, "proj" );
	s_mix_l_hx   = glGetUniformLocation( s_ao_mix, "hx" );
	glUseProgram( avant );

	if( !dep_pret())
		return false;
	GLint tex = 0;
	glGetIntegerv( GL_TEXTURE_BINDING_2D, &tex );
	glGenTextures( 1, &s_ao_tex );
	glBindTexture( GL_TEXTURE_2D, s_ao_tex );
	glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR );
	glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR );
	glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE );
	glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE );
	glTexImage2D( GL_TEXTURE_2D, 0, GL_RGBA8, ( s_rt_w + 1 ) / 2, ( s_rt_h + 1 ) / 2, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL );
	glBindTexture( GL_TEXTURE_2D, tex );

	const GLenum st1 = GL_FRAMEBUFFER_COMPLETE;
	dgl_glGenFramebuffers( 1, &s_ao_fbo );
	dgl_glBindFramebuffer_real( GL_FRAMEBUFFER, s_ao_fbo );
	dgl_glFramebufferTexture2D( GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, s_ao_tex, 0 );
	const GLenum st2 = dgl_glCheckFramebufferStatus( GL_FRAMEBUFFER );
	dgl_glBindFramebuffer_real( GL_FRAMEBUFFER, s_fbo );
	if( st1 != GL_FRAMEBUFFER_COMPLETE || st2 != GL_FRAMEBUFFER_COMPLETE )
	{
		DLOG( "!! SSAO targets incomplete (0x%x, 0x%x), SSAO off", (unsigned)st1, (unsigned)st2 );
		return false;
	}
	DLOG( "SSAO on: strength %.2f, radius %.0f", cfg.ssao_strength, cfg.ssao_radius );
	s_ao_etat = 1;
	return true;
}

static void ao_quad( void )
{
	glBegin( GL_TRIANGLE_STRIP );
	glTexCoord2f( 0, 0 ); glVertex2f( -1, -1 );
	glTexCoord2f( 1, 0 ); glVertex2f(  1, -1 );
	glTexCoord2f( 0, 1 ); glVertex2f( -1,  1 );
	glTexCoord2f( 1, 1 ); glVertex2f(  1,  1 );
	glEnd();
}

extern "C" void desktop_ssao( void )
{
	// Full-screen 3D only (split screen draws the world once per viewport).
	static unsigned s_n_ok = 0, s_n_saut[4] = { 0, 0, 0, 0 };
	const int saut = !s_window || !on_screen() ? 1 : !s_proj_ok ? 2
	               : ( s_vp[0] != 0 || s_vp[1] != 0 || s_vp[2] < VIRT_W || s_vp[3] < VIRT_H ) ? 3 : 0;
	if(( s_n_ok + s_n_saut[1] + s_n_saut[2] + s_n_saut[3] ) % 1800 == 1799 )
		DLOG( "SSAO: %u frames applied, skipped %u offscreen / %u no projection / %u viewport (last %d,%d %dx%d)",
		      s_n_ok, s_n_saut[1], s_n_saut[2], s_n_saut[3], s_vp[0], s_vp[1], s_vp[2], s_vp[3] );
	if( saut )
	{
		++s_n_saut[saut];
		return;
	}
	if( !ao_pret())
		return;
	++s_n_ok;
	const DesktopConfig &cfg = desktop_config();
	const int hw = ( s_rt_w + 1 ) / 2, hh = ( s_rt_h + 1 ) / 2;

	// Back on the screen target BEFORE glPushAttrib (copier_profondeur does
	// it): GL_COLOR_BUFFER_BIT saves the bound framebuffer's draw buffer, and
	// the depth copy's is GL_NONE -- popping that onto the screen target
	// stopped all drawing to the screen.
	copier_profondeur();

	GLint prog = 0, act = 0, tex0 = 0, tex1 = 0, buf = 0;
	glGetIntegerv( GL_CURRENT_PROGRAM, &prog );
	glGetIntegerv( GL_ACTIVE_TEXTURE, &act );
	glGetIntegerv( GL_ARRAY_BUFFER_BINDING, &buf );
	glActiveTexture( GL_TEXTURE1 );
	glGetIntegerv( GL_TEXTURE_BINDING_2D, &tex1 );
	glActiveTexture( GL_TEXTURE0 );
	glGetIntegerv( GL_TEXTURE_BINDING_2D, &tex0 );
	glPushAttrib( GL_ENABLE_BIT | GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_VIEWPORT_BIT | GL_SCISSOR_BIT );
	glDisable( GL_DEPTH_TEST );
	glDepthMask( GL_FALSE );
	glDisable( GL_CULL_FACE );
	glDisable( GL_ALPHA_TEST );
	glDisable( GL_STENCIL_TEST );
	glDisable( GL_SCISSOR_TEST );
	glDisable( GL_BLEND );
	glColorMask( GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE );
	glBindBuffer( GL_ARRAY_BUFFER, 0 );

	// Occlusion, half size.
	dgl_glBindFramebuffer_real( GL_FRAMEBUFFER, s_ao_fbo );
	glViewport( 0, 0, hw, hh );
	glUseProgram( s_ao_prog );
	glUniform4f( s_ao_l_proj, s_proj[0], s_proj[1], s_proj[2], s_proj[3] );
	glUniform3f( s_ao_l_par, cfg.ssao_radius * 1.75f, cfg.ssao_strength, 6000.0f );
	glUniform2f( s_ao_l_tx, 1.0f / s_rt_w, 1.0f / s_rt_h );
	glBindTexture( GL_TEXTURE_2D, s_ao_dep_tex );
	ao_quad();

	// Blur and multiply onto the image.
	dgl_glBindFramebuffer_real( GL_FRAMEBUFFER, s_fbo );
	glViewport( 0, 0, s_rt_w, s_rt_h );
	// ssao=2 in the ini: show the occlusion itself (debug view).
	if( cfg.ssao != 2 )
	{
		glEnable( GL_BLEND );
		glBlendEquation( GL_FUNC_ADD );
		glBlendFunc( GL_ZERO, GL_SRC_COLOR );
	}
	glUseProgram( s_ao_mix );
	glUniform4f( s_mix_l_proj, s_proj[0], s_proj[1], s_proj[2], s_proj[3] );
	glUniform2f( s_mix_l_hx, 1.0f / hw, 1.0f / hh );
	glActiveTexture( GL_TEXTURE1 );
	glBindTexture( GL_TEXTURE_2D, s_ao_tex );
	glActiveTexture( GL_TEXTURE0 );
	ao_quad();

	glPopAttrib();
	glBindBuffer( GL_ARRAY_BUFFER, buf );
	glActiveTexture( GL_TEXTURE1 );
	glBindTexture( GL_TEXTURE_2D, tex1 );
	glActiveTexture( GL_TEXTURE0 );
	glBindTexture( GL_TEXTURE_2D, tex0 );
	glActiveTexture( act );
	glUseProgram( prog );
	appliquer_vp();
	appliquer_sc();
}

// ---------------------------------------------------------------------------
// Distance haze and bloom, on the 3D image before the 2D (called right after
// desktop_ssao). The haze takes the sky's colour: the average of the pixels
// with no geometry, smoothed over time and kept when no sky is in view.
// ---------------------------------------------------------------------------

#ifndef GL_RGBA16F
#define GL_RGBA16F 0x881A
#endif
static const int PP_NIV = 5;			// bloom levels: 1/2 ... 1/32
static GLuint s_pp_tex[PP_NIV], s_pp_fbo[PP_NIV];
static int    s_pp_w[PP_NIV], s_pp_h[PP_NIV];
static GLuint s_pp_ciel_tex = 0, s_pp_ciel_fbo = 0, s_pp_moy_tex[2] = { 0, 0 }, s_pp_moy_fbo[2] = { 0, 0 };
static int    s_pp_moy = 0;
static GLuint s_pp_p_ciel = 0, s_pp_p_moy = 0, s_pp_p_fog = 0, s_pp_p_pre = 0, s_pp_p_down = 0, s_pp_p_up = 0;
static int    s_pp_etat = 0;

static const char *s_pp_ciel_fs =
	"#version 120\n"
	"uniform sampler2D img;\n"
	"uniform sampler2D dep;\n"
	"varying vec2 t;\n"
	"void main() {\n"
	"	gl_FragColor = texture2D(dep, t).r >= 0.99999 ? vec4(texture2D(img, t).rgb, 1.0) : vec4(0.0);\n"
	"}\n";

static const char *s_pp_moy_fs =
	"#version 130\n"
	"uniform sampler2D ciel;\n"
	"uniform sampler2D prec;\n"
	"in vec2 t;\n"
	"void main() {\n"
	"	vec4 s = textureLod(ciel, vec2(0.5), 6.0);\n"
	"	vec4 p = texture(prec, vec2(0.5));\n"
	"	if (s.a < 0.02) { gl_FragColor = p; return; }\n"
	"	vec3 c = s.rgb / s.a;\n"
	"	gl_FragColor = vec4(p.a < 0.5 ? c : mix(p.rgb, c, 0.05), 1.0);\n"
	"}\n";

static const char *s_pp_fog_fs =
	AO_GLSL_COMMUN
	"uniform sampler2D moy;\n"
	"uniform vec2 par;\n"			// strength, half distance
	"void main() {\n"
	"	float d = texture2D(dep, t).r;\n"
	"	if (d >= 0.99999) discard;\n"
	"	vec4 m = texture2D(moy, vec2(0.5));\n"
	"	float f = par.x * (1.0 - exp2(-length(pos(t)) / par.y));\n"
	"	gl_FragColor = vec4(m.rgb, f * m.a);\n"
	"}\n";

static const char *s_pp_pre_fs =
	"#version 120\n"
	"uniform sampler2D src;\n"
	"uniform vec2 hx;\n"			// one source texel
	"uniform float seuil;\n"
	"varying vec2 t;\n"
	"void main() {\n"
	"	vec3 c = 0.25 * (texture2D(src, t + vec2(-hx.x, -hx.y)).rgb + texture2D(src, t + vec2(hx.x, -hx.y)).rgb\n"
	"	               + texture2D(src, t + vec2(-hx.x, hx.y)).rgb + texture2D(src, t + vec2(hx.x, hx.y)).rgb);\n"
	"	float l = dot(c, vec3(0.299, 0.587, 0.114));\n"
	"	gl_FragColor = vec4(c * smoothstep(seuil, seuil + 0.25, l), 1.0);\n"
	"}\n";

static const char *s_pp_down_fs =
	"#version 120\n"
	"uniform sampler2D src;\n"
	"uniform vec2 hx;\n"
	"varying vec2 t;\n"
	"void main() {\n"
	"	vec3 c = texture2D(src, t).rgb * 4.0\n"
	"	       + texture2D(src, t + vec2(-hx.x, -hx.y)).rgb + texture2D(src, t + vec2(hx.x, -hx.y)).rgb\n"
	"	       + texture2D(src, t + vec2(-hx.x, hx.y)).rgb + texture2D(src, t + vec2(hx.x, hx.y)).rgb;\n"
	"	gl_FragColor = vec4(c / 8.0, 1.0);\n"
	"}\n";

static const char *s_pp_up_fs =
	"#version 120\n"
	"uniform sampler2D src;\n"
	"uniform vec2 hx;\n"
	"uniform float k;\n"
	"varying vec2 t;\n"
	"void main() {\n"
	"	vec3 c = texture2D(src, t + vec2(-2.0 * hx.x, 0.0)).rgb + texture2D(src, t + vec2(2.0 * hx.x, 0.0)).rgb\n"
	"	       + texture2D(src, t + vec2(0.0, -2.0 * hx.y)).rgb + texture2D(src, t + vec2(0.0, 2.0 * hx.y)).rgb\n"
	"	       + 2.0 * (texture2D(src, t + vec2(-hx.x, hx.y)).rgb + texture2D(src, t + vec2(hx.x, hx.y)).rgb\n"
	"	              + texture2D(src, t + vec2(hx.x, -hx.y)).rgb + texture2D(src, t + vec2(-hx.x, -hx.y)).rgb);\n"
	"	gl_FragColor = vec4(c / 12.0 * k, 1.0);\n"
	"}\n";

static GLuint s_pp_p_dof = 0;
static const char *s_pp_dof_fs =
	AO_GLSL_COMMUN
	"uniform sampler2D flou;\n"
	"uniform vec2 hx;\n"			// one quarter-size texel
	"uniform float force;\n"
	"void main() {\n"
	// Focus: the nearest of 9 points around the middle of the screen, where
	// the camera keeps the skater.
	"	float f = 1e9;\n"
	"	for (int j = 0; j < 3; ++j)\n"
	"		for (int i = 0; i < 3; ++i)\n"
	"			f = min(f, lin(texture2D(dep, vec2(0.44 + 0.06 * float(i), 0.38 + 0.08 * float(j))).r));\n"
	"	f = clamp(f, 120.0, 3000.0);\n"
	"	float z = lin(texture2D(dep, t).r);\n"
	"	float c = force * smoothstep(f * 2.5, f * 8.0, z);\n"
	"	if (c < 0.004) discard;\n"
	"	vec3 b = texture2D(flou, t + vec2(-2.0 * hx.x, 0.0)).rgb + texture2D(flou, t + vec2(2.0 * hx.x, 0.0)).rgb\n"
	"	       + texture2D(flou, t + vec2(0.0, -2.0 * hx.y)).rgb + texture2D(flou, t + vec2(0.0, 2.0 * hx.y)).rgb\n"
	"	       + 2.0 * (texture2D(flou, t + vec2(-hx.x, hx.y)).rgb + texture2D(flou, t + vec2(hx.x, hx.y)).rgb\n"
	"	              + texture2D(flou, t + vec2(hx.x, -hx.y)).rgb + texture2D(flou, t + vec2(-hx.x, -hx.y)).rgb);\n"
	"	gl_FragColor = vec4(b / 12.0, c);\n"
	"}\n";

static GLuint pp_cible( GLuint *fbo, int w, int h, bool mips )
{
	GLuint tex = 0;
	glGenTextures( 1, &tex );
	glBindTexture( GL_TEXTURE_2D, tex );
	glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, mips ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR );
	glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR );
	glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE );
	glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE );
	glTexImage2D( GL_TEXTURE_2D, 0, GL_RGBA16F, w, h, 0, GL_RGBA, GL_FLOAT, NULL );
	if( mips )
		dgl_glGenerateMipmap( GL_TEXTURE_2D );
	dgl_glGenFramebuffers( 1, fbo );
	dgl_glBindFramebuffer_real( GL_FRAMEBUFFER, *fbo );
	dgl_glFramebufferTexture2D( GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0 );
	if( dgl_glCheckFramebufferStatus( GL_FRAMEBUFFER ) != GL_FRAMEBUFFER_COMPLETE )
		return 0;
	glClearColor( 0, 0, 0, 0 );
	glClear( GL_COLOR_BUFFER_BIT );
	return tex;
}

static void pp_echantillons( GLuint p, const char *a, int ua, const char *b, int ub )
{
	GLint avant = 0;
	glGetIntegerv( GL_CURRENT_PROGRAM, &avant );
	glUseProgram( p );
	if( a ) glUniform1i( glGetUniformLocation( p, a ), ua );
	if( b ) glUniform1i( glGetUniformLocation( p, b ), ub );
	glUseProgram( avant );
}

static bool pp_pret( void )
{
	if( s_pp_etat )
		return s_pp_etat > 0;
	s_pp_etat = -1;
	if( !dep_pret())
		return false;
	s_pp_p_ciel = ao_lier( s_ao_vs, s_pp_ciel_fs, "sky average" );
	s_pp_p_moy  = ao_lier( s_ao_vs, s_pp_moy_fs, "sky smoothing" );
	s_pp_p_fog  = ao_lier( s_ao_vs, s_pp_fog_fs, "haze" );
	s_pp_p_pre  = ao_lier( s_ao_vs, s_pp_pre_fs, "bloom bright pass" );
	s_pp_p_down = ao_lier( s_ao_vs, s_pp_down_fs, "bloom down" );
	s_pp_p_up   = ao_lier( s_ao_vs, s_pp_up_fs, "bloom up" );
	s_pp_p_dof  = ao_lier( s_ao_vs, s_pp_dof_fs, "depth of field" );
	if( !s_pp_p_ciel || !s_pp_p_moy || !s_pp_p_fog || !s_pp_p_pre || !s_pp_p_down || !s_pp_p_up || !s_pp_p_dof )
		return false;
	pp_echantillons( s_pp_p_dof, "dep", 0, "flou", 1 );
	pp_echantillons( s_pp_p_ciel, "img", 1, "dep", 0 );
	pp_echantillons( s_pp_p_moy, "ciel", 0, "prec", 1 );
	pp_echantillons( s_pp_p_fog, "dep", 0, "moy", 1 );
	pp_echantillons( s_pp_p_pre, "src", 0, NULL, 0 );
	pp_echantillons( s_pp_p_down, "src", 0, NULL, 0 );
	pp_echantillons( s_pp_p_up, "src", 0, NULL, 0 );

	GLint tex = 0;
	glGetIntegerv( GL_TEXTURE_BINDING_2D, &tex );
	bool ok = true;
	for( int i = 0; i < PP_NIV; ++i )
	{
		s_pp_w[i] = s_rt_w >> ( i + 1 ); if( s_pp_w[i] < 1 ) s_pp_w[i] = 1;
		s_pp_h[i] = s_rt_h >> ( i + 1 ); if( s_pp_h[i] < 1 ) s_pp_h[i] = 1;
		ok = ok && ( s_pp_tex[i] = pp_cible( &s_pp_fbo[i], s_pp_w[i], s_pp_h[i], false ));
	}
	ok = ok && ( s_pp_ciel_tex = pp_cible( &s_pp_ciel_fbo, 64, 64, true ));
	ok = ok && ( s_pp_moy_tex[0] = pp_cible( &s_pp_moy_fbo[0], 1, 1, false ));
	ok = ok && ( s_pp_moy_tex[1] = pp_cible( &s_pp_moy_fbo[1], 1, 1, false ));
	glBindTexture( GL_TEXTURE_2D, tex );
	dgl_glBindFramebuffer_real( GL_FRAMEBUFFER, s_bound_fb ? s_bound_fb : s_fbo );
	if( !ok )
	{
		DLOG( "!! bloom/haze targets incomplete, both off" );
		return false;
	}
	DLOG( "post effects on: bloom %d, haze %d, depth of field %d", desktop_config().bloom, desktop_config().fog,
	      desktop_config().dof );
	s_pp_etat = 1;
	return true;
}

static void pp_vers( GLuint fbo, int w, int h )
{
	dgl_glBindFramebuffer_real( GL_FRAMEBUFFER, fbo );
	glViewport( 0, 0, w, h );
}

// Ghosting (frame blending, like GTA III or Bully on the PS2): each frame
// shown is the new image with a little of the last one shown mixed back in.
static GLuint s_fant_tex[2] = { 0, 0 }, s_fant_fbo[2] = { 0, 0 }, s_fant_p = 0;
static int    s_fant_w = 0, s_fant_h = 0, s_fant_cur = 0, s_fant_etat = 0;
static bool   s_fant_vide = true;
static const char *s_fant_fs =
	"#version 120\n"
	"uniform sampler2D img;\n"
	"uniform sampler2D prec;\n"
	"uniform float a;\n"
	"varying vec2 t;\n"
	"void main() {\n"
	"	gl_FragColor = vec4(mix(texture2D(img, t).rgb, texture2D(prec, t).rgb, a), 1.0);\n"
	"}\n";

static void pp_resoudre( void )
{
	dgl_glBindFramebuffer_real( GL_READ_FRAMEBUFFER, s_fbo );
	dgl_glBindFramebuffer_real( GL_DRAW_FRAMEBUFFER, s_fbo_resolve );
	dgl_glBlitFramebuffer( 0, 0, s_rt_w, s_rt_h, 0, 0, s_rt_w, s_rt_h, GL_COLOR_BUFFER_BIT, GL_NEAREST );
	dgl_glBindFramebuffer_real( GL_FRAMEBUFFER, s_fbo );
}

extern "C" void desktop_post( void )
{
	const DesktopConfig &cfg = desktop_config();
	const bool brume = cfg.fog && cfg.fog_strength > 0.0f && cfg.fog_distance > 1.0f;
	const bool halo = cfg.bloom && cfg.bloom_strength > 0.0f;
	const bool flou = cfg.dof && cfg.dof_strength > 0.0f;
	if(( !brume && !halo && !flou ) || !s_window || !on_screen() || !s_proj_ok ||
	    s_vp[0] != 0 || s_vp[1] != 0 || s_vp[2] < VIRT_W || s_vp[3] < VIRT_H || !pp_pret())
		return;

	GLint prog = 0, act = 0, tex0 = 0, tex1 = 0, buf = 0;
	glGetIntegerv( GL_CURRENT_PROGRAM, &prog );
	glGetIntegerv( GL_ACTIVE_TEXTURE, &act );
	glGetIntegerv( GL_ARRAY_BUFFER_BINDING, &buf );
	glActiveTexture( GL_TEXTURE1 );
	glGetIntegerv( GL_TEXTURE_BINDING_2D, &tex1 );
	glActiveTexture( GL_TEXTURE0 );
	glGetIntegerv( GL_TEXTURE_BINDING_2D, &tex0 );
	glPushAttrib( GL_ENABLE_BIT | GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_VIEWPORT_BIT | GL_SCISSOR_BIT );
	glDisable( GL_DEPTH_TEST );
	glDepthMask( GL_FALSE );
	glDisable( GL_CULL_FACE );
	glDisable( GL_ALPHA_TEST );
	glDisable( GL_STENCIL_TEST );
	glDisable( GL_SCISSOR_TEST );
	glDisable( GL_BLEND );
	glColorMask( GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE );
	glBindBuffer( GL_ARRAY_BUFFER, 0 );
	glBlendEquation( GL_FUNC_ADD );

	if( brume )
	{
		copier_profondeur();
		pp_resoudre();
		// Sky colour of this image, averaged down to one texel.
		pp_vers( s_pp_ciel_fbo, 64, 64 );
		glUseProgram( s_pp_p_ciel );
		glActiveTexture( GL_TEXTURE1 );
		glBindTexture( GL_TEXTURE_2D, s_tex_resolve );
		glActiveTexture( GL_TEXTURE0 );
		glBindTexture( GL_TEXTURE_2D, s_ao_dep_tex );
		ao_quad();
		glBindTexture( GL_TEXTURE_2D, s_pp_ciel_tex );
		dgl_glGenerateMipmap( GL_TEXTURE_2D );
		// Smoothed over time.
		const int src = s_pp_moy, dst = 1 - s_pp_moy;
		pp_vers( s_pp_moy_fbo[dst], 1, 1 );
		glUseProgram( s_pp_p_moy );
		glActiveTexture( GL_TEXTURE1 );
		glBindTexture( GL_TEXTURE_2D, s_pp_moy_tex[src] );
		glActiveTexture( GL_TEXTURE0 );
		ao_quad();
		s_pp_moy = dst;
		// Haze over the geometry.
		pp_vers( s_fbo, s_rt_w, s_rt_h );
		glEnable( GL_BLEND );
		glBlendFunc( GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA );
		glUseProgram( s_pp_p_fog );
		glUniform4f( glGetUniformLocation( s_pp_p_fog, "proj" ), s_proj[0], s_proj[1], s_proj[2], s_proj[3] );
		glUniform2f( glGetUniformLocation( s_pp_p_fog, "par" ),
		             cfg.fog_strength > 1.0f ? 1.0f : cfg.fog_strength, cfg.fog_distance );
		glActiveTexture( GL_TEXTURE1 );
		glBindTexture( GL_TEXTURE_2D, s_pp_moy_tex[s_pp_moy] );
		glActiveTexture( GL_TEXTURE0 );
		glBindTexture( GL_TEXTURE_2D, s_ao_dep_tex );
		ao_quad();
		glDisable( GL_BLEND );
	}

	if( flou )
	{
		// Depth of field: the image at a quarter size, blended back where it
		// lies well behind what's in the middle of the screen (the skater).
		if( !brume )
			copier_profondeur();
		pp_resoudre();
		glUseProgram( s_pp_p_down );
		const GLint l_dhx = glGetUniformLocation( s_pp_p_down, "hx" );
		pp_vers( s_pp_fbo[0], s_pp_w[0], s_pp_h[0] );
		glUniform2f( l_dhx, 1.0f / s_rt_w, 1.0f / s_rt_h );
		glBindTexture( GL_TEXTURE_2D, s_tex_resolve );
		ao_quad();
		pp_vers( s_pp_fbo[1], s_pp_w[1], s_pp_h[1] );
		glUniform2f( l_dhx, 1.0f / s_pp_w[0], 1.0f / s_pp_h[0] );
		glBindTexture( GL_TEXTURE_2D, s_pp_tex[0] );
		ao_quad();
		pp_vers( s_fbo, s_rt_w, s_rt_h );
		glEnable( GL_BLEND );
		glBlendFunc( GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA );
		glUseProgram( s_pp_p_dof );
		glUniform4f( glGetUniformLocation( s_pp_p_dof, "proj" ), s_proj[0], s_proj[1], s_proj[2], s_proj[3] );
		glUniform2f( glGetUniformLocation( s_pp_p_dof, "hx" ), 1.0f / s_pp_w[1], 1.0f / s_pp_h[1] );
		glUniform1f( glGetUniformLocation( s_pp_p_dof, "force" ), cfg.dof_strength > 1.0f ? 1.0f : cfg.dof_strength );
		glActiveTexture( GL_TEXTURE1 );
		glBindTexture( GL_TEXTURE_2D, s_pp_tex[1] );
		glActiveTexture( GL_TEXTURE0 );
		glBindTexture( GL_TEXTURE_2D, s_ao_dep_tex );
		ao_quad();
		glDisable( GL_BLEND );
	}

	if( halo )
	{
		pp_resoudre();
		// Bright parts, half size, then down to 1/32.
		pp_vers( s_pp_fbo[0], s_pp_w[0], s_pp_h[0] );
		glUseProgram( s_pp_p_pre );
		glUniform2f( glGetUniformLocation( s_pp_p_pre, "hx" ), 1.0f / s_rt_w, 1.0f / s_rt_h );
		glUniform1f( glGetUniformLocation( s_pp_p_pre, "seuil" ), cfg.bloom_threshold );
		glBindTexture( GL_TEXTURE_2D, s_tex_resolve );
		ao_quad();
		glUseProgram( s_pp_p_down );
		const GLint l_dhx = glGetUniformLocation( s_pp_p_down, "hx" );
		for( int i = 1; i < PP_NIV; ++i )
		{
			pp_vers( s_pp_fbo[i], s_pp_w[i], s_pp_h[i] );
			glUniform2f( l_dhx, 1.0f / s_pp_w[i - 1], 1.0f / s_pp_h[i - 1] );
			glBindTexture( GL_TEXTURE_2D, s_pp_tex[i - 1] );
			ao_quad();
		}
		// Back up, each level added onto the one above, the last onto the image.
		glUseProgram( s_pp_p_up );
		const GLint l_uhx = glGetUniformLocation( s_pp_p_up, "hx" ), l_k = glGetUniformLocation( s_pp_p_up, "k" );
		glEnable( GL_BLEND );
		glBlendFunc( GL_ONE, GL_ONE );
		for( int i = PP_NIV - 1; i >= 0; --i )
		{
			if( i > 0 ) pp_vers( s_pp_fbo[i - 1], s_pp_w[i - 1], s_pp_h[i - 1] );
			else        pp_vers( s_fbo, s_rt_w, s_rt_h );
			glUniform2f( l_uhx, 1.0f / s_pp_w[i], 1.0f / s_pp_h[i] );
			glUniform1f( l_k, i > 0 ? 1.0f : ( cfg.bloom_strength > 1.0f ? 1.0f : cfg.bloom_strength ) / (float)PP_NIV );
			glBindTexture( GL_TEXTURE_2D, s_pp_tex[i] );
			ao_quad();
		}
		glDisable( GL_BLEND );
	}

	dgl_glBindFramebuffer_real( GL_FRAMEBUFFER, s_fbo );
	glPopAttrib();
	glBindBuffer( GL_ARRAY_BUFFER, buf );
	glActiveTexture( GL_TEXTURE1 );
	glBindTexture( GL_TEXTURE_2D, tex1 );
	glActiveTexture( GL_TEXTURE0 );
	glBindTexture( GL_TEXTURE_2D, tex0 );
	glActiveTexture( act );
	glUseProgram( prog );
	appliquer_vp();
	appliquer_sc();
}

// Returns the image to present: s_tex_resolve, or it blended with the last
// frame shown. Called with s_tex_resolve holding this frame.
static GLuint desktop_fantome( void )
{
	const float chaos = desktop_chaos_ghost();
	float a = chaos > desktop_config().ghosting ? chaos : desktop_config().ghosting;
	if( s_flou_script > a ) a = s_flou_script;
	if( a <= 0.0f || s_fant_etat < 0 )
		return s_tex_resolve;
	if( !s_fant_etat )
	{
		s_fant_etat = -1;
		s_fant_p = ao_lier( s_ao_vs, s_fant_fs, "ghosting" );
		if( !s_fant_p )
			return s_tex_resolve;
		pp_echantillons( s_fant_p, "img", 0, "prec", 1 );
		s_fant_etat = 1;
	}
	GLint prog = 0, tex0 = 0, tex1 = 0, buf = 0, vp[4];
	glGetIntegerv( GL_CURRENT_PROGRAM, &prog );
	glGetIntegerv( GL_ARRAY_BUFFER_BINDING, &buf );
	glGetIntegerv( GL_VIEWPORT, vp );
	glActiveTexture( GL_TEXTURE1 );
	glGetIntegerv( GL_TEXTURE_BINDING_2D, &tex1 );
	glActiveTexture( GL_TEXTURE0 );
	glGetIntegerv( GL_TEXTURE_BINDING_2D, &tex0 );
	if( s_fant_w != s_rt_w || s_fant_h != s_rt_h )
	{
		for( int i = 0; i < 2; ++i )
		{
			if( s_fant_tex[i] ) { glDeleteTextures( 1, &s_fant_tex[i] ); dgl_glDeleteFramebuffers( 1, &s_fant_fbo[i] ); }
			s_fant_tex[i] = pp_cible( &s_fant_fbo[i], s_rt_w, s_rt_h, false );
		}
		s_fant_w = s_rt_w;
		s_fant_h = s_rt_h;
		s_fant_vide = true;
		glBindTexture( GL_TEXTURE_2D, tex0 );
		if( !s_fant_tex[0] || !s_fant_tex[1] )
		{
			s_fant_etat = -1;
			dgl_glBindFramebuffer_real( GL_FRAMEBUFFER, 0 );
			return s_tex_resolve;
		}
	}
	glPushAttrib( GL_ENABLE_BIT );
	glDisable( GL_DEPTH_TEST );
	glDisable( GL_CULL_FACE );
	glDisable( GL_BLEND );
	glDisable( GL_ALPHA_TEST );
	glDisable( GL_STENCIL_TEST );
	glDisable( GL_SCISSOR_TEST );
	glBindBuffer( GL_ARRAY_BUFFER, 0 );
	const int dst = 1 - s_fant_cur;
	pp_vers( s_fant_fbo[dst], s_rt_w, s_rt_h );
	glUseProgram( s_fant_p );
	// Capped well short of 1 so trails always die out.
	glUniform1f( glGetUniformLocation( s_fant_p, "a" ), s_fant_vide ? 0.0f : a > 0.8f && chaos <= 0.0f && s_flou_script < a ? 0.8f : a );
	glActiveTexture( GL_TEXTURE1 );
	glBindTexture( GL_TEXTURE_2D, s_fant_tex[s_fant_cur] );
	glActiveTexture( GL_TEXTURE0 );
	glBindTexture( GL_TEXTURE_2D, s_tex_resolve );
	ao_quad();
	s_fant_cur = dst;
	s_fant_vide = false;
	glPopAttrib();
	glActiveTexture( GL_TEXTURE1 );
	glBindTexture( GL_TEXTURE_2D, tex1 );
	glActiveTexture( GL_TEXTURE0 );
	glBindTexture( GL_TEXTURE_2D, tex0 );
	glBindBuffer( GL_ARRAY_BUFFER, buf );
	glUseProgram( prog );
	glViewport( vp[0], vp[1], vp[2], vp[3] );
	return s_fant_tex[dst];
}

// -- Portrait capture (desktop_portraits.cpp) -----------------------------------
// Called after the SSAO pass, before bloom/haze and before any UI: the world
// as rendered, cropped to a square at the centre of the frame (the portrait
// camera aims the skater's head there), box-filtered to PORTRAIT_N. Colour
// is RGB, depth is the raw [0,1] depth (minimum over each box, so thin hair
// and ears keep their silhouette).
static bool s_portrait_want = false, s_portrait_ready = false;
static int  s_portrait_w = 0, s_portrait_h = 0;
static std::vector<unsigned char> s_portrait_rgb;
static std::vector<float> s_portrait_dep;

extern "C" void desktop_portrait_request( int w, int h )
{
	s_portrait_w = w;
	s_portrait_h = h;
	s_portrait_want = true;
	s_portrait_ready = false;
}

extern "C" int desktop_portrait_result( unsigned char *rgb, float *dep )
{
	if( !s_portrait_ready )
		return 0;
	s_portrait_ready = false;
	const size_t np = (size_t)s_portrait_w * s_portrait_h;
	memcpy( rgb, &s_portrait_rgb[0], np * 3 );
	memcpy( dep, &s_portrait_dep[0], np * sizeof( float ));
	return 1;
}

extern "C" void desktop_portrait_grab( void )
{
	if( !s_portrait_want || !s_window || !on_screen())
		return;
	if( !dep_pret())
	{
		s_portrait_want = false;
		return;
	}
	s_portrait_want = false;
	// The crop: full height, width by the asked aspect, centred.
	const int ow = s_portrait_w, oh = s_portrait_h;
	int ch = s_rt_h, cw = s_rt_h * ow / oh;
	if( cw > s_rt_w ) { cw = s_rt_w; ch = s_rt_w * oh / ow; }
	const int x0 = ( s_rt_w - cw ) / 2, y0 = ( s_rt_h - ch ) / 2;

	copier_profondeur();
	std::vector<unsigned char> col( (size_t)cw * ch * 4 );
	std::vector<float> dep( (size_t)cw * ch );
	dgl_glBindFramebuffer_real( GL_READ_FRAMEBUFFER, s_fbo );
	dgl_glBindFramebuffer_real( GL_DRAW_FRAMEBUFFER, s_fbo_resolve );
	dgl_glBlitFramebuffer( 0, 0, s_rt_w, s_rt_h, 0, 0, s_rt_w, s_rt_h, GL_COLOR_BUFFER_BIT, GL_NEAREST );
	glPixelStorei( GL_PACK_ALIGNMENT, 1 );
	dgl_glBindFramebuffer_real( GL_READ_FRAMEBUFFER, s_fbo_resolve );
	glReadPixels( x0, y0, cw, ch, GL_RGBA, GL_UNSIGNED_BYTE, &col[0] );
	dgl_glBindFramebuffer_real( GL_READ_FRAMEBUFFER, s_ao_dep_fbo );
	glReadPixels( x0, y0, cw, ch, GL_DEPTH_COMPONENT, GL_FLOAT, &dep[0] );
	glPixelStorei( GL_PACK_ALIGNMENT, 4 );
	dgl_glBindFramebuffer_real( GL_FRAMEBUFFER, s_fbo );

	s_portrait_rgb.assign( (size_t)ow * oh * 3, 0 );
	s_portrait_dep.assign( (size_t)ow * oh, 1.0f );
	for( int y = 0; y < oh; ++y )
	{
		// GL rows run bottom up; the portrait is stored top down.
		const int sy0 = ( oh - 1 - y ) * ch / oh, sy1 = ( oh - y ) * ch / oh;
		for( int x = 0; x < ow; ++x )
		{
			const int sx0 = x * cw / ow, sx1 = ( x + 1 ) * cw / ow;
			unsigned r = 0, g = 0, b = 0, k = 0;
			float dmin = 1.0f;
			for( int sy = sy0; sy < sy1; ++sy )
				for( int sx = sx0; sx < sx1; ++sx )
				{
					const size_t i = (size_t)sy * cw + sx;
					r += col[i * 4]; g += col[i * 4 + 1]; b += col[i * 4 + 2]; ++k;
					if( dep[i] < dmin ) dmin = dep[i];
				}
			if( !k ) k = 1;
			unsigned char *o = &s_portrait_rgb[( (size_t)y * ow + x ) * 3];
			o[0] = (unsigned char)( r / k ); o[1] = (unsigned char)( g / k ); o[2] = (unsigned char)( b / k );
			s_portrait_dep[(size_t)y * ow + x] = dmin;
		}
	}
	s_portrait_ready = true;
}

// Portrait files: portraits\<key>.raw ("TPR1", width, height, RGBA rows)
// next to the exe, plus <key>.png to look at.
static std::string portrait_chemin( unsigned int key, const char *ext )
{
	char *base = SDL_GetBasePath();
	std::string dossier = std::string( base ? base : "" ) + "portraits";
	SDL_free( base );
#ifdef _WIN32
	CreateDirectoryA( dossier.c_str(), NULL );
#else
	mkdir( dossier.c_str(), 0755 );
#endif
	char nom[32];
	snprintf( nom, sizeof( nom ), "/%08x.%s", key, ext );
	return dossier + nom;
}

extern "C" int desktop_portrait_save( unsigned int key, const unsigned char *rgba, int w, int h )
{
	FILE *f = fopen( portrait_chemin( key, "raw" ).c_str(), "wb" );
	if( !f ) return 0;
	const int en_tete[3] = { 0x31525054, w, h };
	bool ok = fwrite( en_tete, sizeof( en_tete ), 1, f ) == 1
	       && fwrite( rgba, (size_t)w * h * 4, 1, f ) == 1;
	ok = ( fclose( f ) == 0 ) && ok;
	stbi_flip_vertically_on_write( 0 );
	stbi_write_png( portrait_chemin( key, "png" ).c_str(), w, h, 4, rgba, w * 4 );
	return ok ? 1 : 0;
}

extern "C" int desktop_portrait_load( unsigned int key, unsigned char *rgba, int w, int h )
{
	FILE *f = fopen( portrait_chemin( key, "raw" ).c_str(), "rb" );
	if( !f ) return 0;
	int en_tete[3] = { 0, 0, 0 };
	const bool ok = fread( en_tete, sizeof( en_tete ), 1, f ) == 1
	             && en_tete[0] == 0x31525054 && en_tete[1] == w && en_tete[2] == h
	             && fread( rgba, (size_t)w * h * 4, 1, f ) == 1;
	fclose( f );
	return ok ? 1 : 0;
}
