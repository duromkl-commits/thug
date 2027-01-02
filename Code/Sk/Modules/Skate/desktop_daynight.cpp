/*****************************************************************************
**  THUG desktop -- live day/night cycle (story mode)                       **
**  Code/Sk/Modules/Skate/desktop_daynight.cpp                              **
**                                                                          **
**  Marcus 2026-11-13 / 2026-11-28: a day/night cycle with gradual colour   **
**  and lighting easing, a clock that tracks time and days, Dead Rising's   **
**  length (one in-game hour every 5 real minutes). Regular story only, not **
**  Demented. Missions and cutscenes no longer switch the time of day: only **
**  the clock does.                                                         **
**                                                                          **
**  Built on the game's own time of day (scripts/game/timeofday.qb): its    **
**  presets (set_tod_morning, set_tod_day, ...) are run and read back, the  **
**  two either side of the clock blended (scene colour, sky, fog, skater    **
**  lights), and the nearer one sets the rest (night lights, headlights,    **
**  day/night sound boxes, DefaultOn/NightOn objects) when it changes.      **
**  script_change_tod's own calls (chapters, goals, cutscenes) are turned   **
**  into the clock's time (DesktopDayNightOverride). Special looks          **
**  (night vision, KISS, Slam City Jam) are left alone.                     **
**                                                                          **
**  The clock: in-game seconds since day 1, 00:00, kept in the story's save **
**  (GoalManager_Params desktop_clock, goalmanager.cpp). A new story starts **
**  on day 1 at 10:00.                                                      **
*****************************************************************************/

#ifdef THUG_DESKTOP

#include <core/defines.h>
#include <stdio.h>
#include <math.h>

#include <gel/scripting/script.h>
#include <gel/scripting/struct.h>
#include <gel/scripting/component.h>
#include <gel/scripting/checksum.h>
#include <gel/scripting/symboltable.h>
#include <gel/scripting/symboltype.h>
#include <sk/modules/skate/skate.h>
#include <sk/modules/skate/gamemode.h>
#include <sk/modules/frontend/frontend.h>
#include <sys/timer.h>
#include "vita_log.h"

extern "C" int desktop_daynight( void );			// desktop_runtime.cpp: ini daynight
extern "C" float desktop_daynight_day_minutes( void );	// desktop_runtime.cpp: ini daynight_day_minutes
bool desktop_demented_on( void );				// desktop_demented.cpp
bool desktop_th4_active( void );				// desktop_th4_glue.cpp

namespace
{
const double JOUR = 86400.0;
const double DEBUT = 10.0 * 3600.0;	// a new story: day 1, 10:00

double s_sec = DEBUT;		// in-game seconds since day 1, 00:00
uint32 s_niv = 0;		// level the look was last put on
float  s_niv_t = 0.0f;		// real seconds in that level
float  s_tick = 0.0f;
int    s_phase = -1;		// phase whose lights/objects are on (-1 = none yet in this level)
bool   s_force = false;		// re-blend next frame (the game just set a time of day)
bool   s_actif = false;		// the clock runs (regular story)
bool   s_couleur = true;		// scene colour due again (a level came in)

enum { NUIT, MATIN, JOURNEE, SOIR, NB_PHASES };

// Hour -> phase; the look is blended between neighbours.
struct Cle { float h; int ph; };
const Cle s_cles[] = { { 0.0f, NUIT }, { 5.0f, NUIT }, { 7.0f, MATIN }, { 9.5f, JOURNEE },
	{ 17.0f, JOURNEE }, { 19.0f, SOIR }, { 21.0f, NUIT }, { 24.0f, NUIT } };
const int NB_CLES = sizeof( s_cles ) / sizeof( s_cles[0] );

// Outdoor THUG levels with a cycle, and which presets they use.
// NJ has its own morning/evening/night; Moscow its own day/night (no snow:
// the port draws no weather). Slam City Jam, Hotter than Hell, the skate
// shop, parks and the converted levels keep their own lighting.
const char *s_presets[3][NB_PHASES] = {
	{ "set_tod_night", "set_tod_morning", "set_tod_day", "set_tod_evening" },
	{ "set_tod_nj_night", "set_tod_nj_morning", "set_tod_day", "set_tod_nj_evening" },
	{ "set_tod_ru_night", "set_tod_morning", "set_tod_ru_day", "set_tod_evening" } };

inline uint32 crc( const char *s ) { return Script::GenerateCRC( s ); }

int famille( uint32 niv )
{
	if( niv == crc( "load_nj" )) return 1;
	if( niv == crc( "load_ru" )) return 2;
	static const char *gen[] = { "load_ny", "load_fl", "load_sd", "load_hi", "load_vc" };
	for( unsigned i = 0; i < sizeof( gen ) / sizeof( gen[0] ); ++i ) if( niv == crc( gen[i] )) return 0;
	return -1;
}

bool histoire( Mdl::Skate &mdl )
{
	if( !desktop_daynight() || desktop_demented_on() || desktop_th4_active()) return false;
	Game::CGameMode *mode = mdl.GetGameMode();
	return mode && !mode->IsFrontEnd() && mode->IsTrue( CRCD( 0x1ded1ea4, "is_career" ));
}

// The two presets either side of the clock and how far between them (0-1).
void cles( int &a, int &b, float &p )
{
	const float h = (float)fmod( s_sec, JOUR ) / 3600.0f;
	int k = 0;
	while( k + 2 < NB_CLES && h >= s_cles[k + 1].h ) ++k;
	a = s_cles[k].ph; b = s_cles[k + 1].ph;
	const float d = s_cles[k + 1].h - s_cles[k].h;
	p = d > 0.0f ? ( h - s_cles[k].h ) / d : 0.0f;
	if( p < 0.0f ) p = 0.0f; else if( p > 1.0f ) p = 1.0f;
	// smoothstep: the change eases in and out
	p = p * p * ( 3.0f - 2.0f * p );
}

int phase_proche( void )
{
	int a, b; float p;
	cles( a, b, p );
	return p < 0.5f ? a : b;
}

// What a preset leaves in the time-of-day globals.
struct Etat { float v[11]; Script::CStruct lum; };
const char *s_glob[11] = { "lev_red", "lev_green", "lev_blue", "sky_red", "sky_green", "sky_blue",
	"fog_red", "fog_green", "fog_blue", "fog_alpha", "fog_dist" };

void lire( const char *preset, Etat &e )
{
	Script::RunScript( "set_tod_day" );	// from the same start each time (morning keeps the sky it finds)
	Script::RunScript( preset );
	for( int i = 0; i < 11; ++i ) e.v[i] = Script::GetFloat( crc( s_glob[i] ));
	if( !Script::GetInteger( crc( "Fog_on" ))) e.v[9] = 0.0f;
	e.lum.Clear();
	Script::CStruct *s = Script::GetStructure( crc( "tod_skaterlights" ));
	if( !s ) s = Script::GetStructure( Script::GetChecksum( crc( "tod_skaterlights" )));
	if( s ) e.lum.AppendStructure( s );
}

// Skater lights: every number in a mixed with b's (headings come from the level)
void melanger( Script::CStruct &a, Script::CStruct &b, float p, Script::CStruct &o )
{
	static const uint32 garde[] = { crc( "heading_0" ), crc( "heading_1" ), crc( "pitch_0" ), crc( "pitch_1" ) };
	for( Script::CComponent *c = a.GetNextComponent( NULL ); c; c = a.GetNextComponent( c ))
	{
		bool saute = !c->mNameChecksum;
		for( int i = 0; i < 4 && !saute; ++i ) if( c->mNameChecksum == garde[i] ) saute = true;
		if( saute ) continue;
		float va, vb;
		if( c->mType == ESYMBOLTYPE_INTEGER ) va = (float)c->mIntegerValue;
		else if( c->mType == ESYMBOLTYPE_FLOAT ) va = c->mFloatValue;
		else continue;
		vb = va;
		int ib; float fb;
		if( b.GetFloat( c->mNameChecksum, &fb, Script::NO_ASSERT )) vb = fb;
		else if( b.GetInteger( c->mNameChecksum, &ib, Script::NO_ASSERT )) vb = (float)ib;
		const float v = va + ( vb - va ) * p;
		if( c->mType == ESYMBOLTYPE_INTEGER ) o.AddInteger( c->mNameChecksum, (int)floorf( v + 0.5f ));
		else o.AddFloat( c->mNameChecksum, v );
	}
}
} // namespace

// GoalManager_Params (the story's save): the clock
double desktop_clock_get( void ) { return s_sec; }
void desktop_clock_set( double sec )
{
	s_sec = sec >= 0.0 ? sec : DEBUT; s_phase = -1; s_niv = 0;
	VLOG( "DSK", "day/night: clock set to day %d %02d:%02d%s", (int)( s_sec / JOUR ) + 1, (int)fmod( s_sec / 3600.0, 24.0 ), (int)fmod( s_sec / 60.0, 60.0 ), sec >= 0.0 ? "" : " (new story or older save)" );
}
void desktop_clock_reset( void ) { desktop_clock_set( DEBUT ); }

namespace Mdl
{
// Each frame, from DesktopGlueUpdate.
void DesktopDayNightUpdate( Skate &mdl )
{
	s_actif = histoire( mdl );
	if( !s_actif ) { s_niv = 0; s_phase = -1; return; }
	float dt = Tmr::FrameLength();
	if( dt > 0.1f ) dt = 0.1f;	// a load or hitch
	const bool pause = Mdl::FrontEnd::Instance()->GamePaused();
	if( !pause )
	{
		const double avant = s_sec;
		s_sec += (double)dt * JOUR / ( (double)desktop_daynight_day_minutes() * 60.0 );
		if( (int)( avant / 3600.0 ) != (int)( s_sec / 3600.0 ))	// thug.log: one line per in-game hour
			VLOG( "DSK", "day/night: day %d %02d:00", (int)( s_sec / JOUR ) + 1, (int)fmod( s_sec / 3600.0, 24.0 ));
	}

	const uint32 niv = mdl.m_cur_level;
	if( famille( niv ) < 0 || !mdl.GetLocalSkater()) { s_niv = 0; s_phase = -1; s_couleur = true; return; }
	if( niv != s_niv ) { s_niv = niv; s_niv_t = 0.0f; s_phase = -1; s_tick = 0.0f; s_couleur = true; }
	s_niv_t += dt;
	if( s_niv_t < 1.0f || pause ) return;	// the level's own setup first
	const int ph = phase_proche();
	if( ph != s_phase )
	{
		// lights, headlights, sound boxes and the phase's objects
		VLOG( "DSK", "day/night: day %d %02d:%02d, phase %d", (int)( s_sec / JOUR ) + 1,
			(int)fmod( s_sec / 3600.0, 24.0 ), (int)fmod( s_sec / 60.0, 60.0 ), ph );
		s_phase = ph;
		s_tick = 0.0f;
		s_force = false;
		Script::SpawnScript( "desktop_daynight_full" );
		return;
	}
	s_tick += dt;
	if( s_tick >= 1.0f || s_force )
	{
		s_tick = 0.0f;
		s_force = false;
		Script::SpawnScript( "desktop_daynight_tick" );
	}
}
} // namespace Mdl

namespace CFuncs
{

// @script | DesktopDayNightOverride | desktop: first thing in script_change_tod.
// In a regular story with the cycle on, a mission's or cutscene's time of day
// becomes the clock's (desktop_tod_now).
bool ScriptDesktopDayNightOverride( Script::CStruct *pParams, Script::CScript *pScript )
{
	Mdl::Skate *mdl = Mdl::Skate::Instance();
	if( !mdl || !histoire( *mdl ) || famille( mdl->m_cur_level ) < 0 || !pScript || !pScript->GetParams()) return true;
	Script::CStruct *p = pScript->GetParams();
	uint32 a = 0;
	if( !p->GetChecksum( crc( "tod_action" ), &a, Script::NO_ASSERT )) return true;
	static const char *orig[] = { "set_tod_startup", "set_tod_day", "set_tod_morning", "set_tod_evening", "set_tod_night",
		"set_tod_nj_fog", "set_tod_nj_morning", "set_tod_nj_evening", "set_tod_nj_night", "set_tod_vc_evening",
		"set_tod_ru_day", "set_tod_ru_day_snow", "set_tod_ru_night", "set_tod_ru_night_snow", "set_tod_newrain", "set_tod_snow" };
	bool trouve = false;
	for( unsigned i = 0; i < sizeof( orig ) / sizeof( orig[0] ); ++i ) if( crc( orig[i] ) == a ) { trouve = true; break; }
	if( !trouve ) return true;	// night vision, KISS, Slam City Jam
	p->AddChecksum( "tod_action", crc( "desktop_tod_now" ));
	p->AddChecksum( "tod_action2", crc( "set_tod_rainoff" ));
	s_force = true;
	return true;
}

// @script | DesktopDayNightValues | desktop: the clock's look, blended from
// the presets either side; leaves the nearer preset's flags in the globals.
// Returns lev/sky/fog values, fog_on, setcolorz, skycolor and desktop_l
// (skater lights, without headings).
bool ScriptDesktopDayNightValues( Script::CStruct *pParams, Script::CScript *pScript )
{
	Mdl::Skate *mdl = Mdl::Skate::Instance();
	if( !mdl || !pScript || !pScript->GetParams()) return false;
	int f = famille( mdl->m_cur_level );
	if( f < 0 ) f = 0;
	int a, b; float p;
	cles( a, b, p );
	static Etat ea, eb;
	lire( s_presets[f][a], ea );
	lire( s_presets[f][b], eb );
	// the nearer one's flags (night/evening lights, headlights, current_tod)
	Script::RunScript( "set_tod_day" );
	Script::RunScript( s_presets[f][p < 0.5f ? a : b] );
	Script::RunScript( "set_tod_rainoff" );
	Script::CStruct *o = pScript->GetParams();
	float v[11];
	for( int i = 0; i < 11; ++i )
	{
		v[i] = ea.v[i] + ( eb.v[i] - ea.v[i] ) * p;
		if( i == 10 ) o->AddFloat( crc( s_glob[i] ), v[i] );
		else o->AddInteger( crc( s_glob[i] ), (int)floorf( v[i] + 0.5f ));
	}
	const int fog_on = v[9] >= 0.5f ? 1 : 0;
	o->AddInteger( "fog_on", fog_on );
	int c[6];
	for( int i = 0; i < 6; ++i ) { c[i] = (int)floorf( v[i] + 0.5f ); if( c[i] < 0 ) c[i] = 0; if( c[i] > 255 ) c[i] = 255; }
	const int scene = c[0] + c[1] * 256 + c[2] * 65536, ciel = c[3] + c[4] * 256 + c[5] * 65536;
	o->AddInteger( "setcolorz", scene );
	o->AddInteger( "skycolor", ciel );
	// SetSceneColor walks every sector and resets colours goals put on
	// objects: only when the colour moved (it holds all day and all night)
	static int s_scene = -1, s_ciel = -1;
	static uint32 s_niv_couleur = 0;
	int neuve = 0;
	if( scene != s_scene || ciel != s_ciel || mdl->m_cur_level != s_niv_couleur || s_couleur )
	{
		s_scene = scene; s_ciel = ciel; s_niv_couleur = mdl->m_cur_level; s_couleur = false;
		neuve = 1;
	}
	o->AddInteger( "desktop_couleur", neuve );
	Script::CStruct l;
	melanger( ea.lum, eb.lum, p, l );
	o->AddStructure( "desktop_l", &l );
	return true;
}

// @script | DesktopDayNightClock | desktop: pause menu clock; false outside a regular story
bool ScriptDesktopDayNightClock( Script::CStruct *pParams, Script::CScript *pScript )
{
	if( !s_actif || !pScript || !pScript->GetParams()) return false;
	const int jour = (int)( s_sec / JOUR ) + 1;
	const int m = (int)fmod( s_sec / 60.0, 1440.0 );
	int h = m / 60;
	const bool pm = h >= 12;
	h %= 12; if( !h ) h = 12;
	char t[32], d[32];
	snprintf( d, sizeof( d ), "DAY %d", jour );
	snprintf( t, sizeof( t ), "%d:%02d %s", h, m % 60, pm ? "PM" : "AM" );
	pScript->GetParams()->AddString( "day_text", d );
	pScript->GetParams()->AddString( "time_text", t );
	return true;
}

} // namespace CFuncs

#endif // THUG_DESKTOP
