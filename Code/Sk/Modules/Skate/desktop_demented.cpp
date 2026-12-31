/*****************************************************************************
**  THUG desktop -- Demented difficulty                                     **
**  Code/Sk/Modules/Skate/desktop_demented.cpp                              **
**                                                                          **
**  A story run with a random dealt skater: no saving, starter tricks      **
**  locked, missing goal tricks slotted in for you, and modifiers picked   **
**  on its menu (Perma Bail, Zero, Lives). A small run clock bottom right;  **
**  a run summary when it ends. Nothing here is saved: the run lives in     **
**  memory and ends at the main menu.                                       **
*****************************************************************************/

#ifdef THUG_DESKTOP

#include <core/defines.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <time.h>
#include <math.h>
#include <vector>
#include <string>

#include <gel/scripting/script.h>
#include <gel/scripting/struct.h>
#include <gel/scripting/component.h>
#include <gel/scripting/array.h>
#include <gel/scripting/checksum.h>
#include <gel/scripting/symboltable.h>
#include <gel/scripting/symboltype.h>
#include <gel/components/trickcomponent.h>
#include <gfx/2D/ScreenElemMan.h>
#include <gfx/2D/ScreenElement2.h>
#include <gfx/2D/TextElement.h>
#include <sk/modules/skate/skate.h>
#include <sk/objects/moviecam.h>
#include <sk/modules/skate/gamemode.h>
#include <sk/modules/skate/goalmanager.h>
#include <sk/modules/frontend/frontend.h>
#include <sk/objects/skater.h>
#include <sk/objects/skatercareer.h>
#include <sk/objects/skaterprofile.h>
#include <sk/objects/playerprofilemanager.h>
#include <sk/objects/skatertricks.h>
#include <sys/timer.h>
#include <gel/object/compositeobjectmanager.h>
#include <sk/objects/restart.h>
#include <sk/components/skaterstatecomponent.h>
#include <sk/components/skatercorephysicscomponent.h>
#include <sk/components/skaterflipandrotatecomponent.h>
#include <gel/components/modelcomponent.h>
#include <gel/components/pedlogiccomponent.h>
#include <gfx/nxmodel.h>
#include "vita_log.h"

bool DesktopThugZero( void );

static void chaos_tout_finir( void );	// Chaos, below

namespace
{
static uint32 crc( const char *t ) { return Script::GenerateCRC( t ); }

// Our own generator: the C library's rand() gets reseeded by other code
// (two runs in a row were dealt the same skater). Seeded once from the
// wall clock and the high-res timer, then never touched by anyone else.
//
// Seeds (Marcus): a run's rolls come from streams seeded by its code, so
// the same code deals the same skater, modifiers (Surprise), randomizer
// seeds and Chaos picks. s_hx points at the stream in use.
static uint64 s_x_libre = 0, s_x_run = 1, s_x_deal = 1, s_x_chaos = 1;
static uint64 *s_hx = &s_x_libre;
struct Flux
{
	uint64 *avant;
	Flux( uint64 *p ) : avant( s_hx ) { s_hx = p; }
	~Flux() { s_hx = avant; }
};
static uint32 hasard( uint32 n )
{
	uint64 &x = *s_hx;
	if( !x )
	{
		x = (uint64)time( NULL ) * 0x9E3779B97F4A7C15ull ^ (uint64)Tmr::GetTime() * 0xBF58476D1CE4E5B9ull ^ 0xD1B54A32D192ED03ull;
		if( !x ) x = 1;
	}
	x ^= x << 13; x ^= x >> 7; x ^= x << 17;
	return n ? (uint32)( ( x >> 16 ) % n ) : 0;
}

enum { MOD_PERMA, MOD_ZERO, MOD_LIVES, MOD_TIME, MOD_FRAGILE, MOD_OBSCURE, MOD_MIRROR, MOD_CHAOS, MOD_SURPRISE,
       MOD_R_MONDE, MOD_R_COULEURS, MOD_R_VOIX, MOD_R_SONS, MOD_R_MOTS, MOD_R_NOMS, MOD_R_DONNEURS, MOD_R_ANIMS, NB_MODS };	// R_NOMS (now part of Word Salad) and R_ANIMS (removed) stay off
static const char *s_mod_noms[NB_MODS] = { "Perma Bail", "Zero", "Lives", "Countdown", "Fragile", "Obscure", "Mirror", "Chaos", "Surprise",
                                           "Random World", "Random Colours", "Random Voices", "Sound Salad", "Word Salad", "Random Names", "Random Models", "Random Animations" };
// Randomizers page (Marcus 2026-11-14, second take): two options, one or
// the other, off by default. Random World = every randomizer (time of day,
// colours, models, voices, Sound Salad, Word Salad); Chaos = all of that
// plus the Chaos events. Obscure is always on, not a toggle
static bool s_arme[NB_MODS] = { false, false, true, false, false, true, false, false, false, false, false, false, false, false, false, false, false };

// Randomizers (Marcus's GTA SA randomizer list): one seed per chapter, so a
// thing keeps its random replacement until the next chapter.
static uint32 s_rando_graine = 1;
static uint32 s_modeles_graine = 1;	// Random Models: one roll for the whole run
static uint32 s_niv_log = 0;	// level of the last goal dump (reset each run)
static uint32 melanger( uint32 x )
{
	x ^= x >> 16; x *= 0x7feb352dU; x ^= x >> 15; x *= 0x846ca68bU; x ^= x >> 16;
	return x;
}

// Auto, Mirror and Chaos state (reset with each run)
static float s_reve_t = 0.0f;		// Chaos: time for its slow waves
static float s_flip_t = 0.0f, s_flip_suivant = 90.0f;
static bool  s_flip = false;		// Chaos: the world is mirrored right now
static bool  s_inverse = false;		// Chaos: steering reversed (world as it is)
static bool  s_menu = false;		// a menu or dialog is up (Mirror leaves the pad alone)
static bool  s_menu_seul = false;	// a menu (pause, View Tricks...), not a dialog box
static bool  s_en_pause = false;	// the game's pause menu

// Chaos: names that get swapped for each other, the same way all run
static const char *s_noms_chaos[] = { "Eric", "Mindy", "Kyle", "Paulie", "Chad", "Tony", "Bob", "Andrew",
	"Bam", "Rodney", "Paul", "Arto", "Mike", "Jamie", "Rune", "Steve", "Mark", "Geoff", "Kareem", "Stevie",
	"Bucky", "Elissa", "Peralta", "Muska", "Eddie", "Iggy", "Stacey", "Ryan", "Daewon", "Ali", "Johnny", "Gene", "Rob", "Ace", "Peter",
	// the added skaters (skater_roster.py) and the team / contest names
	"Skeezo", "Ralphie", "Bender", "Jordan", "Stacy", "Todd", "Jim", "Andre", "Smiley", "Dan", "Cooper", "Clyde",
	"Christina", "Nate", "Diego", "Tom", "Charlie", "Udo", "Smitty", "Natlie", "Perry", "Twiggy", "Denny", "Kozar",
	"Hough", "Furlow", "Scotty", "Sean", "Barak", "Shane", "Ricky", "Robby", "Alf", "Ian", "Michael", "Kevin",
	"Christian", "Natas" };
static const int NB_NOMS_CHAOS = (int)( sizeof( s_noms_chaos ) / sizeof( s_noms_chaos[0] ));
typedef char verif_noms_chaos[ NB_NOMS_CHAOS <= 128 ? 1 : -1 ];
static int s_perm_noms[128];
static uint32 s_graine_chaos = 1;

// Time Extend: seconds on the clock at the start, per goal, per chapter, after a lost life.
// Guesses, to tune once it has been played.
static const float TE_DEPART = 120.0f, TE_CHAPITRE = 120.0f, TE_RECHARGE = 60.0f;
static const float TE_GOAL_MIN = 45.0f, TE_GOAL_MAX = 120.0f, TE_GOAL_SANS = 60.0f;	// the menu's choices

struct Run
{
	bool	actif;
	bool	mods[NB_MODS];
	uint32	skater;			// dealt profile name
	char	nom[64];		// its display name
	int		vies;
	int		chapitre_max;
	float	t;				// skating time, pauses left out
	float	reste;			// Time Extend: seconds left on the clock
	bool	horloge;		// Time Extend: running (from the first goal started on)
	float	gagne_temps;	// Time Extend: seconds earned
	int		bails, gagnes, perdus;
	bool	fini;			// summary shown, waiting to go back to the menu
	bool	dialogue;		// the "You've been dealt" box was shown
	bool	cad_pose;		// CAD_UNLOCKED set just for the first Edit Skater menu
	bool	hud;
	int		stats_custom[10];	// the created skater's own, put back after
	bool	stats_gardees;
	// starter tricks: (key combo, trick) pairs and (special slot, trick)
	std::vector<uint32> depart_cles, depart_tricks;
	char	code[24];		// the run's seed code (View Stats)
	bool	daily;			// a Daily Run
	uint64	graine;			// from the code
	bool	nouveau;		// a life was lost: a new skater is dealt once it's safe
	int		primes;			// Chaos bounties beaten (they scale up)
	uint32	pro[5];			// chapter 26: the pro challenges dealt, in order
	int		pro_n;
	float	pro_retry;		// chapter 26: a dealt challenge was failed, back to it after this
};
static Run s_run;

// Seeds: the code picked in the Demented menu (empty = a random one), or a Daily Run
static char s_code_choisi[24] = "";
static bool s_daily_arme = false;
static uint64 graine_de( const char *c )
{
	uint64 h = 0xcbf29ce484222325ull;
	for( ; *c; ++c ) { h ^= (unsigned char)*c; h *= 0x100000001b3ull; }
	return h ? h : 1;
}
static uint64 sous_graine( uint64 g, uint64 k )
{
	uint64 z = g + k * 0x9E3779B97F4A7C15ull;
	z = ( z ^ ( z >> 30 )) * 0xBF58476D1CE4E5B9ull;
	z = ( z ^ ( z >> 27 )) * 0x94D049BB133111EBull;
	z ^= z >> 31;
	return z ? z : 1;
}

static const char *s_stats[10] = { "air", "run", "ollie", "speed", "spin", "switch",
	"flip_speed", "rail_balance", "lip_balance", "manual_balance" };

static Front::CScreenElement *element( uint32 id )
{
	Front::CScreenElementPtr p = Front::CScreenElementManager::Instance()->GetElement( id );
	return p ? p.Convert() : NULL;
}

// a small one-line notice top right (desktop_toast in gamemenu.qb)
static void panneau( const char *t, const char *son = NULL, int delai = 0, int r = 128, int g = 128, int b = 128 )
{
	Script::CStruct p;
	p.AddString( "text", t );
	if( son ) p.AddChecksum( "sound", Script::GenerateCRC( son ));
	if( delai ) p.AddInteger( "delay", delai );
	Script::CArray *c = new Script::CArray;
	c->SetSizeAndType( 4, ESYMBOLTYPE_INTEGER );
	c->SetInteger( 0, r ); c->SetInteger( 1, g ); c->SetInteger( 2, b ); c->SetInteger( 3, 110 );
	p.AddArrayPointer( "rgba", c );
	Script::SpawnScript( "desktop_demented_msg", &p );
}

static void temps( char *o, int n, float s )
{
	const int h = (int)( s / 3600.0f ), m = (int)( s / 60.0f ) % 60, sec = (int)s % 60;
	if( h ) snprintf( o, n, "%d:%02d:%02d", h, m, sec );
	else snprintf( o, n, "%d:%02d", m, sec );
}

static Obj::CPlayerProfileManager *ppm( void ) { return Mdl::Skate::Instance()->GetPlayerProfileManager(); }

// --- trick lookups -------------------------------------------------------------------

// The trick at key combo 'cle' in a mapping (top level first, then the
// structures it names, as the game resolves them).
static uint32 trick_a( Script::CStruct *p_map, uint32 cle, int niv = 0 )
{
	if( !p_map || niv > 8 ) return 0;
	uint32 t = 0;
	if( p_map->GetChecksum( cle, &t, Script::NO_ASSERT )) return t;
	for( Script::CComponent *c = p_map->GetNextComponent( NULL ); c; c = p_map->GetNextComponent( c ))
	{
		Script::CStruct *sous = NULL;
		if( c->mType == ESYMBOLTYPE_STRUCTURE ) sous = c->mpStructure;
		else if( c->mType == ESYMBOLTYPE_NAME && !c->mNameChecksum ) sous = Script::GetStructure( c->mChecksum, Script::NO_ASSERT );
		if( sous && ( t = trick_a( sous, cle, niv + 1 ))) return t;
	}
	return 0;
}

// The name of the current skater's Up + X X trick (JumpSlot: Boneless,
// Fastplant, Beanplant), NULL if unknown. For the Chef's boneless goals.
extern "C" const char *desktop_jump_slot_name( void )
{
	Obj::CSkaterProfile *p = Mdl::Skate::Instance()->GetCurrentProfile();
	if( !p ) return NULL;
	const uint32 t = trick_a( p->GetTrickMapping( crc( "trick_mapping" )), crc( "JumpSlot" ));
	Script::CStruct *tr = t ? Script::GetStructure( t, Script::NO_ASSERT ) : NULL, *par = NULL;
	if( !tr || !tr->GetStructure( crc( "Params" ), &par ) || !par ) return NULL;
	const char *n = NULL;
	return par->GetText( crc( "Name" ), &n ) ? n : NULL;
}

// The key combo a trick sits on in a mapping, 0 if none.
static uint32 cle_de( Script::CStruct *p_map, uint32 trick, int niv = 0 )
{
	if( !p_map || niv > 8 ) return 0;
	for( Script::CComponent *c = p_map->GetNextComponent( NULL ); c; c = p_map->GetNextComponent( c ))
		if( c->mType == ESYMBOLTYPE_NAME && c->mNameChecksum && c->mChecksum == trick ) return c->mNameChecksum;
	for( Script::CComponent *c = p_map->GetNextComponent( NULL ); c; c = p_map->GetNextComponent( c ))
	{
		Script::CStruct *sous = NULL;
		if( c->mType == ESYMBOLTYPE_STRUCTURE ) sous = c->mpStructure;
		else if( c->mType == ESYMBOLTYPE_NAME && !c->mNameChecksum ) sous = Script::GetStructure( c->mChecksum, Script::NO_ASSERT );
		uint32 k;
		if( sous && ( k = cle_de( sous, trick, niv + 1 ))) return k;
	}
	return 0;
}

// Regular slot families: flips (Square), grabs (Circle), lips (Triangle).
static const char *s_dirs[] = { "U", "D", "L", "R", "UL", "UR", "DL", "DR" };
static void famille_cles( int f, std::vector<uint32> &o )
{
	static const char *pre[3] = { "Air_Square", "Air_Circle", "Lip_Triangle" };
	static const char *dbl[3] = { "Square", "Circle", NULL };
	char t[48];
	for( int i = 0; i < 8; ++i ) { snprintf( t, sizeof( t ), "%s%s", pre[f], s_dirs[i] ); o.push_back( crc( t )); }
	if( dbl[f] )
	{
		static const char *dd[4] = { "U_U", "D_D", "L_L", "R_R" };
		for( int i = 0; i < 4; ++i ) { snprintf( t, sizeof( t ), "Air_%s_%s", dd[i], dbl[f] ); o.push_back( crc( t )); }
	}
}

static int famille_de_cle( uint32 cle )
{
	for( int f = 0; f < 3; ++f )
	{
		std::vector<uint32> v; famille_cles( f, v );
		for( uint32 c : v ) if( c == cle ) return f;
	}
	return -1;
}

// Which regular family a trick belongs to, from the pros' default lists.
static int famille_de_trick( uint32 trick )
{
	static const char *defs[] = { "CustomTricks_default", "HawkTricks_default", "CaballeroTricks_default",
		"CampbellTricks_default", "GlifbergTricks_default", "KostonTricks_default", "LasekTricks_default",
		"MargeraTricks_default", "MullenTricks_default", "MuskaTricks_default", "ReynoldsTricks_default",
		"RowleyTricks_default", "SteamerTricks_default", "ThomasTricks_default", "SaariTricks_default",
		"VallelyTricks_default", "RodriguezTricks_default", "BumTricks_default",
		"VertLip", "StreetLip", "HawkLip", "FreestyleFlips", "AllAroundGrabs" };
	for( const char *d : defs )
	{
		Script::CStruct *s = Script::GetStructure( crc( d ), Script::NO_ASSERT );
		const uint32 k = s ? cle_de( s, trick ) : 0;
		const int f = k ? famille_de_cle( k ) : -1;
		if( f >= 0 ) return f;
	}
	return -1;
}

static const char *s_sp_types[4] = { "goal_special_tricks_air", "goal_special_tricks_lip",
	"goal_special_tricks_grind", "goal_special_tricks_manual" };

// A special trick's slot type, from any skater that has it (air if none).
static int type_special( uint32 trick )
{
	Obj::CPlayerProfileManager *pm = ppm();
	const int n = (int)pm->GetNumProfileTemplates();
	for( int i = 0; i < n; ++i )
	{
		Obj::CSkaterProfile *p = pm->GetProfileTemplateByIndex( i );
		if( !p ) continue;
		const int ns = (int)p->GetNumSpecialTrickSlots();
		for( int s = 0; s < ns; ++s )
		{
			Obj::SSpecialTrickInfo inf = p->GetSpecialTrickInfo( s );
			if( inf.m_TrickName != trick || inf.IsUnassigned()) continue;
			for( int t = 0; t < 4; ++t )
			{
				Script::CStruct *st = Script::GetStructure( crc( s_sp_types[t] ), Script::NO_ASSERT );
				if( st && st->ContainsComponentNamed( inf.m_TrickSlot )) return t;
				if( st && st->ContainsFlag( inf.m_TrickSlot )) return t;
			}
		}
	}
	return 0;
}

static void maj_tricks( void )
{
	Obj::CSkater *sk = Mdl::Skate::Instance()->GetSkater( 0 );
	Obj::CTrickComponent *tc = sk ? GetTrickComponentFromObject( sk ) : NULL;
	if( tc ) tc->UpdateTrickMappings( Mdl::Skate::Instance()->GetCurrentProfile());
}

static bool est_depart( uint32 cle, uint32 trick )
{
	for( size_t i = 0; i < s_run.depart_cles.size(); ++i )
		if( s_run.depart_cles[i] == cle && s_run.depart_tricks[i] == trick ) return true;
	return false;
}

static void note_depart( void )
{
	s_run.depart_cles.clear(); s_run.depart_tricks.clear();
	Obj::CSkaterProfile *p = Mdl::Skate::Instance()->GetCurrentProfile();
	Script::CStruct *map = p->GetTrickMapping( crc( "trick_mapping" ));
	for( int f = 0; f < 3; ++f )
	{
		std::vector<uint32> v; famille_cles( f, v );
		for( uint32 c : v )
		{
			const uint32 t = trick_a( map, c );
			if( t ) { s_run.depart_cles.push_back( c ); s_run.depart_tricks.push_back( t ); }
		}
	}
	const int ns = (int)p->GetNumSpecialTrickSlots();
	for( int s = 0; s < ns; ++s )
	{
		Obj::SSpecialTrickInfo inf = p->GetSpecialTrickInfo( s );
		if( !inf.IsUnassigned()) { s_run.depart_cles.push_back( 0x80000000u | s ); s_run.depart_tricks.push_back( inf.m_TrickName ); }
	}
}

// --- run start / end ------------------------------------------------------------------

static void stats_rendre( void )
{
	if( !s_run.stats_gardees ) return;
	s_run.stats_gardees = false;
	Obj::CSkaterProfile *c = ppm()->GetProfileTemplate( crc( "custom" ));
	if( !c ) return;
	for( int i = 0; i < 10; ++i ) c->GetInfo()->AddInteger( crc( s_stats[i] ), s_run.stats_custom[i] );
}

static bool s_hud_neuf = true;	// stars to rebuild (lives HUD)

static void hud_off( void )
{
	if( s_run.hud ) Script::RunScript( "desktop_demented_hud_off" );
	s_run.hud = false;
}

static void fin_run( void )
{
	if( !s_run.actif ) return;
	hud_off();
	chaos_tout_finir();
	ppm()->DesktopEndLend();
	stats_rendre();
	s_run.actif = false;
	VLOG( "DSK", "demented: run closed" );
}

static void resume( char *o, int n, bool gagne )
{
	// Marcus: how it ended (the reason line above), time, chapter, goals,
	// bails, lives. No modifier list (too long with many on).
	char t[32];
	temps( t, sizeof( t ), s_run.t );
	snprintf( o, n,
		"\\c0Time: \\c2%s\\n"
		"\\c0Chapter: \\c2%d\\n"
		"\\c0Goals beaten: \\c2%d\\n"
		"\\c0Goals failed: \\c2%d\\n"
		"\\c0Bails: \\c2%d\\n"
		"\\c0Lives left: \\c2%d",
		t, s_run.chapitre_max + 1, s_run.gagnes, s_run.perdus, s_run.bails, s_run.vies );
	(void)gagne;
}

static void game_over( const char *pourquoi )
{
	if( !s_run.actif || s_run.fini ) return;
	s_run.fini = true;
	char t[600];
	resume( t, sizeof( t ), false );
	Script::CStruct p;
	p.AddString( "title", "RUN OVER" );
	p.AddString( "reason", pourquoi );
	p.AddString( "text", t );
	Script::SpawnScript( "desktop_demented_end", &p );
	VLOG( "DSK", "demented: run over (%s), %.0f s, %d goals", pourquoi, s_run.t, s_run.gagnes );
}

static void temps_plus( float s, const char *quoi )
{
	if( !s_run.mods[MOD_TIME] || s_run.fini ) return;
	s_run.reste += s;
	s_run.gagne_temps += s;
	char t[64], c[32];
	temps( c, sizeof( c ), s );
	snprintf( t, sizeof( t ), "+%s %s", c, quoi );
	panneau( t, "HUD_jumpgap", 0, 70, 110, 128 );
}

} // namespace

// --- engine hooks --------------------------------------------------------------------

bool DesktopDemented( void )
{
	return s_run.actif;
}

// --- Mirror and Chaos, for the renderer and the pad ------------------------------

extern "C" int desktop_mirror_world( void )
{
	if( !s_run.actif || !s_run.skater || s_run.fini ) return 0;
	return ( s_run.mods[MOD_MIRROR] != ( s_run.mods[MOD_CHAOS] && s_flip )) ? 1 : 0;
}

// Left and right swapped on the pad too, so left still goes left on screen;
// menus keep their own directions.
extern "C" int desktop_mirror_input( void )
{
	return 0;	// the pad stays as it is: trick prompts must match (Marcus)
}

// Steering only (SkaterCorePhysicsComponent, WalkComponent): left goes left
// on a mirrored screen; tricks and balance keep the pad's own directions.
extern "C" int desktop_mirror_steer( void )
{
	if( !s_run.actif || !s_run.skater || s_run.fini ) return 0;
	return ( desktop_mirror_world() != 0 ) != ( s_run.mods[MOD_CHAOS] && s_inverse ) ? 1 : 0;
}

static bool chaos_on( void ) { return s_run.actif && s_run.skater && !s_run.fini && s_run.mods[MOD_CHAOS]; }

// --- Randomizers ---------------------------------------------------------------------

static bool rando_on( int m ) { return s_run.actif && !s_run.fini && s_run.mods[m]; }

// Marcus merged some: Sound Salad brings Random Voices, Random World brings
// Random Colours and Random Models; Perma Bail and Fragile never both.
// Obscure is its own toggle again (2026-11-14)
static bool mod_cache( int i )	// folded into Random World / Chaos, not listed
{
	return i == MOD_R_VOIX || i == MOD_R_COULEURS || i == MOD_R_DONNEURS || i == MOD_R_SONS || i == MOD_R_MOTS
	    || ( i == MOD_R_MONDE && s_run.actif && s_run.mods[MOD_CHAOS] );	// Chaos says it all
}
static void lier_mods( bool *m, int change )
{
	// Random World and Chaos: one or the other
	if( m[MOD_CHAOS] && m[MOD_R_MONDE] ) { if( change == MOD_CHAOS ) m[MOD_R_MONDE] = false; else m[MOD_CHAOS] = false; }
	const bool monde = m[MOD_R_MONDE] || m[MOD_CHAOS];
	m[MOD_R_VOIX] = m[MOD_R_SONS] = m[MOD_R_MOTS] = m[MOD_R_COULEURS] = m[MOD_R_DONNEURS] = monde;
	if( change == -1 ) m[MOD_R_MONDE] = monde;	// the run: Chaos brings Random World's time of day too
	if( m[MOD_PERMA] && m[MOD_FRAGILE] ) { if( change == MOD_FRAGILE ) m[MOD_PERMA] = false; else m[MOD_FRAGILE] = false; }
	m[MOD_R_NOMS] = m[MOD_R_ANIMS] = false;
}

// Chapter 26 (Marcus): 5 of the 8 pro challenges, dealt in a random order;
// only the one up is offered, and a failed one has to be done again
static const char *s_pro_ids[8] = { "NJ_Goal_Tetris5", "NY_Goal_Collect3", "FL_Goal_Horse2", "SD_Goal_Gaps13",
                                    "HI_Goal_Gaps5", "VC_Goal_Gaps8", "SJ_Goal_Collect", "RU_goal_Collect2" };
static bool est_pro( uint32 id )
{
	for( int i = 0; i < 8; ++i ) if( crc( s_pro_ids[i] ) == id ) return true;
	return false;
}
static uint32 pro_courant( void )
{
	if( !s_run.pro_n )
	{
		uint64 x = s_run.graine ^ 0x26c4a11e9b3f5d07ull;
		int o[8] = { 0, 1, 2, 3, 4, 5, 6, 7 };
		for( int i = 7; i > 0; --i )
		{
			x ^= x << 13; x ^= x >> 7; x ^= x << 17;
			const int k = (int)(( x >> 16 ) % (uint64)( i + 1 )), t = o[i]; o[i] = o[k]; o[k] = t;
		}
		for( int i = 0; i < 5; ++i ) s_run.pro[i] = crc( s_pro_ids[o[i]] );
		s_run.pro_n = 5;
		VLOG( "DSK", "demented: chapter 26 dealt %s, %s, %s, %s, %s", s_pro_ids[o[0]], s_pro_ids[o[1]], s_pro_ids[o[2]], s_pro_ids[o[3]], s_pro_ids[o[4]] );
	}
	Game::CGoalManager *gm = Game::GetGoalManager();
	for( int i = 0; i < s_run.pro_n; ++i )
		if( !gm || !gm->HasWonGoal( s_run.pro[i] )) return s_run.pro[i];
	return 0;
}
static bool chapitre_pros( void )
{
	Game::CGoalManager *gm = Game::GetGoalManager();
	return s_run.actif && !s_run.fini && gm && gm->GetCurrentChapter() == 25 && gm->GetCurrentStage() == 0;
}

// Goal.cpp CGoal::Lose: which goal was lost (chapter 26 sends you back to it)
void desktop_demented_goal_lost( uint32 id )
{
	if( chapitre_pros() && est_pro( id ) && id == pro_courant()) s_run.pro_retry = 4.0f;
}

// Random Colours (p_NxSprite.cpp, p_NxFont.cpp): text and coloured HUD
// pieces get another hue, same brightness, so dark stays dark and nothing
// is tinted across the screen. 0 = off.
extern "C" unsigned int desktop_rando_couleurs( void )
{
	return rando_on( MOD_R_COULEURS ) ? s_rando_graine : 0;
}

// HUD sprites: only in play, not in a menu (pictures there stay as they are)
extern "C" unsigned int desktop_rando_hud( void )
{
	return ( rando_on( MOD_R_COULEURS ) && !s_menu ) ? s_rando_graine : 0;
}

extern "C" void desktop_rando_teinte( unsigned int cle, float *r, float *g, float *b )
{
	const float mx = *r > *g ? ( *r > *b ? *r : *b ) : ( *g > *b ? *g : *b );
	const float mn = *r < *g ? ( *r < *b ? *r : *b ) : ( *g < *b ? *g : *b );
	if( mx < 0.2f ) return;	// black outlines, shadows, dark panels
	float sat = mx > 0.0f ? ( mx - mn ) / mx : 0.0f;
	if( sat < 0.6f ) sat = 0.6f;
	const uint32 h = melanger( cle ^ s_rando_graine );
	const float hue = (float)( h % 360u ) / 60.0f;
	const int i = (int)hue;
	const float f = hue - (float)i, p = mx * ( 1.0f - sat ), q = mx * ( 1.0f - sat * f ), t = mx * ( 1.0f - sat * ( 1.0f - f ));
	switch( i % 6 )
	{
		case 0: *r = mx; *g = t;  *b = p;  break;
		case 1: *r = q;  *g = mx; *b = p;  break;
		case 2: *r = p;  *g = mx; *b = t;  break;
		case 3: *r = p;  *g = q;  *b = mx; break;
		case 4: *r = t;  *g = p;  *b = mx; break;
		default: *r = mx; *g = p; *b = q;  break;
	}
}

// The goal givers' stars (Element3d.cpp): red, or with Random Colours a hue
// of their own (not the lives overlay's). Returns the seed, 0 = stay red.
extern "C" unsigned int desktop_rando_etoile( unsigned char *r, unsigned char *g, unsigned char *b )
{
	if( !rando_on( MOD_R_COULEURS ) || !s_rando_graine ) return 0;
	float fr = 1.0f, fg = 0.0f, fb = 0.0f;
	desktop_rando_teinte( 0x6a09e667, &fr, &fg, &fb );
	*r = (unsigned char)( fr * 128.0f ); *g = (unsigned char)( fg * 128.0f ); *b = (unsigned char)( fb * 128.0f );
	if( !*r && !*g && !*b ) *r = 1;
	return s_rando_graine;
}

// --- experimental randomizers (Marcus: "I just wanna see if it crashes") ---

// Random Models: a goal giver's or story character's appearance swapped for
// another human ped / pro profile (same skeleton, its own anims kept).
// modelcomponent.cpp Obj_InitModelFromProfile. Keyed on who it is (the
// body / head desc_id), rolled once per run: Eric stays the same stand-in
// all story long, in cutscenes too (desktop_rando_cutscene).
static const char *s_donneurs[] = { "Ped_Skeezo", "Ped_Ralphie", "Ped_Bender", "Ped_Jordan", "Ped_Eric", "Ped_Bum_01",
	"Ped_Crackhead_01", "Ped_Drugdealer_01", "Ped_Drugdealer_02", "Ped_Drugdealer_03", "Ped_FactoryWorker_01",
	"Ped_FactoryWorker_02", "Ped_Security_Train", "Ped_Street_Warrior_01", "Ped_Street_Warrior_02", "Ped_Street_Warrior_03",
	"Ped_Tombstone", "Ped_M_NYPD_01", "Ped_Construction_Jhammer", "Ped_Construction_Manhole", "Ped_Skater_NY1", "Ped_Skater_NY2",
	"Ped_Peralta", "Ped_Chef", "Ped_BusinessMan_01", "Ped_BusinessMan_02", "Ped_BusinessMan_03", "Ped_BlkKid_01",
	"Ped_Trooper", "Ped_Todd", "Ped_Clemens", "Ped_AfroJim", "Ped_Doorman_01", "Ped_Deskclerk_01", "Ped_Leafblower",
	"Ped_Security_01", "Ped_F_Security", "Ped_Gardener_01", "Ped_F_Gardener", "Ped_F_KGB", "Ped_KGB_01", "Ped_RGuard_01",
	"Ped_Cameraman", "Ped_Official_SC_01", "Ped_QBert", "Ped_Video", "Ped_Photo", "Ped_SCJ_Worker", "Ped_SCJ_Judge_01",
	"Ped_Bartender", "Ped_Film", "Ped_Surfer", "Ped_KISS_Paul", "Ped_KISS_Peter", "Ped_KISS_Ace", "Ped_KISS_Gene",
	"PedPro_Hawk", "PedPro_Koston", "PedPro_Burnquist", "PedPro_Lasek", "PedPro_Mullen", "PedPro_Muska", "PedPro_Margera",
	"PedPro_Rodrigez", "PedPro_Reynolds", "PedPro_Vallely" };

// Story characters with a cutscene head: the head's skeleton in the .cut,
// and the in-game ped profile. (Manager_Head is shared by several people,
// Rowley has no ped: those two stay as they are in cutscenes.)
static const char *s_perso_cut[][2] = { { "eric_head", "Ped_Eric" }, { "hawk_head", "PedPro_Hawk" },
	{ "lasek_head", "PedPro_Lasek" }, { "muska_head", "PedPro_Muska" }, { "magera_head", "PedPro_Margera" },
	{ "head_peralta", "Ped_Peralta" }, { "head_trooper", "Ped_Trooper" } };
static const int NB_PERSO_CUT = (int)( sizeof( s_perso_cut ) / sizeof( s_perso_cut[0] ));

// who an appearance is: its body's desc_id, else its head's
static uint32 qui( Script::CStruct *app )
{
	if( !app ) return 0;
	static const char *s_parties[] = { "ped_body", "ped_m_head", "ped_f_head" };
	for( int i = 0; i < 3; ++i )
	{
		Script::CStruct *p = NULL;
		uint32 d = 0;
		if( app->GetStructure( crc( s_parties[i] ), &p, Script::NO_ASSERT ) && p && p->GetChecksum( crc( "desc_id" ), &d, Script::NO_ASSERT ) && d ) return d;
	}
	return 0;
}

static bool est_donneur( uint32 id )
{
	Game::CGoalManager *gm = Game::GetGoalManager();
	if( !gm || !id ) return false;
	for( int i = 0; i < gm->GetNumGoals(); ++i )
	{
		Game::CGoal *g = gm->GetGoalByIndex( i );
		uint32 trig = 0;
		if( g && g->GetParams() && g->GetParams()->GetChecksum( crc( "trigger_obj_id" ), &trig, Script::NO_ASSERT ) && trig == id ) return true;
	}
	return false;
}

static bool est_perso( uint32 cle )
{
	for( int i = 0; i < NB_PERSO_CUT && cle; ++i )
		if( qui( Script::GetStructure( crc( s_perso_cut[i][1] ), Script::NO_ASSERT )) == cle ) return true;
	return false;
}

// the stand-in for 'cle' this run (a profile name checksum), 0 = none
static uint32 remplacant( uint32 cle, const char **p_nom )
{
	if( !cle ) return 0;
	const int n = (int)( sizeof( s_donneurs ) / sizeof( s_donneurs[0] ));
	uint32 h = melanger( cle ^ s_modeles_graine ^ 0x2545f491u );
	for( int essai = 0; essai < 8; ++essai, h = melanger( h + 1 ))
	{
		const uint32 c = crc( s_donneurs[h % (uint32)n] );
		Script::CStruct *p = Script::GetStructure( c, Script::NO_ASSERT );
		if( p && qui( p ) != cle )
		{
			if( p_nom ) *p_nom = s_donneurs[h % (uint32)n];
			return c;
		}
	}
	return 0;
}

extern "C" unsigned int desktop_rando_donneur( unsigned int obj_id, void *p_app )
{
	if( !rando_on( MOD_R_DONNEURS )) return 0;
	const uint32 cle = qui( (Script::CStruct *)p_app );
	if( !cle || !( est_perso( cle ) || est_donneur( obj_id ))) return 0;
	const char *nom = "";
	const uint32 r = remplacant( cle, &nom );
	if( r ) VLOG( "DSK", "random models: %s (%s) -> %s", Script::FindChecksumName( obj_id ), Script::FindChecksumName( cle ), nom );
	return r;
}

// cutscenedetails.cpp: a cutscene head's skeleton -> the profile its
// character wears this run, 0 = as is
extern "C" unsigned int desktop_rando_cutscene( unsigned int squelette_tete )
{
	if( !rando_on( MOD_R_DONNEURS )) return 0;
	for( int i = 0; i < NB_PERSO_CUT; ++i )
		if( crc( s_perso_cut[i][0] ) == squelette_tete )
		{
			const char *nom = "";
			const uint32 r = remplacant( qui( Script::GetStructure( crc( s_perso_cut[i][1] ), Script::NO_ASSERT )), &nom );
			if( r ) VLOG( "DSK", "random models: cutscene %s -> %s", s_perso_cut[i][0], nom );
			return r;
		}
	return 0;
}

// ... and the goal markers over them (Element3d.cpp AddModel): one of the
// game's marker models instead. NULL = as is.
extern "C" const char *desktop_rando_marqueur( const char *p_nom, unsigned int id )
{
	if( !rando_on( MOD_R_DONNEURS ) || !p_nom ) return NULL;
	static const char *s_m[] = { "arrow", "ped_pro_arrow", "super_pro_arrow", "goalarrow", "evilarrow" };
	bool marqueur = false;
	for( int i = 0; i < 5 && !marqueur; ++i ) marqueur = !stricmp( p_nom, s_m[i] );
	if( !marqueur && stricmp( p_nom, "Special_Arrow" )) return NULL;
	return s_m[melanger( id ^ s_rando_graine ^ 0x9b05688cu ) % 5u];
}

// Random Voices (p_music.cpp): voice streams swapped for another of about
// the same length. 0 = off.
extern "C" unsigned int desktop_rando_voix( void )
{
	return rando_on( MOD_R_VOIX ) ? s_rando_graine : 0;
}

// --- Chaos: curveballs ---------------------------------------------------------------
// At random times (8 to 40 s apart, the clock stopped in menus and cutscenes)
// something changes for a random while (10 to 30 s), sometimes two at once.
// Cheats are faked through CSkaterCareer::GetCheat (desktop_chaos_cheat);
// the body ones need the real flags, put back when they end.
enum { EV_MOON, EV_HEAVY, EV_FLIP, EV_REVERSE, EV_SLOW, EV_FAST, EV_STATS_0, EV_STATS_MAX, EV_STATS_RND,
       EV_KID, EV_BIGHEAD, EV_GORILLA, EV_INVISIBLE, EV_SPECIAL, EV_PERFECT, EV_TELEPORT, EV_NAMES, EV_SCRAMBLE, EV_SONS,
       EV_BOUTONS, EV_FRAGILE, EV_PERMA, EV_FANTOME, EV_SEISME, EV_ECHANGE, EV_SWITCH, EV_TAILLE, EV_YTP, EV_PRIME, EV_RUSH, EV_LAG, NB_EV };
static const char *s_ev_noms[NB_EV] = { "MOON GRAVITY", "HEAVY GRAVITY", "THE WORLD FLIPS", "STEERING REVERSED",
	"SLOW MOTION", "FAST FORWARD", "STATS DRAINED", "STATS MAXED", "STATS AT %d", "KID MODE", "BIG HEAD",
	"GORILLA ARMS", "INVISIBLE", "ALWAYS SPECIAL", "PERFECT BALANCE", "TELEPORTED", "WHO'S WHO?", "WORD SALAD", "SOUND SALAD",
	"NO BUTTON HINTS", "FRAGILE", "PERMA BAIL", "HEAVY GHOSTING", "EARTHQUAKE", "SWAPPED BUTTONS", "FORCED SWITCH",
	"TINY/GIANT", "YTP DIALOGUE", "BOUNTY", "PED RUSH", "LAG" };
// 0: never (Marcus: no moon gravity, and nothing that just helps the player: maxed stats, always special, perfect balance;
// Big Head, Gorilla Arms and Forced Switch removed 2026-11-16)
static const int s_ev_poids[NB_EV] = { 0, 10, 6, 7, 6, 6, 5, 0, 5, 5, 0, 0, 4, 0, 0, 6, 4, 7, 7, 6, 5, 3, 6, 5, 5, 0, 5, 5, 6, 4, 5 };
static float s_ev_reste[NB_EV];		// seconds left, 0 = off
static float s_ev_duree[NB_EV];		// how long it was rolled for (Earthquake's ease in/out)
static Tmr::Time s_lag_debut = 0;	// LAG!!! runs on the wall clock (game time crawls while it lags)
// Tiny/Giant: the skater's scale while it lasts
static float s_taille = 1.0f;
// Bounty: kind (0 combo, 1 grind metres, 2 points), target, progress
static int   s_prime_type = 0;
static int   s_prime_but = 0;
static float s_prime_fait = 0.0f;
static Mth::Vector s_prime_pos;
static bool  s_prime_pos_ok = false;
// Ped Rush (Marcus, after 5 peds knocked him down over and over): one ped
// runs up, beats the skater down once, and the event is over
static uint32 s_rush_id = 0;
static float  s_rush_pause = 0.0f;
static bool   s_rush_touche = false;
static int    s_rush_n = 0;
static float s_ev_prochain = 20.0f;
static float s_ev_stat = 0.0f;
static bool  s_ev_corps = false;	// the body flags were changed (refresh owed)
// on-screen text: every text element redoes itself when this changes
// (CTextElement::update); Word Salad bumps it fast at first, then slower
static int   s_txt_gen = 1;
static float s_salade_t = 0.0f, s_salade_pas = 0.1f;
static uint32 s_salade_graine = 1;
static uint32 s_son_graine = 1;

static const char *ev_drapeau( int e )
{
	switch( e )
	{
		case EV_KID: return "CHEAT_KID";
		case EV_BIGHEAD: return "CHEAT_BIGHEAD";
		case EV_GORILLA: return "CHEAT_GORILLA";
		case EV_INVISIBLE: return "CHEAT_INVISIBLE";
		default: return NULL;
	}
}

static void ev_corps( void )
{
	Obj::CSkaterCareer *car = Mdl::Skate::Instance()->GetCareer();
	if( !car ) return;
	for( int e = EV_KID; e <= EV_INVISIBLE; ++e )
	{
		const int f = Script::GetInteger( crc( ev_drapeau( e )));
		if( s_ev_reste[e] > 0.0f ) car->SetGlobalFlag( f ); else car->UnSetGlobalFlag( f );
	}
	if( Mdl::Skate::Instance()->GetLocalSkater()) Script::RunScript( "refresh_skater_model_for_cheats" );
	s_ev_corps = true;
}

static void ev_stats( void )
{
	float v = 0.0f;
	if( s_ev_reste[EV_STATS_0] > 0.0f ) v = 0.01f;
	else if( s_ev_reste[EV_STATS_MAX] > 0.0f ) v = 13.0f;
	else if( s_ev_reste[EV_STATS_RND] > 0.0f ) v = s_ev_stat;
	Mdl::Skate::Instance()->SetStatOverride( v );
}

static void ev_temps( void )
{
	if( s_ev_reste[EV_SLOW] > 0.0f ) Tmr::SetSlomo( 0.55f );
	else if( s_ev_reste[EV_FAST] > 0.0f ) Tmr::SetSlomo( 1.4f );
	else Tmr::SetSlomo( 1.0f );
}

// Fragile / Perma Bail events: a red banner like "Out of bounds!" that stays
// up while it lasts (Marcus)
// Swapped Buttons (Marcus): two random buttons trade places, named on screen
static int s_echange_a = 0, s_echange_b = 3;	// 0 X 1 Circle 2 Square 3 Triangle 4 L1 5 R1 6 L2 7 R2
static const char *s_noms_boutons[8] = { "X", "CIRCLE", "SQUARE", "TRIANGLE", "L1", "R1", "L2", "R2" };
static char s_echange_texte[48] = "";
// on-screen labels (Marcus's words, 2026-11-16); NULL = the event stays unlabelled
static const char *ev_texte( int e )
{
	switch( e )
	{
		case EV_HEAVY: return "HEAVY";
		case EV_FLIP: return "TOPSY-TURVY";
		case EV_REVERSE: return "LEFT+RIGHT REVERSED";
		case EV_SLOW: return "SLOW-MO";
		case EV_FAST: return "FASTER!!!";
		case EV_STATS_0: return "STAT DRAIN!";
		case EV_STATS_RND: return "STATS RANDOMIZED!";
		case EV_KID: return "KID MODE";
		case EV_INVISIBLE: return "INVISIBILITY";
		case EV_TELEPORT: return "TELEPORTED";
		case EV_FRAGILE: return "FRAGILE";
		case EV_PERMA: return "PERMA BAIL";
		case EV_FANTOME: return "VERTIGO";
		case EV_SEISME: return "EARTHQUAKE!!!";
		case EV_ECHANGE: return s_echange_texte;
		case EV_TAILLE: return s_taille > 1.0f ? "GIANT" : "TINY";
		case EV_LAG: return "LAG!!!";
		default: return NULL;
	}
}
static int s_ban_slot[NB_EV];	// banner row + 1 while up, 0 = none
static uint32 ev_banniere_id( int e )
{
	char id[32];
	snprintf( id, sizeof( id ), "desktop_chaos_b%d", e );
	return crc( id );
}
static void ev_banniere( int e, bool on )
{
	const char *t = ev_texte( e );
	if( on && !t ) return;
	Script::CStruct p;
	p.AddChecksum( "id", ev_banniere_id( e ));
	if( on )
	{
		// rows from the top, stacked: the first free one, kept while it's up
		if( s_ban_slot[e] == 0 )
		{
			int r = 1;
			for( ;; ++r )
			{
				bool pris = false;
				for( int i = 0; i < NB_EV; ++i ) if( i != e && s_ban_slot[i] == r ) pris = true;
				if( !pris ) break;
			}
			s_ban_slot[e] = r;
		}
		p.AddString( "text", t );
		p.AddPair( "pos", 320.0f, 80.0f + 30.0f * (float)( s_ban_slot[e] - 1 ));
	}
	else s_ban_slot[e] = 0;
	Script::RunScript( on ? "desktop_chaos_banner" : "desktop_chaos_banner_off", &p );
}

static Obj::CSkater *skater_local( void ) { return Mdl::Skate::Instance()->GetLocalSkater(); }

// Tiny/Giant: the drawn model only (collision stays the same)
static void ev_taille_appliquer( float k )
{
	Obj::CSkater *sk = skater_local();
	if( !sk ) return;
	Obj::CModelComponent *mc = GetModelComponentFromObject( sk );
	Nx::CModel *m = mc ? mc->GetModel() : NULL;
	if( !m ) return;
	if( k == 1.0f )
	{
		m->SetScale( Mth::Vector( 1.0f, 1.0f, 1.0f ));
		Script::RunScript( "refresh_skater_model_for_cheats" );	// kid mode and the profile's own scale back
		return;
	}
	m->SetScale( Mth::Vector( k, k, k ));
	m->EnableScaling( true );
}

// Bounty (Marcus): a challenge out of goals, its text only, a goal-style
// clock; the first is a 500,000 combo and each one beaten makes the next
// bigger. Reward +1 life, or +30 s with Time Extend (half the time).
static int arrondi( double v, int pas ) { int r = (int)( v / pas + 0.5 ) * pas; return r < pas ? pas : r; }
static void milliers( char *o, int n, int v )
{
	char t[24]; snprintf( t, sizeof( t ), "%d", v );
	const int l = (int)strlen( t );
	int k = 0;
	for( int i = 0; i < l && k < n - 1; ++i )
	{
		if( i && ( l - i ) % 3 == 0 && k < n - 1 ) o[k++] = ',';
		if( k < n - 1 ) o[k++] = t[i];
	}
	o[k] = 0;
}
static float prime_duree( void ) { return s_prime_type == 2 ? 90.0f : 60.0f; }
static void prime_texte( char *o, int n )
{
	char c[24];
	milliers( c, sizeof( c ), s_prime_but );
	// the \c0\c0 lead keeps Word Salad and Obscure off it (desktop_chaos_text)
	if( s_prime_type == 0 ) snprintf( o, n, "\\c0\\c0Land a %s point combo", c );
	else if( s_prime_type == 1 ) snprintf( o, n, "\\c0\\c0Grind %dm", s_prime_but );
	else snprintf( o, n, "\\c0\\c0Score %s points", c );
}
static void prime_affiche( bool on )
{
	Front::CTextElement *e = (Front::CTextElement *)element( crc( "desktop_prime_texte" ));
	Front::CTextElement *h = (Front::CTextElement *)element( crc( "desktop_prime_temps" ));
	char t[96];
	if( on ) prime_texte( t, sizeof( t )); else snprintf( t, sizeof( t ), " " );
	if( e ) e->SetText( t );
	if( h )
	{
		char c[32] = " ";
		if( on ) temps( c, sizeof( c ), s_ev_reste[EV_PRIME] + 0.999f );
		h->SetText( c );
		Image::RGBA col( 128, 128, 128, 110 );
		if( on && s_ev_reste[EV_PRIME] < 10.0f ) col = Image::RGBA( 128, 24, 16, 120 );
		h->SetRGBA( col );
	}
}
static void prime_lancer( void )
{
	const int k = s_run.primes;
	s_prime_type = (int)hasard( 3 );
	double f = 1.0;
	for( int i = 0; i < k; ++i ) f *= 1.4;
	if( s_prime_type == 0 ) s_prime_but = arrondi( 500000.0 * f, 50000 );
	else if( s_prime_type == 1 ) { s_prime_but = arrondi( 200.0 + 75.0 * k, 25 ); if( s_prime_but > 2000 ) s_prime_but = 2000; }
	else s_prime_but = arrondi( 2000000.0 * f, 250000 );
	if( s_prime_but > 2000000000 ) s_prime_but = 2000000000;
	s_prime_fait = 0.0f;
	s_prime_pos_ok = false;
	Script::RunScript( "desktop_prime_pop" );
	prime_affiche( true );
}
static void prime_gagne( void )
{
	++s_run.primes;
	s_ev_reste[EV_PRIME] = 0.0f;
	prime_affiche( false );
	Script::RunScript( "Goal_Success_Message_Sound" );
	if( s_run.mods[MOD_TIME] && hasard( 2 )) temps_plus( 30.0f, "TIME EXTEND" );
	else if( s_run.mods[MOD_LIVES] ) { ++s_run.vies; panneau( "+1 LIFE", "GoalGood02", 0, 70, 128, 60 ); }
	VLOG( "DSK", "demented chaos: bounty %d beaten (%d so far)", s_prime_but, s_run.primes );
}

// Ped Rush: the nearest peds charge; touching the skater knocks them down
// like a ped's shove, with the multiplayer slap. Never with Perma Bail or
// Fragile on (Marcus: too evil).
static bool rush_permis( void )
{
	return !s_run.mods[MOD_PERMA] && !s_run.mods[MOD_FRAGILE] && s_ev_reste[EV_PERMA] <= 0.0f && s_ev_reste[EV_FRAGILE] <= 0.0f;
}
static bool est_donneur_obj( uint32 id )
{
	Game::CGoalManager *gm = Game::GetGoalManager();
	for( int i = 0; gm && i < gm->GetNumGoals(); ++i )
	{
		Game::CGoal *g = gm->GetGoalByIndex( i );
		uint32 t = 0;
		if( g && g->GetParams() && g->GetParams()->GetChecksum( crc( "trigger_obj_id" ), &t, Script::NO_ASSERT ) && t == id ) return true;
	}
	return false;
}
static void rush_lancer( void )
{
	s_rush_n = 0; s_rush_touche = false; s_rush_pause = 0.0f;
	Obj::CSkater *sk = skater_local();
	if( !sk ) return;
	const Mth::Vector ici = sk->GetPos();
	// the nearest ped that isn't right on top of the skater (it has to run up)
	float meilleur = 0.0f;
	Lst::Search<Obj::CObject> sh;
	Obj::CCompositeObject *o = (Obj::CCompositeObject *)sh.FirstItem( Obj::CCompositeObjectManager::Instance()->GetRefObjectList());
	for( ; o; o = (Obj::CCompositeObject *)sh.NextItem())
	{
		Obj::CPedLogicComponent *pl = GetPedLogicComponentFromObject( o );
		if( !pl || pl->DesktopIsSkater() || !GetMotionComponentFromObject( o ) || est_donneur_obj( o->GetID())) continue;
		const float d = ( o->m_pos - ici ).LengthSqr();
		if( d > 2400.0f * 2400.0f ) continue;	// about 60 m
		const float note = d < 240.0f * 240.0f ? d + 1e12f : d;	// under 6 m: last pick
		if( s_rush_n && note >= meilleur ) continue;
		s_rush_id = o->GetID(); meilleur = note; s_rush_n = 1;
	}
	if( s_rush_n )
	{
		Obj::CCompositeObject *p = (Obj::CCompositeObject *)Obj::CCompositeObjectManager::Instance()->GetObjectByID( s_rush_id );
		if( p ) p->SwitchScript( crc( "desktop_ped_rush" ), NULL );
		else s_rush_n = 0;
	}
	VLOG( "DSK", "demented chaos: ped rush, %s", s_rush_n ? "1 ped" : "no ped near" );
}
static void rush_fin( void )
{
	if( s_rush_n )
	{
		Obj::CCompositeObject *p = (Obj::CCompositeObject *)Obj::CCompositeObjectManager::Instance()->GetObjectByID( s_rush_id );
		VLOG( "DSK", "demented chaos: ped rush over" );
		if( p ) p->SwitchScript( crc( "desktop_ped_rush_end" ), NULL );
		VLOG( "DSK", "demented chaos: ped rush ped back to standing" );
	}
	s_rush_n = 0; s_rush_touche = false;
}
static void ev_fin( int e );
static void rush_maj( float dt )
{
	if( !s_rush_n ) { ev_fin( EV_RUSH ); return; }	// nobody to send
	Obj::CCompositeObject *p = (Obj::CCompositeObject *)Obj::CCompositeObjectManager::Instance()->GetObjectByID( s_rush_id );
	if( !p ) { s_rush_n = 0; ev_fin( EV_RUSH ); return; }
	// after the beating: the punch anim plays out, then the ped goes back
	if( s_rush_touche ) { s_rush_pause -= dt; if( s_rush_pause <= 0.0f ) ev_fin( EV_RUSH ); return; }
	Obj::CSkater *sk = skater_local();
	Obj::CPedLogicComponent *pl = GetPedLogicComponentFromObject( p );
	if( !sk || !pl ) return;
	const Mth::Vector ici = sk->GetPos();
	Obj::CSkaterStateComponent *st = GetSkaterStateComponentFromObject( sk );
	const bool a_terre = st && !st->GetFlag( Obj::IS_BAILING ) && st->GetDriving() == false;
	Mth::Vector d = ici - p->m_pos;
	const float h = d[Y];
	d[Y] = 0.0f;
	const float l = d.Length();
	if( l < 40.0f && h > -30.0f && h < 60.0f )
	{
		if( !a_terre ) return;	// already down: it waits by the skater
		s_rush_touche = true;
		s_rush_pause = 1.5f;
		p->SwitchScript( crc( "desktop_ped_rush_hit" ), NULL );
		Script::RunScript( "desktop_ped_rush_slap" );
		sk->SwitchScript( crc( "PedKnockDown" ), NULL );
		VLOG( "DSK", "demented chaos: ped rush hit" );
		return;
	}
	pl->DesktopRush( ici, 520.0f * dt );	// a sprint (about 30 mph)
}

static void ev_fin( int e )
{
	if( s_ev_reste[e] <= 0.0f ) return;
	s_ev_reste[e] = 0.0f;
	if( e == EV_FLIP ) s_flip = false;
	if( e == EV_REVERSE ) s_inverse = false;
	if( e == EV_SCRAMBLE || e == EV_BOUTONS ) ++s_txt_gen;	// back to plain text
	if( s_ban_slot[e] ) ev_banniere( e, false );
	if( e >= EV_STATS_0 && e <= EV_STATS_RND ) ev_stats();
	if( e == EV_SLOW || e == EV_FAST ) ev_temps();
	if( ev_drapeau( e )) ev_corps();
	if( e == EV_TAILLE ) { s_taille = 1.0f; ev_taille_appliquer( 1.0f ); }
	if( e == EV_RUSH ) rush_fin();
	if( e == EV_PRIME ) prime_affiche( false );
}

static void chaos_tout_finir( void )
{
	bool rien = !s_flip && !s_inverse;
	for( int e = 0; e < NB_EV; ++e ) if( s_ev_reste[e] > 0.0f ) { rien = false; break; }
	if( rien && !s_ev_corps ) return;
	for( int e = 0; e < NB_EV; ++e ) ev_fin( e );
	s_flip = s_inverse = false;
	++s_txt_gen;
	Mdl::Skate::Instance()->SetStatOverride( 0.0f );
	Tmr::SetSlomo( 1.0f );
	if( s_ev_corps ) { ev_corps(); s_ev_corps = false; }
	s_rush_n = 0;
}

static void ev_teleport( void )
{
	std::vector<int> v;
	int n = -1;
	while(( n = Obj::GetRestartNode( 0, 0, n )) != -1 && v.size() < 200 ) v.push_back( n );
	if( v.empty()) return;
	Script::CStruct p;
	p.AddInteger( "node_number", v[hasard( (uint32)v.size())] );
	Script::RunScript( "desktop_demented_teleport", &p );
}

static void ev_lancer( Game::CGoalManager *gm )
{
	const bool goal = gm && gm->GetNumActiveGoals() > 0;
	int total = 0, poids[NB_EV];
	for( int e = 0; e < NB_EV; ++e )
	{
		poids[e] = s_ev_poids[e];
		if( s_ev_reste[e] > 0.0f ) poids[e] = 0;
		if( e == EV_TELEPORT && goal ) poids[e] = 0;	// a race or a combo line doesn't survive it
		if( e == EV_PRIME && goal ) poids[e] = 0;		// bounties only out of goals (Marcus)
		if( e == EV_RUSH && !rush_permis()) poids[e] = 0;	// not with Perma Bail / Fragile (Marcus)
		if(( e == EV_PERMA || e == EV_FRAGILE ) && s_ev_reste[EV_RUSH] > 0.0f ) poids[e] = 0;
		if(( e == EV_SLOW && s_ev_reste[EV_FAST] > 0.0f ) || ( e == EV_FAST && s_ev_reste[EV_SLOW] > 0.0f )) poids[e] = 0;
		if( e >= EV_STATS_0 && e <= EV_STATS_RND && ( s_ev_reste[EV_STATS_0] > 0.0f || s_ev_reste[EV_STATS_MAX] > 0.0f || s_ev_reste[EV_STATS_RND] > 0.0f )) poids[e] = 0;
		total += poids[e];
	}
	if( total <= 0 ) return;
	int r = (int)hasard( total ), e = 0;
	while( r >= poids[e] ) r -= poids[e++];
	char t[48];
	snprintf( t, sizeof( t ), "CHAOS: %s", s_ev_noms[e] );
	const float duree = 10.0f + hasard( 21 );
	switch( e )
	{
		case EV_TELEPORT: ev_teleport(); s_ev_reste[e] = s_ev_duree[e] = 3.0f; ev_banniere( e, true ); break;	// the label for 3 s
		case EV_NAMES:
			for( int i = NB_NOMS_CHAOS - 1; i > 0; --i ) { const int k = (int)hasard( i + 1 ), x = s_perm_noms[i]; s_perm_noms[i] = s_perm_noms[k]; s_perm_noms[k] = x; }
			s_graine_chaos = hasard( 0x7fffffff ) | 1;
			++s_txt_gen;
			break;
		default:
			s_ev_reste[e] = duree;
			s_ev_duree[e] = duree;
			if( e == EV_FLIP ) s_flip = true;
			if( e == EV_ECHANGE )
			{
				s_echange_a = (int)hasard( 8 );
				s_echange_b = (int)hasard( 7 );
				if( s_echange_b >= s_echange_a ) ++s_echange_b;
				snprintf( s_echange_texte, sizeof( s_echange_texte ), "%s SWAPPED WITH %s!", s_noms_boutons[s_echange_a], s_noms_boutons[s_echange_b] );
			}
			if( e == EV_TAILLE ) { s_taille = hasard( 2 ) ? 2.0f : 0.4f; ev_taille_appliquer( s_taille ); }
			if( e == EV_PRIME ) { prime_lancer(); s_ev_reste[e] = s_ev_duree[e] = prime_duree(); }
			if( e == EV_RUSH ) { rush_lancer(); s_ev_reste[e] = s_ev_duree[e] = 15.0f; }
			if( e == EV_LAG ) { s_ev_reste[e] = s_ev_duree[e] = 1.5f + (float)hasard( 16 ) / 10.0f; s_lag_debut = Tmr::GetTime(); }	// Marcus: 3 s at most
			if( e == EV_REVERSE ) s_inverse = true;
			if( e == EV_SONS ) s_son_graine = hasard( 0x7fffffff ) | 1;
			if( e == EV_BOUTONS ) ++s_txt_gen;
			if( e == EV_SCRAMBLE ) { s_salade_t = 0.0f; s_salade_pas = 0.08f; s_salade_graine = hasard( 0x7fffffff ) | 1; ++s_txt_gen; }
			if( e == EV_STATS_RND ) { s_ev_stat = (float)hasard( 11 ); if( s_ev_stat == 0.0f ) s_ev_stat = 0.01f; snprintf( t, sizeof( t ), "CHAOS: STATS AT %d", (int)s_ev_stat ); }
			if( e >= EV_STATS_0 && e <= EV_STATS_RND ) ev_stats();
			if( e == EV_SLOW || e == EV_FAST ) ev_temps();
			if( ev_drapeau( e )) ev_corps();
			ev_banniere( e, true );	// Marcus's labels
			break;
	}
	VLOG( "DSK", "demented chaos: %s (%.1f s)", t, e < NB_EV && s_ev_duree[e] > 0.0f ? s_ev_duree[e] : duree );	// no on-screen label: you work it out (Marcus)
}

static void chaos_maj( float dt, bool pause, bool film )
{
	if( pause || film )
	{
		// slow/fast motion would run the menu and the cutscene too
		if( s_ev_reste[EV_SLOW] > 0.0f || s_ev_reste[EV_FAST] > 0.0f ) Tmr::SetSlomo( 1.0f );
		// an Earthquake keeps going through cutscenes (Marcus)
		if( !pause && s_ev_reste[EV_SEISME] > 0.0f )
		{
			s_ev_reste[EV_SEISME] -= dt;
			if( s_ev_reste[EV_SEISME] <= 0.0f ) { s_ev_reste[EV_SEISME] = 0.01f; ev_fin( EV_SEISME ); }
		}
		return;
	}
	ev_temps();
	// the red FRAGILE / PERMA BAIL banners stay up as long as their event:
	// the game clears panel messages (goals, bails...), so they come back
	{
		static float s_verif = 0.0f;
		s_verif += dt;
		if( s_verif >= 0.25f )
		{
			s_verif = 0.0f;
			for( int e = 0; e < NB_EV; ++e )
				if( s_ev_reste[e] > 0.0f && s_ban_slot[e] && !element( ev_banniere_id( e ))) ev_banniere( e, true );
			// kid mode / big head refreshes put the scale back: Tiny/Giant again
			if( s_ev_reste[EV_TAILLE] > 0.0f ) ev_taille_appliquer( s_taille );
		}
	}
	Obj::CSkater *sk = skater_local();
	// Forced Switch: on the ground, rolling regular, the stance flips to switch
	if( s_ev_reste[EV_SWITCH] > 0.0f && sk )
	{
		Obj::CSkaterStateComponent *st = GetSkaterStateComponentFromObject( sk );
		Obj::CSkaterCorePhysicsComponent *ph = GetSkaterCorePhysicsComponentFromObject( sk );
		Obj::CSkaterFlipAndRotateComponent *fr = GetSkaterFlipAndRotateComponentFromObject( sk );
		if( st && ph && fr && st->GetState() == Obj::GROUND && !st->GetPhysicsState() && !st->DoingTrick()
			&& !st->GetFlag( Obj::IS_BAILING ) && !ph->IsSwitched())
			fr->ToggleFlipState();
	}
	// Bounty: its clock, and the grind / points counts
	if( s_ev_reste[EV_PRIME] > 0.0f )
	{
		Game::CGoalManager *gm = Game::GetGoalManager();
		if( gm && gm->GetNumActiveGoals() > 0 )
		{
			// into a goal: the bounty is dropped, no fail sound (Marcus)
			s_ev_reste[EV_PRIME] = 0.0f;
			prime_affiche( false );
		}
		else
		{
			if( s_prime_type == 1 && sk )
			{
				Obj::CSkaterStateComponent *st = GetSkaterStateComponentFromObject( sk );
				const Mth::Vector ici = sk->GetPos();
				if( st && st->GetState() == Obj::RAIL )
				{
					if( s_prime_pos_ok )
					{
						const float d = ( ici - s_prime_pos ).Length();
						if( d < 200.0f ) s_prime_fait += d / 39.37f;	// inches to metres, a teleport doesn't count
					}
					s_prime_pos = ici;
					s_prime_pos_ok = true;
				}
				else s_prime_pos_ok = false;
				if( s_prime_fait >= (float)s_prime_but ) prime_gagne();
			}
			if( s_ev_reste[EV_PRIME] > 0.0f )
			{
				// the goal timers' beep over the last 10 seconds, a fail at 0 (Marcus)
				const float avant = s_ev_reste[EV_PRIME];
				if( avant - dt > 0.0f && avant - dt < 10.0f && (int)avant > (int)( avant - dt ))
					Script::RunScript( CRCD( 0xcfc7c3ad, "timer_runout_beep" ));
				if( avant - dt <= 0.0f )
				{
					s_ev_reste[EV_PRIME] = 0.0f;
					prime_affiche( false );
					Script::RunScript( "desktop_prime_fail" );
					VLOG( "DSK", "demented chaos: bounty %d failed", s_prime_but );
				}
				else
				{
					static float s_aff = 0.0f;
					s_aff += dt;
					if( s_aff > 0.2f ) { s_aff = 0.0f; prime_affiche( true ); }
				}
			}
		}
	}
	if( s_ev_reste[EV_RUSH] > 0.0f && !s_menu ) rush_maj( dt );
	if( s_ev_reste[EV_SCRAMBLE] > 0.0f )
	{
		s_salade_t += dt;
		if( s_salade_t >= s_salade_pas )
		{
			s_salade_t = 0.0f;
			s_salade_pas = s_salade_pas * 1.3f > 3.0f ? 3.0f : s_salade_pas * 1.3f;
			s_salade_graine = hasard( 0x7fffffff ) | 1;
			++s_txt_gen;
		}
	}
	for( int e = 0; e < NB_EV; ++e )
		if( s_ev_reste[e] > 0.0f )
		{
			if( e == EV_LAG ) s_ev_reste[e] = s_ev_duree[e] - (float)Tmr::ElapsedTime( s_lag_debut ) / 1000.0f;
			else s_ev_reste[e] -= dt;
			if( s_ev_reste[e] <= 0.0f ) { s_ev_reste[e] = 0.01f; ev_fin( e ); }
		}
	if( s_menu ) return;
	s_ev_prochain -= dt;
	if( s_ev_prochain > 0.0f ) return;
	Flux f( &s_x_chaos );	// seeded: the same code, the same picks
	s_ev_prochain = 8.0f + hasard( 33 );
	Game::CGoalManager *gm = Game::GetGoalManager();
	ev_lancer( gm );
	if( hasard( 100 ) < 25 ) ev_lancer( gm );	// a double
}

// CSkaterCareer::GetCheat (desktop_extras_glue.cpp desktop_chaos_cheat)
bool desktop_demented_cheat( uint32 cheat )
{
	if( !chaos_on()) return false;
	if( s_ev_reste[EV_MOON] > 0.0f && cheat == crc( "CHEAT_MOON" )) return true;
	if( s_ev_reste[EV_SPECIAL] > 0.0f && cheat == crc( "CHEAT_ALWAYS_SPECIAL" )) return true;
	if( s_ev_reste[EV_PERFECT] > 0.0f && ( cheat == crc( "CHEAT_PERFECT_RAIL" ) || cheat == crc( "CHEAT_PERFECT_MANUAL" ))) return true;
	return false;
}

extern "C" int desktop_chaos_gen( void ) { return s_txt_gen; }

// Heavy Ghosting event (Marcus): the frame blend turned way up, 0 = off.
// 0.9 keeps about a tenth of a second of trail: hard to read, still playable.
extern "C" float desktop_chaos_ghost( void )
{
	return ( chaos_on() && s_ev_reste[EV_FANTOME] > 0.0f && !s_menu ) ? 0.9f : 0.0f;
}

// shim_gl.cpp (the whole picture shakes: on foot, in a car, in cutscenes,
// dialogs) and CManual (balance): Earthquake's strength now, 0..1, easing in
// from its start and out to its end. Only the pause menu stops it.
extern "C" float desktop_chaos_seisme( void )
{
	if( !chaos_on() || s_ev_reste[EV_SEISME] <= 0.0f || s_en_pause || s_ev_duree[EV_SEISME] <= 0.0f ) return 0.0f;
	const float u = 1.0f - s_ev_reste[EV_SEISME] / s_ev_duree[EV_SEISME];
	const float q = sinf( 3.14159265f * u );
	return q > 0.0f ? q : 0.0f;
}

// shim_input_audio.cpp: Swapped Buttons (ollie <-> grind), not in menus
// shim_input_audio.cpp: the two buttons swapped (indices as s_noms_boutons)
extern "C" int desktop_chaos_echange( int *a, int *b )
{
	*a = s_echange_a; *b = s_echange_b;
	return chaos_on() && s_ev_reste[EV_ECHANGE] > 0.0f && !s_menu_seul;
}

// shim_gl.cpp: LAG!!! (Marcus): the frame rate wanders between 5 and 20 fps
// while it lasts (0 = off). Menus run normally.
extern "C" int desktop_chaos_lag( void )
{
	static int fps = 12;
	static unsigned n = 0;
	if( !chaos_on() || s_ev_reste[EV_LAG] <= 0.0f || s_menu_seul ) return 0;
	if( ++n % 4 == 0 )	// a new speed every few frames, so it stutters unevenly
	{
		fps += (int)( melanger( n * 0x9E3779B1u ^ s_graine_chaos ) % 9 ) - 4;
		if( fps < 5 ) fps = 5;
		if( fps > 20 ) fps = 20;
	}
	return fps;
}

extern "C" int desktop_chaos_boutons( void )
{
	return chaos_on() && s_ev_reste[EV_ECHANGE] > 0.0f && !s_menu_seul;
}

// p_music.cpp: YouTube-poop dialogue, ped and goal lines chopped up
extern "C" int desktop_chaos_ytp( void )
{
	return chaos_on() && s_ev_reste[EV_YTP] > 0.0f;
}

// Score::Land: a combo landed (Bounty)
extern "C" void desktop_demented_land( int score )
{
	if( !chaos_on() || s_ev_reste[EV_PRIME] <= 0.0f || score <= 0 ) return;
	if( s_prime_type == 0 && score >= s_prime_but ) prime_gagne();
	else if( s_prime_type == 2 ) { s_prime_fait += (float)score; if( s_prime_fait >= (float)s_prime_but ) prime_gagne(); }
}

// soundfx.cpp PlaySound: Sound Salad's swap seed, 0 when off
extern "C" unsigned int desktop_chaos_son_graine( void )
{
	if( chaos_on() && s_ev_reste[EV_SONS] > 0.0f ) return s_son_graine;
	// the Sound Salad randomizer: in play only, menus keep their sounds
	if( rando_on( MOD_R_SONS ) && !s_menu ) return melanger( s_rando_graine ^ 0x50a15a1du ) | 1;
	return 0;
}

// Word Salad: words of a text change places, and their letters get shuffled
static int salade( char *t, uint32 graine )
{
	const int n = (int)strlen( t );
	std::vector<int> deb, lon;
	for( int i = 0; i < n; )
	{
		if( t[i] == '\\' ) { i += 3; continue; }
		if( !(( t[i] >= 'A' && t[i] <= 'Z' ) || ( t[i] >= 'a' && t[i] <= 'z' ))) { ++i; continue; }
		const int d = i;
		while( i < n && (( t[i] >= 'A' && t[i] <= 'Z' ) || ( t[i] >= 'a' && t[i] <= 'z' ))) ++i;
		deb.push_back( d ); lon.push_back( i - d );
	}
	if( deb.empty()) return 0;
	uint32 h = graine;
	for( int i = 0; i < n; ++i ) h = ( h ^ (uint8)t[i] ) * 16777619u;
	struct R { uint32 x; uint32 operator()( uint32 m ) { x ^= x << 13; x ^= x >> 17; x ^= x << 5; return m ? x % m : 0; } } r = { h | 1 };
	std::string src( t );
	// the words, shuffled, put back into the slots of the same length
	std::vector<int> ordre( deb.size());
	for( size_t i = 0; i < ordre.size(); ++i ) ordre[i] = (int)i;
	for( int i = (int)ordre.size() - 1; i > 0; --i ) { const int k = (int)r( i + 1 ), x = ordre[i]; ordre[i] = ordre[k]; ordre[k] = x; }
	// rebuilt: the separators where they were, the words in the new order
	std::string o;
	int p = 0;
	for( size_t i = 0; i < deb.size(); ++i )
	{
		o.append( src, p, deb[i] - p );
		std::string w = src.substr( deb[ordre[i]], lon[ordre[i]] );
		// and its letters shuffled, two out of three times
		if( w.size() >= 3 && r( 3 ) != 0 )
			for( int k = (int)w.size() - 1; k > 0; --k ) { const int q = (int)r( k + 1 ); const char c = w[k]; w[k] = w[q]; w[q] = c; }
		o += w;
		p = deb[i] + lon[i];
	}
	o.append( src, p, std::string::npos );
	memcpy( t, o.c_str(), n );	// same letters, same length
	return 1;
}

// Word Salad (Marcus: "a schizo ramble", the shuffled words could still be
// pieced together): every word becomes one from this list, picked from the
// word itself, where it sits and the chapter's seed, so a redrawn text
// rambles the same way every frame. Case kept (CAPS, Capital, lower).
static const char *s_babil[] = { "skate", "board", "grind", "rail", "ledge", "bail", "combo", "trick", "deck", "wheels",
	"truck", "bearing", "griptape", "kickflip", "manual", "revert", "special", "gap", "spine", "vert", "street", "park",
	"pool", "bowl", "ramp", "quarter", "pipe", "stair", "curb", "bench", "fountain", "roof", "subway", "tunnel", "bridge",
	"warehouse", "factory", "garage", "alley", "dumpster", "hydrant", "cop", "taxi", "pigeon", "rat", "hotdog", "pizza",
	"burrito", "soda", "sneaker", "hoodie", "beanie", "mom", "dad", "brother", "dog", "cat", "goat", "alligator", "shark",
	"moon", "sun", "rain", "jersey", "sponsor", "contest", "trophy", "video", "camera", "tape", "magazine", "photo", "money",
	"wallet", "keys", "phone", "pager", "radio", "tv", "remote", "toaster", "spoon", "fork", "sock", "sandwich", "pickle",
	"mustard", "ketchup", "gravy", "bacon", "pancake", "cereal", "milk", "cheese", "teeth", "elbow", "knee", "ankle",
	"brain", "ghost", "angel", "devil", "wizard", "king", "queen", "clown", "robot", "alien", "cowboy", "pirate", "ninja",
	"they", "we", "you", "he", "she", "it", "nobody", "everybody", "somebody", "always", "never", "maybe", "again", "tomorrow",
	"yesterday", "forever", "now", "later", "inside", "outside", "under", "over", "behind", "around", "through", "backwards",
	"is", "was", "will", "can't", "won't", "should", "must", "might", "did", "does", "knows", "wants", "needs", "hates",
	"loves", "eats", "watches", "follows", "steals", "breaks", "builds", "burns", "sings", "screams", "whispers", "counts",
	"dreams", "remembers", "forgets", "listens", "lies", "runs", "jumps", "falls", "floats", "spins", "melts", "glows",
	"the", "a", "my", "your", "their", "every", "no", "one", "two", "seven", "hundred", "million", "last", "first", "only",
	"big", "small", "loud", "quiet", "wet", "dry", "hot", "cold", "red", "green", "blue", "yellow", "purple", "golden",
	"rotten", "frozen", "broken", "sticky", "invisible", "secret", "holy", "evil", "lucky", "cursed", "electric", "plastic",
	"wooden", "nervous", "sleepy", "hungry", "angry", "happy", "sorry", "crazy", "real", "fake", "true", "wrong", "right",
	"and", "but", "or", "because", "so", "if", "when", "then", "until", "unless", "while", "and then", "listen", "look",
	"wait", "stop", "go", "yes", "no", "why", "how", "what", "who", "where", "dude", "man", "bro", "sir", "ma'am", "buddy" };
static const int NB_BABIL = (int)( sizeof( s_babil ) / sizeof( s_babil[0] ));

// ... but words of trick names stay (Marcus: goals ask for tricks), from
// the PC scripts' trick names, lower case
static const char *s_mots_tricks[] = {
	"acid", "air", "airwalk", "american", "andrecht", "anti", "around", "assume", "axle", "back", "backflip",
	"backside", "balancer", "barrel", "beanplant", "bend", "benihana", "bert", "big", "bigspin", "bigspinflip", "bird",
	"blaster", "blunt", "bluntslide", "boardslide", "body", "boneless", "boneslide", "boot", "bs", "cab", "cannonball",
	"casper", "caveman", "chomp", "coffin", "comply", "crail", "crook", "crooked", "crookedcop", "crooks", "crossbone",
	"daffy", "darkslide", "dbl", "disaster", "double", "down", "drop", "eggplant", "elbow", "faction", "fakie",
	"fandangle", "fastplant", "feeble", "fingerflip", "fingerlfip", "fire", "fiveo", "flamingo", "flip", "flying",
	"focus", "foot", "front", "frontside", "fs", "gazelle", "ghetto", "grab", "grind", "guitar", "gymnast", "half",
	"handflip", "handstand", "hang", "hardflip", "head", "heel", "heelflip", "hippie", "hitter", "hurricane",
	"impossible", "indy", "invert", "inward", "it", "jackass", "japan", "judo", "jump", "kick", "kickflip", "late",
	"levitate", "lick", "lien", "lip", "lipslide", "madonna", "manual", "mctwist", "melon", "method", "moonwalk",
	"mute", "natas", "nollie", "north", "nose", "noseblunt", "nosebluntslide", "nosebone", "nosegrab", "nosegrind",
	"nosemanual", "nosepick", "noseslide", "ollie", "one", "overcrook", "overturn", "pivot", "plant", "pogo", "pop",
	"position", "pressure", "primo", "quad", "rail", "reemo", "reverse", "revert", "rock", "rocket", "rodeo", "roll",
	"russian", "rusty", "sacktap", "sad", "sal", "salad", "samba", "scanner", "scary", "seatbelt", "semi", "shifty",
	"shove", "shoveit", "shovit", "sit", "skitch", "skull", "slam", "slap", "slide", "smash", "smith", "spacewalk",
	"special", "spin", "spine", "spinner", "sproing", "squirrel", "stalefish", "stall", "sticker", "stiffy", "street",
	"swimmer", "switch", "switcheroo", "tag", "tail", "tailblock", "tailgrab", "tailslide", "tailwhip", "toe",
	"transfer", "tribute", "triple", "truck", "truckspin", "truckstand", "tuckknee", "tweak", "underflip", "varial",
	"wallie", "wallplant", "wallpush", "wallride", "wheel", "wrap" };
static const int NB_MOTS_TRICKS = (int)( sizeof( s_mots_tricks ) / sizeof( s_mots_tricks[0] ));

static bool mot_trick( const char *d, int l )
{
	for( int i = 0; i < NB_MOTS_TRICKS; ++i )
	{
		const char *w = s_mots_tricks[i];
		if( (int)strlen( w ) != l ) continue;
		int k = 0;
		while( k < l && ( d[k] | 0x20 ) == w[k] ) ++k;
		if( k == l ) return true;
	}
	return false;
}

// Word Salad, second layer (Marcus's "Hybrid Chaos Text" notes, 2026-11-14):
// now and then a whole line becomes a made-up sentence instead of shuffled
// words: mundane complaints, paranoid theories, the two mixed, odd
// anecdotes, rarely two sentences. Weights from thug.ini salad_mix
// (default 80 shuffled, 7, 5, 4, 3, 1). Picked from the line and the
// chapter's seed, so a redrawn line says the same thing. A sentence must
// fit in the line it replaces (lines are wrapped before this runs); short
// lines, numbers, button icons and trick names keep the plain shuffle.
extern "C" void desktop_salad_mix( int out[6] );	// desktop_runtime.cpp

// %s someone ordinary, %p someone or something suspicious, %o a thing,
// %l a place, %t a stretch of time, %n plural things, %c the chapter's
// recurring thing (the callback)
static const char *s_gen_gens[] = { "my landlord", "the bus driver", "my cousin", "the lady next door", "the night manager",
	"my dentist", "the guy at the deli", "the cashier", "my uncle", "the mailman", "the plumber", "my sister", "the crossing guard",
	"the ice cream man", "my roommate", "the substitute teacher", "the guy with the van", "the pharmacist", "your mom", "Gary" };
static const char *s_gen_louches[] = { "the government", "the pigeons", "Bigfoot", "the city council", "the guys in the gray van",
	"the satellites", "the weather people", "the Mothman", "the phone company", "the senator", "the raccoons", "the men in suits",
	"the lake monster", "the mayor", "the pentagon", "the squirrels", "the aliens", "the census people", "the bank", "the moon" };
static const char *s_gen_choses[] = { "the shopping cart", "the oranges", "the second refrigerator", "the toaster", "my yogurt",
	"the parking situation", "the microwave", "the garden hose", "a bag of ice", "the good scissors", "the lawn chairs", "the coupons",
	"the receipt", "the tupperware", "the ceiling fan", "the spare key", "the casserole", "the vending machine", "the left shoe",
	"the extension cord", "the fish tank", "the leaf blower", "the bread", "the thermostat", "the blender", "a rotisserie chicken" };
static const char *s_gen_lieux[] = { "the supermarket", "the car wash", "the laundromat", "the bowling alley", "the post office",
	"the DMV", "the gas station", "the dentist", "the parking lot", "the library", "the bus stop", "the mall", "the water tower",
	"the pet store", "the hardware store", "the storage unit" };
static const char *s_gen_temps[] = { "two hours", "all week", "since Tuesday", "forty minutes", "three days", "since March",
	"all morning", "eleven years" };
static const char *s_gen_pluriels[] = { "light bulbs", "mailboxes", "pigeons", "stop signs", "phone books", "shoelaces",
	"grocery bags", "lawn gnomes", "batteries", "napkins", "ducks", "paper towels" };

// ... and THUG's own text (pulled from the game's scripts, 2026-11-14):
// %g its things, %h its crowds, %k its places, %e its people, %q its
// shouts, %v its goal orders. %o %s %l draw from these more often than not.
static const char *s_jeu_choses[] = { "the cones", "the bottles", "the stolen items", "the awning", "the security cameras",
	"the stickers", "the marble", "the pointy thing", "the keys", "the tanks", "the insurance money", "the drycleaning",
	"the cash", "the burning taxi", "the best donuts", "the hangover cures", "the tapes", "the camo paint", "the colored wire",
	"the dropped cash", "the flower boxes", "the big bomb", "the phone kiosks", "the limo", "the flag", "the bells",
	"the house pieces", "the telephone poles", "the needle", "the leafblower", "the footage", "the icing", "the chopper",
	"the toilet paper", "the oxygen canister", "the raw eggs", "the pink stuff", "the nuts", "the luggage", "the vending machine",
	"the Slam City T-shirts", "the band's instruments", "the scrap", "the shish kabob" };
static const char *s_jeu_foules[] = { "the hotel manager", "the leafblower guy", "the local dealers", "the guards", "the cops",
	"the locals", "the security guard", "the gardener", "the shoe guys", "the team photographer", "the punks", "the thief",
	"the workers", "the sponsors", "the bikini girls", "the pros", "the other vendors", "the nut vendors", "the poodles",
	"the little dogs", "the fuzz", "the recruiter", "the frat guys" };
static const char *s_jeu_lieux[] = { "the bridge", "the tower", "the pool", "the rooftops", "the river", "the broadcast tower",
	"the museum", "the underground", "the old neighborhood", "the drawbridge", "the amphitheatre", "the pink hotel",
	"the beautiful island", "the skyway", "the station", "the frat building", "the alley", "the local skateshop",
	"the half pipe", "the sewer", "the killer banks", "the Vet", "the harbor", "the coal plant", "Moscow", "Jersey",
	"the hotel", "the copter", "the front porch" };
static const char *s_jeu_gens[] = { "Eric", "Muska", "Tony Hawk", "Stacy", "Jed", "Stew", "Todd", "Nadia", "Irina",
	"Svetlana", "Kalo", "Lariska", "Peralta", "Ollie", "Wallows", "the Recruiter" };
static const char *s_jeu_cris[] = { "Get up fool!", "Easy there Killer!", "Leap Of Faith!!!", "When Poodles Attack!",
	"Death by hot lava!", "Gator Bait!", "Who's your daddy?", "Whats that smell?", "I need toilet paper!", "Tastes Like Burning!",
	"Evil Tree!", "Mauled by little Dogs!", "NO TRAIN FOR YOU!", "Nut Vendors Unite!", "Raw eggs?", "Vitamin Z?",
	"Junk in da trunk!", "Litter Box Dive!", "Chihuahua Death!", "Grilled to perfection!", "Toasted toes!", "Squid Ink!",
	"Use the force!", "Stay in school!", "Don't do drugs!", "Learn to drive!", "You big drip!", "Wussin out?!?",
	"Get me outta here!", "Eeewww gross!", "Grandpas secret cure!", "Even more hair of the dog!", "Burnt to a crisp!",
	"Sand In Your Shoes!", "Who built that?!", "Who loaned you that board?", "Oops, did I drop that?", "Need more pink stuff!",
	"Bling Bling!!", "Ball Busted!", "Uh, Operation Deez what?", "Do you even feel pain?!?", "You wrinkled the clothes!",
	"Where you goin mister?", "Muska's on the move!", "Let's RAGE tonight!", "Go get some nuts!", "Shish kabob?" };
static const char *s_jeu_ordres[] = { "knock down the flower boxes", "knock down the security cameras", "find the leafblower guy",
	"get the best donuts", "get the hangover cures", "get the tapes", "follow the cash to the thief", "rescue Eric",
	"get your gear back from the fuzz", "find the band's instruments", "get girls to the party", "bring Nadia back",
	"bring Irina back here", "climb the hotel", "hit the vending machine", "collect the scrap", "get Svetlana",
	"get everyone to the premiere", "get onto the roof", "find more bikini girls", "get out of Russia", "chase them down",
	"hit all the piles", "stop that bus", "ditch it in the river", "get back to the party", "stay on the rooftops",
	"get your luggage and your shoes", "find a crowd", "get in line", "get to the copter", "get some air" };

static const char *s_gen_banal[] = {
	"%e borrowed %g and never gave it back.",
	"%h ate all of %g again.",
	"I asked %e to %v and he just left.",
	"%h won't stop saying %q",
	"You can't just leave %o there and expect everyone to understand.",
	"I specifically asked them not to bring %o.",
	"Nobody has explained what happened to %o.",
	"%s still owes me for %o.",
	"I waited %t for %o.",
	"Who keeps moving %o?",
	"%s said %o was fine. It was not fine.",
	"That's three times this week with %o.",
	"I'm not mad about %o. I'm disappointed.",
	"We had one rule about %o.",
	"Don't let %s near %o.",
	"%s brought %o to %l again.",
	"Why is %o warm?",
	"I paid for %o. Twice.",
	"Somebody ate %o and I know who.",
	"They closed %l. Where am I supposed to go?",
	"%o is not a gift.",
	"I've been on hold %t.",
	"Ask %s what happened at %l.",
	"I put %o back. Somebody moved it.",
};
static const char *s_gen_parano[] = {
	"%h work for %p. Look at %g.",
	"%k has a basement. Ask %e.",
	"%p hid %g under %k.",
	"%p has been replacing our %n with slightly different ones.",
	"%p has been meeting behind %l.",
	"My neighbor says %s isn't the same person anymore.",
	"%p knows about %l.",
	"Ask yourself why %p needs that many %n.",
	"There were lights over %l again.",
	"%p was here before %l was.",
	"They don't want you to know %p can swim.",
	"%p has been counting the %n.",
	"I saw %p at %l. Nobody believes me.",
	"%p doesn't sleep. It waits.",
	"Follow the %n. That's all I'm saying.",
	"%l has a basement. Why does it need a basement?",
	"%p bought every %o in the state.",
	"That's not fog. That's %p.",
	"%p has been listening %t.",
};
static const char *s_gen_mixte[] = {
	"Last thing %e said to me: %q",
	"%e told me to %v. I'm not doing that.",
	"%p wants me to %v.",
	"Why does %e need me to %v?",
	"I tried to %v once. Never again.",
	"%h have been meeting at %k.",
	"%e knows what happened to %g.",
	"%h keep yelling at %k: %q",
	"Don't ask %e about %g.",
	"%p has been watching %h.",
	"%p apparently has a problem with %o.",
	"%p has been changing the expiration dates on %o.",
	"I never said %o was involved.",
	"You think this is about %o? It's never been about %o.",
	"%p took %o and left a note.",
	"%s swears %p was in line at %l.",
	"%p wants %o back.",
	"Funny how %o shows up right after %p.",
	"%s works for %p. Look at %o.",
	"Don't tell %p about %o.",
	"%p has been sitting in %l with %o.",
	"%o was a warning from %p.",
};
static const char *s_gen_anecdote[] = {
	"I once saw %e at %k with %g.",
	"%e cried at %k. Not even sad, just cried.",
	"My cousin had to %v once. He's different now.",
	"There's a guy at %k who yells %q",
	"I once saw %s eat %o at %l.",
	"%l smells different on Tuesdays.",
	"My uncle had %o like that. He moved away.",
	"%s cried at %l. Not even sad, just cried.",
	"I lived above %l for a year. Never again.",
	"Every time I go to %l, %s is there.",
	"I had a dream about %o. It was right.",
	"%s taught me to drive at %l.",
	"I've had %o %t and it's still in the box.",
	"There's a guy at %l who sells %n.",
};

static int gen_choix( uint32 &h, int n ) { h = melanger( h + 0x9E3779B9u ); return (int)( h % (uint32)n ); }
#define GEN_N( a ) ((int)( sizeof( a ) / sizeof( a[0] )))

static void gen_phrase( const char *modele, uint32 &h, uint32 rappel, std::string &o )
{
	const size_t debut = o.size();
	std::string objet;	// one thing per sentence ("never been about %o" twice)
	for( const char *q = modele; *q; ++q )
	{
		if( *q != '%' || !q[1] ) { o += *q; continue; }
		const char c = *++q;
		if( c == 'o' || c == 'g' )
		{
			if( objet.empty())
			{
				// the chapter's thing turns up again now and then; game things
				// win most of the time (%g always)
				const bool jeu = c == 'g' || gen_choix( h, 100 ) < 60;
				if( gen_choix( h, 100 ) < 15 )
					objet = jeu ? s_jeu_choses[rappel % (uint32)GEN_N( s_jeu_choses )] : s_gen_choses[rappel % (uint32)GEN_N( s_gen_choses )];
				else
					objet = jeu ? s_jeu_choses[gen_choix( h, GEN_N( s_jeu_choses ))] : s_gen_choses[gen_choix( h, GEN_N( s_gen_choses ))];
			}
			o += objet;
		}
		else if( c == 's' )
		{
			const int r = gen_choix( h, 100 );
			o += r < 35 ? s_jeu_gens[gen_choix( h, GEN_N( s_jeu_gens ))] : r < 60 ? s_jeu_foules[gen_choix( h, GEN_N( s_jeu_foules ))] : s_gen_gens[gen_choix( h, GEN_N( s_gen_gens ))];
		}
		else if( c == 'p' ) o += s_gen_louches[gen_choix( h, GEN_N( s_gen_louches ))];
		else if( c == 'l' ) o += gen_choix( h, 100 ) < 60 ? s_jeu_lieux[gen_choix( h, GEN_N( s_jeu_lieux ))] : s_gen_lieux[gen_choix( h, GEN_N( s_gen_lieux ))];
		else if( c == 'k' ) o += s_jeu_lieux[gen_choix( h, GEN_N( s_jeu_lieux ))];
		else if( c == 'h' ) o += s_jeu_foules[gen_choix( h, GEN_N( s_jeu_foules ))];
		else if( c == 'e' ) o += s_jeu_gens[gen_choix( h, GEN_N( s_jeu_gens ))];
		else if( c == 'q' ) o += s_jeu_cris[gen_choix( h, GEN_N( s_jeu_cris ))];
		else if( c == 'v' ) o += s_jeu_ordres[gen_choix( h, GEN_N( s_jeu_ordres ))];
		else if( c == 't' ) o += s_gen_temps[gen_choix( h, GEN_N( s_gen_temps ))];
		else if( c == 'n' ) o += s_gen_pluriels[gen_choix( h, GEN_N( s_gen_pluriels ))];
		else { o += '%'; o += c; }
	}
	if( o.size() > debut && o[debut] >= 'a' && o[debut] <= 'z' ) o[debut] = (char)( o[debut] - 'a' + 'A' );
}

static const char *gen_modele( int cat, uint32 &h )
{
	switch( cat )
	{
	case 1: return s_gen_banal[gen_choix( h, GEN_N( s_gen_banal ))];
	case 2: return s_gen_parano[gen_choix( h, GEN_N( s_gen_parano ))];
	case 3: return s_gen_mixte[gen_choix( h, GEN_N( s_gen_mixte ))];
	default: return s_gen_anecdote[gen_choix( h, GEN_N( s_gen_anecdote ))];
	}
}

static bool mot_trick( const char *d, int l );

// 1 when the line in 't' was swapped for a made-up sentence
static int gen_ligne( char *t, int cap, uint32 graine )
{
	int l = 0, mots = 0;
	for( const char *p = t; *p; ++p, ++l )
	{
		if( *p == '\\' || ( *p >= '0' && *p <= '9' ) || *p == '\n' ) return 0;	// icons, colours, scores, timers
		if((( *p >= 'A' && *p <= 'Z' ) || ( *p >= 'a' && *p <= 'z' )) && ( p == t || p[-1] == ' ' ))
		{
			const char *d = p;
			while(( *d >= 'A' && *d <= 'Z' ) || ( *d >= 'a' && *d <= 'z' )) ++d;
			if( d - p >= 5 && mot_trick( p, (int)( d - p ))) return 0;	// goals asking for a trick keep its name
			++mots;
		}
	}
	if( l < 24 || mots < 4 ) return 0;
	int mix[6];
	desktop_salad_mix( mix );
	int total = 0;
	for( int i = 0; i < 6; ++i ) total += mix[i];
	if( total <= mix[0] ) return 0;
	uint32 h = graine ^ 0x7f4a7c15u;
	for( const char *p = t; *p; ++p ) h = ( h ^ (uint8)*p ) * 16777619u;
	h = melanger( h );
	int r = (int)( h % (uint32)total ), cat = 0;
	while( cat < 5 && r >= mix[cat] ) r -= mix[cat++];
	if( cat == 0 ) return 0;
	const uint32 rappel = melanger( graine ^ 0x2c1b3c6du );
	std::string o;
	for( int essai = 0; essai < 16; ++essai )
	{
		o.clear();
		if( cat == 5 )
		{
			// two sentences from two different kinds
			const int a = 1 + gen_choix( h, 4 );
			int b = 1 + gen_choix( h, 3 );
			if( b >= a ) ++b;
			gen_phrase( gen_modele( a, h ), h, rappel, o );
			o += ' ';
			gen_phrase( gen_modele( b, h ), h, rappel, o );
		}
		else gen_phrase( gen_modele( cat, h ), h, rappel, o );
		if( (int)o.size() <= l && (int)o.size() < cap ) break;
		o.clear();
	}
	if( o.empty()) return 0;
	memcpy( t, o.c_str(), o.size() + 1 );
	return 1;
}

static int babil( char *t, int cap, uint32 graine )
{
	if( gen_ligne( t, cap, graine )) return 1;
	std::string o;
	int mot = 0, change = 0;
	for( const char *p = t; *p; )
	{
		if( *p == '\\' ) { for( int k = 0; k < 3 && *p; ++k ) o += *p++; continue; }
		if( !(( *p >= 'A' && *p <= 'Z' ) || ( *p >= 'a' && *p <= 'z' ))) { o += *p++; continue; }
		const char *d = p;
		while(( *p >= 'A' && *p <= 'Z' ) || ( *p >= 'a' && *p <= 'z' ) || ( *p == '\'' && p[1] >= 'a' )) ++p;
		const int l = (int)( p - d );
		if( mot_trick( d, l )) { o.append( d, l ); ++mot; continue; }
		bool caps = l > 1, maj = d[0] >= 'A' && d[0] <= 'Z';
		for( int k = 0; k < l; ++k ) if( d[k] >= 'a' && d[k] <= 'z' ) caps = false;
		uint32 h = graine ^ (uint32)mot * 0x9E3779B1u;
		for( int k = 0; k < l; ++k ) h = ( h ^ (uint8)( d[k] | 0x20 )) * 16777619u;
		// a word no longer than the one it replaces (Marcus: lines ran out
		// of the dialogue box and off the goal list; they're wrapped before
		// this runs), and no more than 2 letters shorter when there's one
		int cand[NB_BABIL], nc = 0;
		for( int lo = l > 2 ? l - 2 : 1; !nc && lo >= 1; lo = lo > 1 ? 1 : 0 )
			for( int k = 0; k < NB_BABIL; ++k )
			{
				const int lw = (int)strlen( s_babil[k] );
				if( lw >= lo && lw <= l ) cand[nc++] = k;
			}
		if( !nc ) { o.append( d, l ); ++mot; continue; }
		const char *w = s_babil[cand[melanger( h ) % (uint32)nc]];
		for( int k = 0; w[k]; ++k )
		{
			char c = w[k];
			if(( caps || ( maj && k == 0 )) && c >= 'a' && c <= 'z' ) c = (char)( c - 'a' + 'A' );
			o += c;
		}
		++mot; change = 1;
	}
	if( !change ) return 0;
	const int n = (int)o.size() < cap - 1 ? (int)o.size() : cap - 1;
	memcpy( t, o.c_str(), n );
	t[n] = 0;
	return 1;
}

// SkaterCorePhysicsComponent: air gravity multiplier
extern "C" float desktop_demented_gravity( void )
{
	return ( chaos_on() && s_ev_reste[EV_HEAVY] > 0.0f ) ? 1.7f : 1.0f;
}

// Chaos: the field of view breathes.
extern "C" float desktop_chaos_fov( void )
{
	return 1.0f;	// Marcus: no screen effects, gameplay curveballs instead
}

// Chaos: a slow wave over the picture and colours drifting round the wheel.
extern "C" int desktop_chaos_dream( float *amp, float *t, float *teinte )
{
	return 0;	// Marcus: no wobble or hue drift
	*amp = 0.0035f * ( 0.6f + 0.4f * sinf( s_reve_t * 0.21f ));
	*t = s_reve_t;
	*teinte = 0.45f * sinf( s_reve_t * 0.11f );
	return 1;
}

extern "C" int desktop_noms_extra_count( int famille );		// custom_music.cpp: data\custom\(last-)names.txt
extern "C" const char *desktop_noms_extra( int famille, int i );

// Random Names: last names it knows (not "Way" or "Song": ordinary words)
static const char *s_noms_famille[] = { "Hawk", "Sparrow", "Margera", "Mullen", "Burnquist", "Vallely", "Reynolds",
	"Glifberg", "Saari", "Thomas", "Campbell", "Rowley", "Lasek", "Koston", "Muska", "Peralta", "Hosoi", "Caballero",
	"Rodriguez", "Steamer", "Sheckler", "Dyrdek", "Templeton", "Gonzalez", "Moore", "Sanchez", "Turbo", "Simmons", "Williams", "Gonzales", "Boulala", "Stanley", "Frehley", "Criss",
	"Flores", "Meronek", "Conley", "Kirks", "Russell", "Grebe", "Albright", "Wiser", "Kostelnik", "Gaskell", "Kopp",
	"Ikeda", "Kondo", "Okui", "Bremner", "Buchli", "Clements", "Fawler", "Slade", "Harlow", "Hancock", "Thornton",
	"Bartlett", "Kang", "Kelly", "Carrera", "Qbert", "Kaupas" };
static const int NB_NOMS_FAMILLE = (int)( sizeof( s_noms_famille ) / sizeof( s_noms_famille[0] ));

// Obscure / No Button Hints: a button that is a prompt stays (Marcus):
// "\m0 = Accept", "\b7/\b4 = Select", "\m5 to talk", "Press \m0 to
// continue". Trick and goal instructions lose theirs. 'q' = after the icon.
static bool invite( const char *q )
{
	if( q[0] == '/' && q[1] == '\\' && q[2] && q[3] ) q += 4;	// \b7/\b4
	while( *q == ' ' ) ++q;
	if( *q == '=' ) return true;
	static const char *s_suites[] = { "to talk", "to continue", "to quick start", "to skip", "to start", "to retry", "to accept", "to exit" };
	for( int i = 0; i < (int)( sizeof( s_suites ) / sizeof( s_suites[0] )); ++i )
		if( !strncmp( q, s_suites[i], strlen( s_suites[i] ))) return true;
	return false;
}

// Obscure / No Button Hints (Marcus: no leftover "[ + ]"): a run of button
// icons joined by + / , - goes whole, with the ( ) round it (the font draws
// them as brackets) and the space before it. Prompts ("\m0 = Accept", "to
// talk"...) keep theirs.
static bool est_icone( const char *q )
{
	return q[0] == '\\' && ( q[1] == 'b' || q[1] == 'B' || q[1] == 'm' || q[1] == 'M' || q[1] == 'k' || q[1] == 'K' ) && q[2];	// \k = a trick's key combo
}
static void sans_icones( const char *in, std::string &o )
{
	o.clear();
	for( const char *p = in; *p; )
	{
		if( *p == '\\' && !est_icone( p )) { for( int k = 0; k < 3 && *p; ++k ) o += *p++; continue; }
		// a run starts at an icon, or at "(" whose content is a run
		const char *d = p, *q = p;
		bool paren = false;
		if( *q == '(' ) { paren = true; ++q; while( *q == ' ' ) ++q; }
		if( !est_icone( q )) { o += *p++; continue; }
		const char *fin = q;
		int icones = 0;
		while( est_icone( q ))
		{
			++icones;
			q += 3;
			fin = q;
			const char *r = q;
			while( *r == ' ' ) ++r;
			if( *r == '+' || *r == '/' || *r == ',' || *r == '-' ) { ++r; while( *r == ' ' ) ++r; if( est_icone( r )) { q = r; continue; } }
			break;
		}
		if( invite( fin )) { o.append( d, fin - d ); p = fin; continue; }
		const char *apres = fin;
		if( paren )
		{
			const char *r = fin;
			while( *r == ' ' ) ++r;
			if( *r != ')' ) { o += *p++; continue; }	// "(" with more than buttons in it: left alone
			apres = r + 1;
		}
		while( !o.empty() && o[o.size() - 1] == ' ' && ( *apres == ' ' || *apres == 0 || *apres == '.' || *apres == ',' || *apres == '!' || *apres == '\\' )) o.erase( o.size() - 1 );
		// a long trick name wraps the key combo over two lines ("(\bd" / "+ \b2)"),
		// each line comes here alone: the "+" joining the halves goes too
		{
			size_t e = o.size();
			while( e > 0 && o[e - 1] == ' ' ) --e;
			if( e > 0 && ( o[e - 1] == '+' || o[e - 1] == '/' ))
			{
				--e;
				while( e > 0 && o[e - 1] == ' ' ) --e;
				o.erase( e );
			}
			const char *r = apres;
			while( *r == ' ' ) ++r;
			if(( *r == '+' || *r == '/' ) && ( r[1] == 0 || r[1] == ' ' || r[1] == ')' ))
			{
				++r;
				while( *r == ' ' ) ++r;
				if( *r == 0 || *r == ')' ) apres = r;
			}
		}
		p = apres;
	}
}

// Obscure: Marcus's rewrites of tutorial lines, applied to the whole text
// before it is split into lines and wrapped (NJ chapter 1 for now). "\n" in
// a pattern matches the game's two-character line break or a real one.
struct ObscurLigne { const char *de, *vers; };
static const ObscurLigne s_obscur_lignes[] = {
	// Help Eric hint box: buttons and the camera line go
	{ "\\b3 to Jump\\n\\bf to grab onto stuff\\n\\b7 to pull yourself up\\n\\mo to Re-Center Camera", "Jump\\nGrab onto stuff\\nPull yourself up" },
	{ "The Next Part should be on the house across the alley - jump(\\b3) to it and grab(\\bf) the gutter",
	  "The next part should be on the house across the alley - jump to it and grab the gutter" },
	// Eric's board hint, dropped with the line break or space before it
	{ "\\n(Tap \\mm to get on or off the board)", "" },
	{ " (Tap \\mm to get on or off the board)", "" },
	{ "(Tap \\mm to get on or off the board)", "" },
	{ "\\n(Tap \\mm to get\\non or off the board)", "" },
	{ "(Tap \\mm to get\\non or off the board)", "" },
};

// pattern 'pat' at s[i]? its "\n" also matches a real newline; 'l' = length matched
static bool obscur_egal( const std::string &s, size_t i, const char *pat, size_t &l )
{
	size_t j = i;
	for( const char *q = pat; *q; )
	{
		if( q[0] == '\\' && q[1] == 'n' )
		{
			if( j + 1 < s.size() + 1 && s.compare( j, 2, "\\n" ) == 0 ) j += 2;
			else if( j < s.size() && s[j] == '\n' ) j += 1;
			else return false;
			q += 2;
			continue;
		}
		if( j >= s.size() || s[j] != *q ) return false;
		++j; ++q;
	}
	l = j - i;
	return true;
}

static bool obscur_lignes( std::string &s )
{
	bool change = false;
	for( int k = 0; k < (int)( sizeof( s_obscur_lignes ) / sizeof( s_obscur_lignes[0] )); ++k )
	{
		const char c0 = s_obscur_lignes[k].de[0];
		for( size_t i = 0; i < s.size(); ++i )
		{
			if( s[i] != c0 && !( c0 == '\\' && s[i] == '\n' )) continue;
			size_t l;
			if( !obscur_egal( s, i, s_obscur_lignes[k].de, l )) continue;
			s.replace( i, l, s_obscur_lignes[k].vers );
			i += strlen( s_obscur_lignes[k].vers );
			change = true;
			--i;
		}
	}
	return change;
}

// TextElement.cpp: a text block's text, before it is split into lines
extern "C" int desktop_chaos_menu( void );
extern "C" int desktop_obscure_block( const char *in, char *out, int n )
{
	if( !in || n < 2 || !rando_on( MOD_OBSCURE ) || desktop_chaos_menu()) return 0;
	std::string s( in );
	if( !obscur_lignes( s )) return 0;
	strncpy( out, s.c_str(), n - 1 );
	out[n - 1] = 0;
	return 1;
}

// Chaos: people's names swapped for each other (the same swap all run), and
// now and then a word with two letters traded. Same input, same output, so
// text redrawn every frame doesn't flicker.
static int s_txt_jeu = 0;
extern "C" void desktop_chaos_jeu( int jeu ) { s_txt_jeu = jeu; }
extern "C" int desktop_chaos_menu( void )
{
	return Mdl::FrontEnd::Instance()->GamePaused() || element( crc( "current_menu_anchor" ));
}
extern "C" int desktop_chaos_text( const char *in, char *out, int n )
{
	const int jeu = s_txt_jeu;
	s_txt_jeu = 0;
	if( !in || n < 2 ) return 0;
	// Demented's own notices stay readable (lives, time, the red banners)
	static const char *s_propres[] = { "-1 LIFE", "+1 LIFE", "OUT OF TIME", "TIME EXTEND", "FRAGILE", "PERMA BAIL", "Missing trick", "EARTHQUAKE", "SWAPPED WITH", "LAG!!!", "\\c0\\c0" };
	for( int i = 0; i < (int)( sizeof( s_propres ) / sizeof( s_propres[0] )); ++i )
		if( strstr( in, s_propres[i] )) return 0;
	for( int e = 0; e < NB_EV; ++e )	// every Chaos label
	{
		const char *t = ev_texte( e );
		if( t && *t && strcmp( in, t ) == 0 ) return 0;
	}
	// Word Salad randomizer: words shuffled, one seed per chapter, in play
	// only (a paused menu is built while the game is paused, and stays plain)
	// a menu is checked now, not at the last update: its texts are made the
	// frame it opens
	const bool menu = !jeu && desktop_chaos_menu();	// text made in play stays scrambled under a menu
	const bool mots = rando_on( MOD_R_MOTS ) && !menu;
	// ... and every known name becomes one from the pool (the stock list +
	// data\custom\names.txt), one seed per chapter, menus included
	const bool noms = rando_on( MOD_R_MOTS );
	const bool chaos = chaos_on();
	// Obscure modifier: button icons blanked in play (menus keep theirs)
	// (Demented's pause doesn't pause: a menu on screen counts too)
	const bool obscur = rando_on( MOD_OBSCURE ) && !menu;
	if( !chaos && !noms && !obscur )
	{
		if( !mots ) return 0;
		strncpy( out, in, n - 1 );
		out[n - 1] = 0;
		return babil( out, n, melanger( s_rando_graine ^ 0x3c6e1a5bu ) | 1 );
	}
	int o = 0, change = 0;
	const char *p = in;
	std::string net;
	if( obscur || ( chaos && s_ev_reste[EV_BOUTONS] > 0.0f ))
	{
		sans_icones( in, net );
		if( net != in ) { change = 1; p = net.c_str(); }
	}
	while( *p && o < n - 1 )
	{
		if( *p == '\\' )
		{
			// No Button Hints event: \bN / \mN icons become "?"
			if((( chaos && s_ev_reste[EV_BOUTONS] > 0.0f ) || obscur ) && ( p[1] == 'b' || p[1] == 'B' || p[1] == 'm' || p[1] == 'M' ) && p[2]
			 && !invite( p + 3 ))
			{
				out[o++] = ' ';	// blank, not "?" (Marcus)
				p += 3;
				change = 1;
				continue;
			}
			for( int k = 0; k < 3 && *p && o < n - 1; ++k ) out[o++] = *p++;
			continue;
		}
		// brackets go too: ( ) are drawn as [ ] by the font, and with the
		// buttons gone they only frame leftovers ("(Tap to get on or off the board)")
		if(( obscur || ( chaos && s_ev_reste[EV_BOUTONS] > 0.0f )) && ( *p == '[' || *p == ']' || *p == '(' || *p == ')' ))
		{
			++p; change = 1;
			if( o > 0 && out[o - 1] == ' ' && ( *p == ' ' || *p == 0 )) --o;	// no double space left behind
			continue;
		}
		if( !(( *p >= 'A' && *p <= 'Z' ) || ( *p >= 'a' && *p <= 'z' )))
		{
			out[o++] = *p++;
			continue;
		}
		const char *d = p;
		while(( *p >= 'A' && *p <= 'Z' ) || ( *p >= 'a' && *p <= 'z' )) ++p;
		const int l = (int)( p - d );
		const char *rempl = NULL;
		bool majuscules = l > 1;
		for( int k = 1; k < l; ++k ) if( d[k] >= 'a' ) majuscules = false;
		for( int i = 0; ( chaos || noms ) && i < NB_NOMS_CHAOS && !rempl; ++i )	// not for Obscure alone
		{
			const char *nm = s_noms_chaos[i];
			if( (int)strlen( nm ) != l ) continue;
			// Random Names: Peralta and Muska are last names, they get one
			bool famille = false;
			for( int j = 0; noms && j < NB_NOMS_FAMILLE && !famille; ++j ) famille = !strcmp( nm, s_noms_famille[j] );
			if( famille ) continue;
			bool ok = true;
			for( int k = 0; k < l && ok; ++k )
			{
				char c = d[k];
				if( majuscules && c >= 'A' && c <= 'Z' && k > 0 ) c = (char)( c - 'A' + 'a' );
				ok = c == nm[k];
			}
			if( ok )
			{
				if( noms )
				{
					const int nx = desktop_noms_extra_count( 0 );
					const uint32 h = melanger((uint32)i * 0x9E3779B1u ^ s_rando_graine ^ 0x1f83d9abu );
					// a name about as long (text is wrapped before this runs)
					for( int essai = 0; essai < 24 && !rempl; ++essai )
					{
						const uint32 k = melanger( h + (uint32)essai * 0x9E3779B9u ) % (uint32)( NB_NOMS_CHAOS + nx );
						rempl = k < (uint32)NB_NOMS_CHAOS ? s_noms_chaos[k] : desktop_noms_extra( 0, (int)k - NB_NOMS_CHAOS );
						if( rempl && (int)strlen( rempl ) > l + 1 ) rempl = NULL;
					}
					if( !rempl ) rempl = s_noms_chaos[i];
				}
				else rempl = s_noms_chaos[s_perm_noms[i]];
			}
		}
		for( int i = 0; noms && i < NB_NOMS_FAMILLE && !rempl; ++i )
		{
			const char *nm = s_noms_famille[i];
			if( (int)strlen( nm ) != l ) continue;
			bool ok = true;
			for( int k = 0; k < l && ok; ++k )
			{
				char c = d[k];
				if( majuscules && c >= 'A' && c <= 'Z' && k > 0 ) c = (char)( c - 'A' + 'a' );
				ok = c == nm[k];
			}
			if( !ok ) continue;
			const int nx = desktop_noms_extra_count( 1 );
			const uint32 h = melanger((uint32)i * 0x85ebca6bu ^ s_rando_graine ^ 0x5be0cd19u );
			for( int essai = 0; essai < 24 && !rempl; ++essai )
			{
				const uint32 k = melanger( h + (uint32)essai * 0x9E3779B9u ) % (uint32)( NB_NOMS_FAMILLE + nx );
				rempl = k < (uint32)NB_NOMS_FAMILLE ? s_noms_famille[k] : desktop_noms_extra( 1, (int)k - NB_NOMS_FAMILLE );
				if( rempl && (int)strlen( rempl ) > l + 1 ) rempl = NULL;
			}
			if( !rempl ) rempl = nm;
		}
		if( rempl )
		{
			for( int k = 0; rempl[k] && o < n - 1; ++k )
			{
				char c = rempl[k];
				if( majuscules && c >= 'a' && c <= 'z' ) c = (char)( c - 'a' + 'A' );
				out[o++] = c;
			}
			change = 1;
			continue;
		}
		uint32 h = s_graine_chaos;
		for( int k = 0; k < l; ++k ) h = ( h ^ (uint8)d[k] ) * 16777619u;
		const int debut = o;
		for( int k = 0; k < l && o < n - 1; ++k ) out[o++] = d[k];
		if( chaos && l >= 5 && ( h % 100 ) < 5 && o - debut == l )
		{
			const int a = 1 + (int)(( h >> 8 ) % ( l - 2 )), b = a + 1;
			const char x = out[debut + a]; out[debut + a] = out[debut + b]; out[debut + b] = x;
			change = 1;
		}
	}
	out[o] = 0;
	if( s_ev_reste[EV_SCRAMBLE] > 0.0f ) { if( salade( out, s_salade_graine )) change = 1; }
	else if( mots && babil( out, n, melanger( s_rando_graine ^ 0x3c6e1a5bu ) | 1 )) change = 1;
	return change;
}

void desktop_demented_bail( void )
{
	if( !s_run.actif || s_run.fini ) return;
	Mdl::Skate *sk = Mdl::Skate::Instance();
	if( !sk->GetGameMode()->IsTrue( CRCD( 0x1ded1ea4, "is_career" ))) return;
	++s_run.bails;
	if( s_run.mods[MOD_PERMA] || ( chaos_on() && s_ev_reste[EV_PERMA] > 0.0f )) { game_over( "You bailed." ); return; }
	// Fragile (Marcus): every bail costs a life (also the Chaos event).
	if( s_run.mods[MOD_FRAGILE] || ( chaos_on() && s_ev_reste[EV_FRAGILE] > 0.0f ))
	{
		--s_run.vies;
		if( s_run.vies <= 0 ) { s_run.vies = 0; game_over( "Out of lives." ); return; }
		panneau( "-1 LIFE", "HUDtrickslopC", 0, 128, 50, 40 );	// life lost sound (Marcus)
		s_run.nouveau = true;	// lives are skaters: a new one is dealt
	}
}

// goal_time: the goal's own time limit in seconds, 0 when it has none
void desktop_demented_goal( bool won, int goal_time )
{
	if( !s_run.actif || s_run.fini ) return;
	if( won )
	{
		++s_run.gagnes;
		float s = TE_GOAL_SANS;
		if( goal_time > 0 )
		{
			s = 30.0f + goal_time * 0.5f;
			if( s < TE_GOAL_MIN ) s = TE_GOAL_MIN;
			if( s > TE_GOAL_MAX ) s = TE_GOAL_MAX;
		}
		temps_plus( (float)(int)s, "TIME EXTEND" );
		return;
	}
	++s_run.perdus;
	if( !s_run.mods[MOD_LIVES] ) return;
	--s_run.vies;
	if( s_run.vies <= 0 ) { s_run.vies = 0; game_over( "Out of lives." ); return; }
	char t[64];
	snprintf( t, sizeof( t ), "-1 LIFE" );
	panneau( t, "HUDtrickslopC", 0, 128, 50, 40 );
	s_run.nouveau = true;	// lives are skaters: a new one is dealt
}

// Binding a trick in Demented: never over a starter trick.
bool desktop_demented_bind_ok( bool special, int index, uint32 key_combo )
{
	if( !s_run.actif ) return true;
	Obj::CSkaterProfile *p = Mdl::Skate::Instance()->GetCurrentProfile();
	if( special )
	{
		if( index < 0 || index >= (int)p->GetNumSpecialTrickSlots()) return true;
		Obj::SSpecialTrickInfo inf = p->GetSpecialTrickInfo( index );
		if( inf.IsUnassigned()) return true;
		return !est_depart( 0x80000000u | index, inf.m_TrickName );
	}
	const uint32 t = trick_a( p->GetTrickMapping( crc( "trick_mapping" )), key_combo );
	return !t || !est_depart( key_combo, t );
}

static bool donne_skater( bool en_jeu );	// the deal, below

namespace Mdl
{
void DesktopDementedUpdate( Skate &mdl )
{
	if( !s_run.actif ) return;
	Game::CGameMode *mode = mdl.GetGameMode();
	const uint32 niveau = mdl.m_cur_level;
	const bool menu = niveau == CRCD( 0x9f2bafb7, "load_skateshop" ), cas = niveau == crc( "load_cas" );
	const bool histoire = mode && !mode->IsFrontEnd() && mode->IsTrue( CRCD( 0x1ded1ea4, "is_career" ));
	// Until the deal (after the intro, in the create-a-skater level) the run
	// only exists in the menus; anywhere else (a loaded story) it's gone.
	if( !s_run.skater ) { if( !menu && !cas ) fin_run(); return; }
	// Back at the main menu, or out of the story: the run is over.
	if( menu || ( !histoire && !cas )) { fin_run(); return; }
	if( cas ) return;
	// diagnostics: what the goal manager holds 10 s into each level
	{
		static float t_niv = 0.0f;
		if( niveau != s_niv_log ) { s_niv_log = niveau; t_niv = 0.0f; }
		else if( t_niv >= 0.0f )
		{
			t_niv += Tmr::FrameLength();
			if( t_niv > 10.0f )
			{
				t_niv = -1.0f;
				Game::CGoalManager *gm = Game::GetGoalManager();
				int n = gm ? gm->GetNumGoals() : -1, verr = 0;
				for( int i = 0; gm && i < n; ++i ) { Game::CGoal *g = gm->GetGoalByIndex( i ); if( g && g->IsLocked()) ++verr; }
				VLOG( "DSK", "demented: level %08x, %d goals (%d locked, %d active), skater %08x", niveau, n, verr,
					gm ? gm->GetNumActiveGoals() : -1, s_run.skater );
				// each goal: why it might not be offered (giver missing, locked, ...)
				for( int i = 0; gm && i < n; ++i )
				{
					Game::CGoal *g = gm->GetGoalByIndex( i );
					if( !g ) continue;
					uint32 trig = 0;
					if( g->GetParams()) g->GetParams()->GetChecksum( crc( "trigger_obj_id" ), &trig, Script::NO_ASSERT );
					const bool vivant = trig && Obj::CCompositeObjectManager::Instance()->GetObjectByID( trig ) != NULL;
					VLOG( "DSK", "  goal %s: locked %d active %d won %d mini %d giver %s %s", Script::FindChecksumName( g->GetGoalId()),
						g->IsLocked(), g->IsActive(), g->HasWonGoal(), g->IsMinigame(), trig ? Script::FindChecksumName( trig ) : "-",
						trig ? ( vivant ? "here" : "MISSING" ) : "" );
				}
			}
		}
	}
	const bool pause = Mdl::FrontEnd::Instance()->GamePaused();
	// cutscenes and goal intro cams run through the movie managers: they don't
	// count, and the clock is hidden while they play
	const bool film = ( mdl.GetMovieManager() && mdl.GetMovieManager()->IsRolling())
		|| ( mdl.GetObjectAnimManager() && mdl.GetObjectAnimManager()->IsRolling());
	float dt = Tmr::FrameLength();
	if( dt > 0.1f ) dt = 0.1f;	// a load or hitch is not skating time
	if( !pause && !s_run.fini ) s_run.t += dt;
	// Time Extend's clock waits for the first goal (Marcus)
	if( s_run.mods[MOD_TIME] && !s_run.horloge )
	{
		Game::CGoalManager *gm = Game::GetGoalManager();
		for( int i = 0; gm && i < gm->GetNumGoals() && !s_run.horloge; ++i )
		{
			Game::CGoal *g = gm->GetGoalByIndex( i );
			if( g && g->IsActive()) s_run.horloge = true;
		}
	}
	// the clock stops in cutscenes and while someone talks (Marcus)
	const bool dialogue = element( crc( "dialog_box_anchor" )) || element( crc( "goal_start_dialog" )) || element( crc( "speech_box_anchor" ));
	if( !pause && !film && !dialogue && !s_run.fini && s_run.mods[MOD_TIME] && s_run.horloge )
	{
		const float avant = s_run.reste;
		s_run.reste -= dt;
		// once the clock is red (under 15 s): the goal timers' beep, once a second
		if( s_run.reste > 0.0f && s_run.reste < 15.0f && (int)avant > (int)s_run.reste )
			Script::RunScript( CRCD( 0xcfc7c3ad, "timer_runout_beep" ));
		if( s_run.reste <= 0.0f )
		{
			s_run.reste = 0.0f;
			// mid-goal (Marcus): the goal is failed, and the failed goal
			// takes the life (desktop_demented_goal), not the clock
			uint32 en_cours = 0;
			Game::CGoalManager *gm = Game::GetGoalManager();
			for( int i = 0; gm && i < gm->GetNumGoals() && !en_cours; ++i )
			{
				Game::CGoal *g = gm->GetGoalByIndex( i );
				if( g && g->IsActive()) en_cours = g->GetGoalId();
			}
			if( en_cours )
			{
				VLOG( "DSK", "demented: out of time in goal %s, goal failed", Script::FindChecksumName( en_cours ));
				s_run.reste = TE_RECHARGE;
				gm->LoseGoal( en_cours );
			}
			else if( s_run.mods[MOD_LIVES] && s_run.vies > 1 )
			{
				--s_run.vies;
				s_run.reste = TE_RECHARGE;
				char t[64];
				snprintf( t, sizeof( t ), "OUT OF TIME -1 LIFE" );
				panneau( t, "HUDtrickslopC", 0, 128, 50, 40 );
				s_run.nouveau = true;
			}
			else { if( s_run.mods[MOD_LIVES] ) s_run.vies = 0; game_over( "Out of time." ); }
		}
	}
	if( !pause ) s_reve_t += dt;
	{
		// a menu opening or closing: texts redone (Obscure, Word Salad spare menus)
		const bool m = pause || element( crc( "current_menu_anchor" ));
		if( m != s_menu_seul ) ++s_txt_gen;
		s_menu_seul = m;
	}
	s_en_pause = pause;
	s_menu = pause || element( crc( "current_menu_anchor" )) || element( crc( "dialog_box_anchor" ))
		|| element( crc( "goal_start_dialog" )) || element( crc( "speech_box_anchor" ));
	// Chaos: curveballs at random times
	if( s_run.mods[MOD_CHAOS] && !s_run.fini ) chaos_maj( dt, pause, film );
	else chaos_tout_finir();
	// Lives are skaters (Marcus's pick): after a lost life, a new random
	// skater, once nothing is running (no goal, menu, cutscene or bail)
	if( s_run.nouveau && !s_run.fini && !pause && !film && !s_menu )
	{
		Game::CGoalManager *gm = Game::GetGoalManager();
		Obj::CSkater *sk = mdl.GetLocalSkater();
		Obj::CSkaterStateComponent *st = sk ? GetSkaterStateComponentFromObject( sk ) : NULL;
		if(( !gm || gm->GetNumActiveGoals() == 0 ) && st && !st->GetFlag( Obj::IS_BAILING ) && st->GetState() == Obj::GROUND && !st->GetDriving())
		{
			s_run.nouveau = false;
			donne_skater( true );
		}
	}
	// chapter 26: a failed pro challenge comes straight back (its menu, only it on it)
	if( s_run.pro_retry > 0.0f && !s_run.fini && !s_run.nouveau && !pause && !film && !s_menu )
	{
		Game::CGoalManager *gm = Game::GetGoalManager();
		if( !gm || gm->GetNumActiveGoals() == 0 ) s_run.pro_retry -= dt;
		if( s_run.pro_retry <= 0.0f )
		{
			s_run.pro_retry = 0.0f;
			if( chapitre_pros() && pro_courant()) Script::SpawnScript( "desktop_demented_pro_retry" );
		}
	}
	if( film ) { hud_off(); return; }

	// Run clock bottom right, with lives when they're on.
	if( !element( crc( "desktop_demented_hud" )))
	{
		Script::RunScript( "desktop_demented_hud_create" );
		s_run.hud = element( crc( "desktop_demented_hud" )) != NULL;
		s_hud_neuf = true;
	}
	char t[48], c[32];
	const bool compte = s_run.mods[MOD_TIME];
	temps( c, sizeof( c ), compte ? s_run.reste + 0.999f : s_run.t );
	Front::CTextElement *e = (Front::CTextElement *)element( crc( "desktop_demented_time" ));
	if( e )
	{
		e->SetText( compte ? c : " " );	// only with Time Extend (Marcus)
		// Time Extend: brighter, then red over the last 15 seconds
		Image::RGBA col( 128, 128, 128, compte ? 100 : 70 );
		if( compte && s_run.reste < 15.0f ) col = Image::RGBA( 128, 24, 16, 120 );
		e->SetRGBA( col );
	}
	// Lives: the goal givers' spinning star, one per life, stacked up the
	// left side from the bottom (Marcus), 9 at most. Rebuilt only when the
	// count or the colour changes (Mirror is handled by the projection).
	{
		enum { ETOILES_MAX = 9 };
		static int s_n = -1;
		static int s_miroir = -1;
		static uint32 s_coul = 0xffffffff;
		const int n = s_run.mods[MOD_LIVES] ? ( s_run.vies > 0 ? s_run.vies : 0 ) : 0;
		const int miroir = 0;
		const bool hud = s_run.hud;
		// bright Frankenstein green by default,
		// a random hue with Random Colours
		float r = 0.36f, g = 0.85f, b = 0.40f;	// brighter Frankenstein green (Marcus's swatch, ~78,185,89)
		if( rando_on( MOD_R_COULEURS )) { r = 1.0f; g = 0.0f; b = 0.0f; desktop_rando_teinte( 0x510e527f, &r, &g, &b ); }
		const uint32 coul = ((uint32)( r * 128.0f ) << 16 ) | ((uint32)( g * 128.0f ) << 8 ) | (uint32)( b * 128.0f );
		if( s_hud_neuf || n != s_n || miroir != s_miroir || coul != s_coul )
		{
			for( int i = 0; i < ETOILES_MAX; ++i )
			{
				char id[40];
				snprintf( id, sizeof( id ), "desktop_demented_star%d", i );
				Script::CStruct p;
				p.AddChecksum( "id", crc( id ));
				if( i < n && hud )
				{
					// Inside the TV border (2D y runs -16..464 on screen), a few
					// units from its left and bottom edges, then upwards.
					p.AddPair( "pos", 22.0f, 450.0f - 25.0f * (float)i );
					Script::CArray *a = new Script::CArray;
					a->SetSizeAndType( 4, ESYMBOLTYPE_INTEGER );
					a->SetInteger( 0, (int)( r * 128.0f )); a->SetInteger( 1, (int)( g * 128.0f ));
					a->SetInteger( 2, (int)( b * 128.0f )); a->SetInteger( 3, 128 );
					p.AddArrayPointer( "rgba", a );
					p.AddFloat( "AngleY", (float)i * 0.6f );	// not all facing the same way
				}
				Script::RunScript( "desktop_demented_star", &p );
			}
			s_hud_neuf = false; s_n = n; s_miroir = miroir; s_coul = coul;
		}
	}
}
} // namespace Mdl

// --- script functions ----------------------------------------------------------------

namespace CFuncs
{

// @script | DesktopDemented | desktop: true while a Demented run is going
bool ScriptDesktopDemented( Script::CStruct *pParams, Script::CScript *pScript )
{
	return s_run.actif;
}
} // namespace CFuncs

bool desktop_demented_on( void ) { return s_run.actif; }	// desktop_daynight.cpp
uint32 desktop_rush_ped( void ) { return s_rush_n ? s_rush_id : 0; }	// desktop_peds.cpp: the Ped Rush ped doesn't react

namespace CFuncs
{

// @script | DesktopDementedToggle | desktop: flips Demented modifier i (0 Perma Bail, 1 Zero, 2 Lives, 3 Time Extend, 4 Fragile, 5 Obscure, 6 Mirror, 7 Chaos, 8 Surprise)
bool ScriptDesktopDementedToggle( Script::CStruct *pParams, Script::CScript *pScript )
{
	int i = -1;
	pParams->GetInteger( crc( "i" ), &i, Script::NO_ASSERT );
	int v = -1;
	if( pParams->GetInteger( crc( "set" ), &v, Script::NO_ASSERT ) && i >= 0 && i < NB_MODS && i != MOD_LIVES )
		s_arme[i] = v != 0;		// SURPRISE ME! / Start Run
	else if( i >= 0 && i < NB_MODS && i != MOD_LIVES ) s_arme[i] = !s_arme[i];	// lives are always on
	lier_mods( s_arme, i );
	return true;
}

// @script | DesktopDementedText | desktop: adds text0..text8 ("Perma Bail: Off" ...)
bool ScriptDesktopDementedText( Script::CStruct *pParams, Script::CScript *pScript )
{
	for( int i = 0; i < NB_MODS; ++i )
	{
		char n[16], t[64];
		snprintf( n, sizeof( n ), "text%d", i );
		snprintf( t, sizeof( t ), "%s", s_mod_noms[i] );	// on/off shown by colour (Marcus)
		pScript->GetParams()->AddString( n, t );
	}
	char t[48];
	snprintf( t, sizeof( t ), "Seed: %s", s_code_choisi[0] ? s_code_choisi : "Random" );
	pScript->GetParams()->AddString( "seed_text", t );
	pScript->GetParams()->AddString( "seed_str", s_code_choisi[0] ? s_code_choisi : "RANDOM" );
	return true;
}

// @script | DesktopDementedSeed | desktop: string = the next run's seed code
// (RANDOM or empty = a random one); daily = the next run is today's Daily Run
bool ScriptDesktopDementedSeed( Script::CStruct *pParams, Script::CScript *pScript )
{
	if( pParams->ContainsFlag( crc( "daily" ))) { s_daily_arme = true; return true; }
	const char *t = NULL;
	if( !pParams->GetString( crc( "string" ), &t, Script::NO_ASSERT ) || !t ) return true;
	char c[24];
	int k = 0;
	for( ; *t && k < (int)sizeof( c ) - 1; ++t )
	{
		char x = *t;
		if( x >= 'a' && x <= 'z' ) x = (char)( x - 'a' + 'A' );
		if( x == ' ' ) continue;
		c[k++] = x;
	}
	c[k] = 0;
	if( !strcmp( c, "RANDOM" )) c[0] = 0;
	snprintf( s_code_choisi, sizeof( s_code_choisi ), "%s", c );
	VLOG( "DSK", "demented: seed code '%s'", s_code_choisi );
	return true;
}

// @script | DesktopDementedStart | desktop: a new story is a Demented run (set_career_difficulty)
bool ScriptDesktopDementedStart( Script::CStruct *pParams, Script::CScript *pScript )
{
	fin_run();
	// the run's code: picked, today's Daily Run, or a random one (shown in View Stats)
	s_run.daily = false;	// Daily Run removed (Marcus)
	s_daily_arme = false;
	if( s_code_choisi[0] ) snprintf( s_run.code, sizeof( s_run.code ), "%s", s_code_choisi );
	else
	{
		static const char abc[] = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789";
		for( int i = 0; i < 8; ++i ) s_run.code[i] = abc[hasard( 32 )];
		s_run.code[8] = 0;
	}
	s_run.graine = graine_de( s_run.code );
	s_x_run = sous_graine( s_run.graine, 1 );
	s_x_deal = sous_graine( s_run.graine, 2 );
	s_x_chaos = sous_graine( s_run.graine, 3 );
	Flux f( &s_x_run );
	s_run.actif = true;
	for( int i = 0; i < NB_MODS; ++i ) s_run.mods[i] = s_arme[i];
	s_run.mods[MOD_LIVES] = true;	// not a modifier (Marcus): every run has lives
	// Countdown is always on (Marcus 2026-11-10); the randomizers are toggles
	// again (2026-11-14); SURPRISE ME! removed
	s_run.mods[MOD_TIME] = true;
	s_run.mods[MOD_OBSCURE] = true;
	s_run.mods[MOD_SURPRISE] = false;
	lier_mods( s_run.mods, -1 );
	s_run.pro_n = 0; s_run.pro_retry = 0.0f;
	s_reve_t = 0.0f; s_flip_t = 0.0f; s_flip_suivant = 60.0f + hasard( 90 ); s_flip = false;
	chaos_tout_finir();
	s_ev_prochain = 15.0f + hasard( 30 );
	s_graine_chaos = hasard( 0x7fffffff ) | 1;
	s_niv_log = 0;
	s_rando_graine = hasard( 0x7fffffff ) | 1;
	s_modeles_graine = hasard( 0x7fffffff ) | 1;
	for( int i = 0; i < NB_NOMS_CHAOS; ++i ) s_perm_noms[i] = i;
	for( int i = NB_NOMS_CHAOS - 1; i > 0; --i ) { const int k = (int)hasard( i + 1 ), x = s_perm_noms[i]; s_perm_noms[i] = s_perm_noms[k]; s_perm_noms[k] = x; }
	s_run.skater = 0;
	s_run.nom[0] = 0;
	s_run.vies = 3;
	s_run.chapitre_max = -1;
	s_run.t = 0.0f;
	s_run.reste = TE_DEPART;
	s_run.horloge = false;
	s_run.gagne_temps = 0.0f;
	s_run.bails = s_run.gagnes = s_run.perdus = 0;
	s_run.fini = false;
	s_run.dialogue = false;
	s_run.nouveau = false;
	s_run.primes = 0;
	s_run.stats_gardees = false;
	s_run.depart_cles.clear(); s_run.depart_tricks.clear();
	Obj::CSkaterCareer *car = Mdl::Skate::Instance()->GetCareer();
	if( car )
	{
		if( s_run.mods[MOD_ZERO] ) car->SetGlobalFlag( 511 ); else car->UnSetGlobalFlag( 511 );
	}
	VLOG( "DSK", "demented: run code %s", s_run.code );
	VLOG( "DSK", "demented: new run, perma %d zero %d time %d fragile %d obscure %d mirror %d chaos %d surprise %d",
		s_run.mods[MOD_PERMA], s_run.mods[MOD_ZERO], s_run.mods[MOD_TIME], s_run.mods[MOD_FRAGILE],
		s_run.mods[MOD_OBSCURE], s_run.mods[MOD_MIRROR], s_run.mods[MOD_CHAOS], s_run.mods[MOD_SURPRISE] );
	return true;
}

// @script | DesktopDementedStop | desktop: any other new story ends a Demented run
bool ScriptDesktopDementedStop( Script::CStruct *pParams, Script::CScript *pScript )
{
	fin_run();
	return true;
}

// @script | DesktopDementedHidesGoal | desktop: true for a chapter 26 pro
// challenge that isn't the one dealt up now (goal_id, or pad_choose_params.goal_id)
bool ScriptDesktopDementedHidesGoal( Script::CStruct *pParams, Script::CScript *pScript )
{
	if( !chapitre_pros()) return false;
	uint32 id = 0;
	if( !pParams->GetChecksum( crc( "goal_id" ), &id, Script::NO_ASSERT ))
	{
		Script::CStruct *pc = NULL;
		if( !pParams->GetStructure( crc( "pad_choose_params" ), &pc, Script::NO_ASSERT ) || !pc
		 || !pc->GetChecksum( crc( "goal_id" ), &id, Script::NO_ASSERT )) return false;
	}
	return est_pro( id ) && id != pro_courant();
}

// Goal randomization (Marcus's 13 Nov list): goal scripts patched by
// custom_music.cpp call this for each value it rolls. It sets param 'name' in
// the calling script: the original ('def') outside Demented, else a roll fixed
// by the run's seed and 'key' (the same all run, whichever script asks).
//   lo/hi/step: a number (int, or a "1,250,000" string with fmt = "Get %s points")
//   cles = [...]: one of these checksums (a trick slot)
//   eric = start / eric: Eric's score race, his total grows evenly to a rolled
//   final (lo..hi) over 'time' seconds, set into 'name' as an int
static uint64 s_eric_t0 = 0;
static void milliers( char *o, size_t n, int v )
{
	char b[24]; snprintf( b, sizeof( b ), "%d", v );
	const int l = (int)strlen( b );
	size_t k = 0;
	for( int i = 0; i < l && k + 1 < n; ++i )
	{
		if( i && ( l - i ) % 3 == 0 && k + 1 < n ) o[k++] = ',';
		if( k + 1 < n ) o[k++] = b[i];
	}
	o[k] = 0;
}
bool ScriptDesktopDmGoal( Script::CStruct *pParams, Script::CScript *pScript )
{
	uint32 nom = 0;
	pParams->GetChecksum( crc( "name" ), &nom, Script::NO_ASSERT );
	if( !nom || !pScript || !pScript->GetParams()) return true;
	Script::CStruct *o = pScript->GetParams();
	const bool dm = s_run.actif && !s_run.fini;
	int cle = 0;
	pParams->GetInteger( crc( "key" ), &cle, Script::NO_ASSERT );
	const uint64 g = sous_graine( s_run.graine, 0x60A1ull + (uint64)cle );
	uint32 eric = 0;
	if( pParams->GetChecksum( crc( "eric" ), &eric, Script::NO_ASSERT ))
	{
		if( eric == crc( "start" )) { s_eric_t0 = Tmr::GetTime(); return true; }
		if( !dm ) return true;
		int lo = 175000, hi = 1050000, step = 5000; float duree = 60.0f;
		pParams->GetInteger( crc( "lo" ), &lo, Script::NO_ASSERT );
		pParams->GetInteger( crc( "hi" ), &hi, Script::NO_ASSERT );
		pParams->GetInteger( crc( "step" ), &step, Script::NO_ASSERT );
		pParams->GetFloat( crc( "time" ), &duree, Script::NO_ASSERT );
		if( step < 1 ) step = 1;
		const int fin = lo + (int)( g % (uint64)(( hi - lo ) / step + 1 )) * step;
		float f = (float)( Tmr::GetTime() - s_eric_t0 ) / 1000.0f / duree;
		if( f > 1.0f ) f = 1.0f;
		if( f < 0.0f ) f = 0.0f;
		int v = (int)( fin * f ) / 10 * 10;
		o->RemoveComponent( nom );
		o->AddInteger( nom, v );
		return true;
	}
	Script::CArray *cles = NULL;
	if( pParams->GetArray( crc( "cles" ), &cles, Script::NO_ASSERT ) && cles && cles->GetSize())
	{
		// a goal text built around the rolled slot: fmt's %k = that slot's
		// entry in the global struct 'carte' (its buttons), the rest kept
		const char *fmtk = NULL;
		if( pParams->GetString( crc( "fmt" ), &fmtk, Script::NO_ASSERT ) && fmtk )
		{
			const char *d = NULL;
			pParams->GetString( crc( "def" ), &d, Script::NO_ASSERT );
			o->RemoveComponent( nom );
			if( !dm ) { o->AddString( nom, d ? d : "" ); return true; }
			const uint32 v = cles->GetChecksum( (int)( g % cles->GetSize()));
			uint32 carte = 0;
			const char *k = "";
			pParams->GetChecksum( crc( "carte" ), &carte, Script::NO_ASSERT );
			Script::CStruct *st = carte ? Script::GetStructure( carte, Script::NO_ASSERT ) : NULL;
			if( st ) st->GetString( v, &k, Script::NO_ASSERT );
			std::string t;
			for( const char *q = fmtk; *q; ++q )
				if( q[0] == '%' && q[1] == 'k' ) { t += k ? k : ""; ++q; }
				else t += *q;
			o->AddString( nom, t.c_str());
			return true;
		}
		uint32 v = 0;
		pParams->GetChecksum( crc( "def" ), &v, Script::NO_ASSERT );
		if( dm ) v = cles->GetChecksum( (int)( g % cles->GetSize()));
		o->RemoveComponent( nom );
		Script::CArray *tab = NULL; int idx = -1;
		if( pParams->GetArray( crc( "tab" ), &tab, Script::NO_ASSERT ) && tab && tab->GetSize()
		 && pParams->GetInteger( crc( "idx" ), &idx, Script::NO_ASSERT ) && idx >= 0 && idx < (int)tab->GetSize())
		{	// key_combos = [ A X ]: the list again, X rolled
			Script::CArray a;
			a.SetSizeAndType( tab->GetSize(), ESYMBOLTYPE_NAME );
			for( uint32 i = 0; i < tab->GetSize(); ++i ) a.SetChecksum( i, (int)i == idx ? v : tab->GetChecksum( i ));
			// tout: every entry rolled, no slot twice while there are enough (Wedding Guest's photos)
			if( dm && pParams->ContainsFlag( crc( "tout" )))
			{
				std::vector<uint32> pris;
				for( uint32 i = 0; i < tab->GetSize(); ++i )
				{
					const uint32 n = cles->GetSize();
					uint32 r = (uint32)( sous_graine( g, 1 + i ) % n );
					for( uint32 e = 0; e < n && pris.size() < n; ++e, r = ( r + 1 ) % n )
					{
						bool deja = false;
						for( uint32 x : pris ) deja |= x == cles->GetChecksum( r );
						if( !deja ) break;
					}
					pris.push_back( cles->GetChecksum( r ));
					a.SetChecksum( i, cles->GetChecksum( r ));
				}
			}
			o->AddArray( nom, &a );
			return true;
		}
		if( pParams->ContainsFlag( crc( "tableau" )))	// key_combos = [ X ]
		{
			Script::CArray a;
			a.SetSizeAndType( 1, ESYMBOLTYPE_NAME );
			a.SetChecksum( 0, v );
			o->AddArray( nom, &a );
		}
		else o->AddChecksum( nom, v );
		return true;
	}
	// paire = (x,y): a RandomRange the game rolls each time (Slam City Jam),
	// in Demented x the chapter number (both ends, or the top only: haut)
	float px = 0.0f, py = 0.0f;
	if( pParams->GetPair( crc( "paire" ), &px, &py, Script::NO_ASSERT ))
	{
		int lo = (int)px, hi = (int)py;
		if( dm && pParams->ContainsFlag( crc( "chap" )))
		{
			Game::CGoalManager *gm = Game::GetGoalManager();
			int c = gm ? gm->GetCurrentChapter() + 1 : 1;
			if( c < 1 ) c = 1;
			hi *= c;
			if( !pParams->ContainsFlag( crc( "haut" ))) lo *= c;
		}
		if( hi < lo ) hi = lo;
		const uint32 r = ((uint32)rand() << 16 ) ^ ((uint32)rand() << 1 ) ^ (uint32)rand();
		const int v = lo + (int)( r % (uint32)( hi - lo + 1 ));
		o->RemoveComponent( nom );
		o->AddInteger( nom, v );
		VLOG( "DSK", "demented: goal range %d - %d -> %d", lo, hi, v );
		return true;
	}
	const char *fmt = NULL;
	pParams->GetString( crc( "fmt" ), &fmt, Script::NO_ASSERT );
	o->RemoveComponent( nom );
	// def may name a global (score = NY_HighScore_Score_Hard)
	uint32 gdef = 0; int idef = 0;
	pParams->GetInteger( crc( "def" ), &idef, Script::NO_ASSERT );
	if( pParams->GetChecksum( crc( "def" ), &gdef, Script::NO_ASSERT ) && gdef )
	{
		Script::CSymbolTableEntry *e = Script::Resolve( gdef );
		if( e && e->mType == ESYMBOLTYPE_INTEGER ) idef = e->mIntegerValue;
	}
	if( !dm )
	{
		const char *t = NULL;
		if( pParams->ContainsFlag( crc( "absent" ))) {}	// the goal's own default
		else if( pParams->GetString( crc( "def" ), &t, Script::NO_ASSERT )) o->AddString( nom, t );
		else if( gdef ) o->AddChecksum( nom, gdef );
		else o->AddInteger( nom, idef );
		return true;
	}
	int lo = 0, hi = 0, step = 1;
	pParams->GetInteger( crc( "lo" ), &lo, Script::NO_ASSERT );
	pParams->GetInteger( crc( "hi" ), &hi, Script::NO_ASSERT );
	pParams->GetInteger( crc( "step" ), &step, Script::NO_ASSERT );
	if( step < 1 ) step = 1;
	if( hi < lo ) hi = lo;
	int v = lo + (int)( g % (uint64)(( hi - lo ) / step + 1 )) * step;
	if( pParams->ContainsFlag( crc( "chap" )))
	{	// x the chapter number (contests, Marcus 2026-11-16): fixed, no roll
		Game::CGoalManager *gm = Game::GetGoalManager();
		const int c = gm ? gm->GetCurrentChapter() + 1 : 1;
		v = idef * ( c < 1 ? 1 : c );
	}
	int mul = 1, plus = 0;
	if( pParams->GetInteger( crc( "mul" ), &mul, Script::NO_ASSERT )) v *= mul;
	if( pParams->GetInteger( crc( "plus" ), &plus, Script::NO_ASSERT )) v += plus;
	if( fmt )
	{
		char n[24], t[160];
		milliers( n, sizeof( n ), v );
		const char *p = strstr( fmt, "%s" );
		if( p ) snprintf( t, sizeof( t ), "%.*s%s%s", (int)( p - fmt ), fmt, n, p + 2 );
		else snprintf( t, sizeof( t ), "%s", fmt );
		o->AddString( nom, t );
	}
	else o->AddInteger( nom, v );
	VLOG( "DSK", "demented: goal roll key %d = %d", cle, v );
	return true;
}

// @script | DesktopDementedIsOn | desktop: menu item id desktop_mod_<i>: is that modifier on
bool ScriptDesktopDementedIsOn( Script::CStruct *pParams, Script::CScript *pScript )
{
	uint32 id = 0;
	pParams->GetChecksum( crc( "id" ), &id, Script::NO_ASSERT );
	for( int i = 0; i < NB_MODS; ++i )
	{
		char n[24];
		snprintf( n, sizeof( n ), "desktop_mod_%d", i );
		if( crc( n ) == id ) return s_arme[i];
	}
	return false;
}

// @script | DesktopDementedNeedsDeal | desktop: true until the run's skater is dealt
bool ScriptDesktopDementedNeedsDeal( Script::CStruct *pParams, Script::CScript *pScript )
{
	return s_run.actif && !s_run.skater;
}

bool ScriptDesktopSelectSkaterLent( uint32 name );	// skfuncs.cpp

// @script | DesktopDementedDeal | desktop: deals the run a random skater (any but the created one)
bool ScriptDesktopDementedDeal( Script::CStruct *pParams, Script::CScript *pScript )
{
	if( !s_run.actif || s_run.skater ) return false;
	if( !donne_skater( false )) return false;
	pScript->GetParams()->AddString( "dealt_name", s_run.nom );
	return true;
}
} // namespace CFuncs

// the deal: a random skater (any but the created one, and not the one in
// play) with random 0-10 stats; en_jeu = mid-run, after a lost life
static bool donne_skater( bool en_jeu )
{
	Flux f( &s_x_deal );	// seeded
	Obj::CPlayerProfileManager *pm = ppm();
	// Marcus 2026-11-16: a random skater only with the Chaos randomizer on;
	// otherwise the run is played (every life) with the created skater
	// (random 0-10 stats since 2026-11-18)
	if( !s_run.mods[MOD_R_MONDE] && !s_run.mods[MOD_CHAOS] )
	{
		if( en_jeu ) return true;
		Obj::CSkaterProfile *c = pm->GetProfileTemplate( CRCD( 0xa7be964, "custom" ));
		const char *d = NULL;
		if( c ) c->GetInfo()->GetString( CRCD( 0x2ab66cb8, "display_name" ), &d, Script::NO_ASSERT );
		snprintf( s_run.nom, sizeof( s_run.nom ), "%s", d && *d ? d : "Created Skater" );
		// random 0-10 stats for the created skater too (Marcus 2026-11-18);
		// its own come back at the run's end like a dealt pro's
		if( c )
		{
			for( int i = 0; i < 10; ++i )
			{
				int v0 = 0;
				c->GetInfo()->GetInteger( crc( s_stats[i] ), &v0, Script::NO_ASSERT );
				if( !s_run.stats_gardees ) s_run.stats_custom[i] = v0;
				c->GetInfo()->AddInteger( crc( s_stats[i] ), (int)hasard( 11 ));
			}
			s_run.stats_gardees = true;
		}
		s_run.skater = CRCD( 0xa7be964, "custom" );
		CFuncs::ScriptDesktopSelectSkaterLent( s_run.skater );
		note_depart();
		if( Game::CGoalManager *gm = Game::GetGoalManager())
			for( int i = 0; i < gm->GetNumGoals(); ++i )
				if( Game::CGoal *g = gm->GetGoalByIndex( i )) g->ReplaceTrickText();
		VLOG( "DSK", "demented: created skater (no Chaos randomizer), %d starter tricks", (int)s_run.depart_cles.size());
		return true;
	}
	std::vector<Obj::CSkaterProfile *> v;
	const int n = (int)pm->GetNumProfileTemplates();
	for( int i = 0; i < n; ++i )
	{
		Obj::CSkaterProfile *p = pm->GetProfileTemplateByIndex( i );
		if( !p || !p->IsPro()) continue;
		const uint32 nom = p->GetSkaterNameChecksum();
		if( nom == CRCD( 0xa7be964, "custom" ) || nom == CRCD( 0x061a741e, "ped" )) continue;
		const char *d = NULL;
		if( !p->GetInfo()->GetString( CRCD( 0x2ab66cb8, "display_name" ), &d, Script::NO_ASSERT ) || !d ) continue;
		if( en_jeu && nom == s_run.skater ) continue;
		v.push_back( p );
	}
	if( v.empty()) { VLOG( "DSK", "demented: no skater to deal" ); return false; }
	Obj::CSkaterProfile *pro = v[hasard( (uint32)v.size())];
	const char *d = "";
	pro->GetInfo()->GetString( CRCD( 0x2ab66cb8, "display_name" ), &d, Script::NO_ASSERT );
	snprintf( s_run.nom, sizeof( s_run.nom ), "%s", d ? d : "" );

	// The dealt skater gets random stats: they go through the created
	// skater, whose figures the story lends to whoever is played.
	Obj::CSkaterProfile *c = pm->GetProfileTemplate( CRCD( 0xa7be964, "custom" ));
	if( c )
	{
		for( int i = 0; i < 10; ++i )
		{
			int v0 = 0;
			c->GetInfo()->GetInteger( crc( s_stats[i] ), &v0, Script::NO_ASSERT );
			// Random 0-10 (Marcus): not the dealt skater's own figures.
			const int vp = (int)hasard( 11 );
			if( !s_run.stats_gardees ) s_run.stats_custom[i] = v0;	// the created skater's own, kept from the first deal
			c->GetInfo()->AddInteger( crc( s_stats[i] ), vp );
		}
		s_run.stats_gardees = true;
	}
	s_run.skater = pro->GetSkaterNameChecksum();
	CFuncs::ScriptDesktopSelectSkaterLent( s_run.skater );
	if( en_jeu )
	{
		Script::CStruct p;
		p.AddInteger( "profile", 0 );
		p.AddInteger( "skater", 0 );
		Script::RunScript( "RefreshSkaterModel", &p );
		if( s_ev_corps ) Script::RunScript( "refresh_skater_model_for_cheats" );
	}
	note_depart();
	// goal texts name the new skater's tricks (\t1 = the trick in the slot)
	if( Game::CGoalManager *gm = Game::GetGoalManager())
		for( int i = 0; i < gm->GetNumGoals(); ++i )
			if( Game::CGoal *g = gm->GetGoalByIndex( i )) g->ReplaceTrickText();
	VLOG( "DSK", "demented: dealt %s (%d to pick from), %d starter tricks%s", s_run.nom, (int)v.size(), (int)s_run.depart_cles.size(), en_jeu ? ", after a lost life" : "" );
	return true;
}

namespace CFuncs
{

// @script | DesktopDementedNeedsDialog | desktop: a Demented run whose "You've been dealt" box hasn't shown
bool ScriptDesktopDementedNeedsDialog( Script::CStruct *pParams, Script::CScript *pScript )
{
	return s_run.actif && !s_run.dialogue;
}

// @script | DesktopDementedRandomSkater | desktop: a Demented run whose skater is a random deal (Chaos / Random World)
bool ScriptDesktopDementedRandomSkater( Script::CStruct *pParams, Script::CScript *pScript )
{
	return s_run.actif && ( s_run.mods[MOD_R_MONDE] || s_run.mods[MOD_CHAOS] );
}

// @script | DesktopDementedUnlockAll | desktop: true in a Demented run's first
// Edit Skater menu (before the deal): every CAS item and board shown, Design
// Deck open (Marcus 2026-11-18). Sets CAD_UNLOCKED until the menu is done.
bool ScriptDesktopDementedUnlockAll( Script::CStruct *pParams, Script::CScript *pScript )
{
	if( !s_run.actif || s_run.dialogue ) return false;
	Obj::CSkaterCareer *car = Mdl::Skate::Instance()->GetCareer();
	const int f = Script::GetInteger( crc( "CAD_UNLOCKED" ));
	if( car && !s_run.cad_pose && !car->GetGlobalFlag( f ))
	{
		car->SetGlobalFlag( f );
		s_run.cad_pose = true;
	}
	return true;
}

// @script | DesktopDementedDialogShown | desktop: marks the dealt box as shown
bool ScriptDesktopDementedDialogShown( Script::CStruct *pParams, Script::CScript *pScript )
{
	if( s_run.cad_pose )
	{
		s_run.cad_pose = false;
		if( Obj::CSkaterCareer *car = Mdl::Skate::Instance()->GetCareer())
			car->UnSetGlobalFlag( Script::GetInteger( crc( "CAD_UNLOCKED" )));
	}
	s_run.dialogue = true;
	return true;
}

static const char *s_stats_noms[10] = { "Air", "Hang Time", "Ollie", "Speed", "Spin", "Switch",
	"Flip Speed", "Rail Balance", "Lip Balance", "Manual Balance" };

static int stat_run( int i )
{
	if( s_run.mods[MOD_ZERO] ) return 0;
	Obj::CSkaterProfile *c = ppm()->GetProfileTemplate( crc( "custom" ));
	int v = 0;
	if( c ) c->GetInfo()->GetInteger( crc( s_stats[i] ), &v, Script::NO_ASSERT );
	return v;
}

static void liste_mods( char *o, int n )
{
	o[0] = 0;
	for( int i = 0; i < NB_MODS; ++i )
		if( s_run.mods[i] && i != MOD_LIVES && !mod_cache( i ))
		{
			const size_t l = strlen( o );
			snprintf( o + l, n - l, "%s%s", l ? ", " : "", s_mod_noms[i] );
		}
	if( !o[0] ) snprintf( o, n, "None" );
}

// @script | DesktopDementedName | desktop: adds dealt_name and dealt_text (the box shown in the room)
bool ScriptDesktopDementedName( Script::CStruct *pParams, Script::CScript *pScript )
{
	pScript->GetParams()->AddString( "dealt_name", s_run.nom );
	char mods[200], t[700];
	liste_mods( mods, sizeof( mods ));
	snprintf( t, sizeof( t ),
		"You've been dealt:\\n\\c2%s\\n\\n"
		"\\c0Difficulty: \\c2Sick\\n"
		"\\c0Modifiers: \\c2%s\\n"
		"\\c0Air %d  Hang %d  Ollie %d  Speed %d  Spin %d\\n"
		"Switch %d  Flip %d  Rail %d  Lip %d  Manual %d\\n\\n"
		"No changing skater, no editing your starter tricks, no saving.",
		s_run.nom, mods, stat_run( 0 ), stat_run( 1 ), stat_run( 2 ), stat_run( 3 ), stat_run( 4 ),
		stat_run( 5 ), stat_run( 6 ), stat_run( 7 ), stat_run( 8 ), stat_run( 9 ));
	pScript->GetParams()->AddString( "dealt_text", t );
	return true;
}

// @script | DesktopDementedStatRows | desktop: the View Stats panel, one desktop_demented_stat_row / desktop_demented_info_row per line
bool ScriptDesktopDementedStatRows( Script::CStruct *pParams, Script::CScript *pScript )
{
	if( !s_run.actif ) return false;
	struct L { static void ligne( const char *g, const char *d )
	{
		Script::CStruct p;
		if( !g ) p.AddChecksum( NONAME, crc( "sep" ));
		else { p.AddString( "text", g ); p.AddString( "value", d ); }
		Script::RunScript( crc( "desktop_demented_stat_row" ), &p );
	} };
	char v[64], g[48];
	snprintf( g, sizeof( g ), " SKATER:" );
	L::ligne( g, s_run.nom );
	L::ligne( " DIFFICULTY:", "SICK" );
	L::ligne( " SEED:", s_run.code );
	L::ligne( NULL, NULL );
	for( int i = 0; i < 10; ++i )
	{
		snprintf( g, sizeof( g ), " %s:", s_stats_noms[i] );
		snprintf( v, sizeof( v ), "%d / 10", stat_run( i ));
		L::ligne( g, v );
	}
	L::ligne( NULL, NULL );
	if( s_run.mods[MOD_LIVES] ) { snprintf( v, sizeof( v ), "%d", s_run.vies ); L::ligne( " LIVES:", v ); }
	char c[32]; temps( c, sizeof( c ), s_run.t );
	L::ligne( " RUN TIME:", c );
	if( s_run.mods[MOD_TIME] ) { temps( c, sizeof( c ), s_run.reste ); L::ligne( " TIME LEFT:", c ); }
	snprintf( v, sizeof( v ), "%d", s_run.gagnes ); L::ligne( " GOALS BEATEN:", v );
	snprintf( v, sizeof( v ), "%d", s_run.perdus ); L::ligne( " GOALS FAILED:", v );
	snprintf( v, sizeof( v ), "%d", s_run.bails ); L::ligne( " BAILS:", v );
	L::ligne( NULL, NULL );
	int n = 0;
	for( int i = 0; i < NB_MODS; ++i )
		if( s_run.mods[i] && i != MOD_LIVES && i != MOD_SURPRISE && i != MOD_TIME && !mod_cache( i ))
		{
			L::ligne( n ? " " : " MODIFIERS:", s_mod_noms[i] );
			++n;
		}
	if( !n ) L::ligne( " MODIFIERS:", "NONE" );
	return true;
}

extern "C" bool desktop_th3_classic( void );	// desktop_th3_glue.cpp

// @script | DesktopTricksViewOnly | desktop: edit tricks menus are read only (Demented, or a goal running;
// not in the Pro Skater 3 career)
bool ScriptDesktopTricksViewOnly( Script::CStruct *pParams, Script::CScript *pScript )
{
	if( s_run.actif ) return true;
	// Pro Skater 3 career: THPS3 let tricks be edited from the pause menu mid-run
	if( desktop_th3_classic()) return false;
	Game::CGoalManager *gm = Game::GetGoalManager();
	return gm && gm->GetNumActiveGoals() > 0;
}

// @script | DesktopRandoTod | desktop: Random World. Called first thing in
// script_change_tod: the time of day it was asked for becomes another one
// (the same one for the whole chapter). No weather: the port draws none
// (Marcus didn't want rain/snow), so the rainy presets are left out and
// set_tod_rainoff runs after, in case the original was a rainy one.
bool ScriptDesktopRandoTod( Script::CStruct *pParams, Script::CScript *pScript )
{
	if( !rando_on( MOD_R_MONDE ) || !pScript || !pScript->GetParams()) return true;
	Script::CStruct *p = pScript->GetParams();
	uint32 a = 0;
	if( !p->GetChecksum( crc( "tod_action" ), &a, Script::NO_ASSERT )) return true;
	static const char *orig[] = { "set_tod_startup", "set_tod_day", "set_tod_morning", "set_tod_evening", "set_tod_night",
		"set_tod_nj_fog", "set_tod_nj_morning", "set_tod_nj_evening", "set_tod_nj_night", "set_tod_vc_evening",
		"set_tod_ru_day", "set_tod_ru_day_snow", "set_tod_ru_night", "set_tod_ru_night_snow", "set_tod_scj" };
	bool trouve = false;
	for( unsigned i = 0; i < sizeof( orig ) / sizeof( orig[0] ); ++i ) if( crc( orig[i] ) == a ) { trouve = true; break; }
	if( !trouve ) return true;	// night vision, KISS and other special looks stay
	static const char *cible[] = { "set_tod_startup", "set_tod_morning", "set_tod_evening", "set_tod_night", "set_tod_nj_morning", "set_tod_nj_evening" };
	static const int poids[] = { 30, 15, 20, 20, 7, 8 };
	int total = 0;
	for( unsigned i = 0; i < 6; ++i ) total += poids[i];
	int r = (int)( melanger( a ^ s_rando_graine ) % (uint32)total ), k = 0;
	while( r >= poids[k] ) r -= poids[k++];
	p->AddChecksum( "tod_action", crc( cible[k] ));
	p->AddChecksum( "tod_action2", crc( "set_tod_rainoff" ));
	VLOG( "DSK", "random world: %08x -> %s", a, cible[k] );
	return true;
}

// @script | DesktopDementedChapter | desktop: chapter title shown; a new chapter gives a life
bool ScriptDesktopDementedChapter( Script::CStruct *pParams, Script::CScript *pScript )
{
	int ch = 0;
	if( !s_run.actif || !pParams->GetInteger( crc( "chapter" ), &ch, Script::NO_ASSERT )) return true;
	if( s_run.chapitre_max < 0 ) { s_run.chapitre_max = ch; return true; }
	if( ch <= s_run.chapitre_max ) return true;
	s_run.chapitre_max = ch;
	s_rando_graine = (uint32)sous_graine( s_run.graine, 100 + (uint64)ch ) | 1;	// randomizers re-roll each chapter (seeded)
	++s_txt_gen;	// Word Salad: on-screen text re-shuffled with the new seed
	if( s_run.mods[MOD_LIVES] && !s_run.fini )
	{
		++s_run.vies;
		char t[64];
		snprintf( t, sizeof( t ), "+1 LIFE EARNED" );
		panneau( t, "GoalGood02", 0, 70, 128, 60 );
	}
	if( s_run.mods[MOD_TIME] && !s_run.fini )
	{
		// after the life notice, so the two don't land on top of each other
		s_run.reste += TE_CHAPITRE;
		s_run.gagne_temps += TE_CHAPITRE;
		char t[64], c[32];
		temps( c, sizeof( c ), TE_CHAPITRE );
		snprintf( t, sizeof( t ), "+%s TIME EXTEND", c );
		panneau( t, "HUD_jumpgap", s_run.mods[MOD_LIVES] ? 200 : 0, 70, 110, 128 );
	}
	return true;
}

// @script | DesktopDementedWon | desktop: the story's end in a Demented run; adds text for the summary
bool ScriptDesktopDementedWon( Script::CStruct *pParams, Script::CScript *pScript )
{
	if( !s_run.actif ) return false;
	s_run.fini = true;
	char t[600];
	resume( t, sizeof( t ), true );
	pScript->GetParams()->AddString( "text", t );
	VLOG( "DSK", "demented: story beaten in %.0f s", s_run.t );
	return true;
}

// @script | DesktopDementedEndRun | desktop: closes the run (back to the main menu)
bool ScriptDesktopDementedEndRun( Script::CStruct *pParams, Script::CScript *pScript )
{
	fin_run();
	return true;
}

// @script | DesktopDementedSlotTricks | desktop: puts a goal's missing required_tricks in: a
// random unused slot of the right kind, else a random one of that kind
bool ScriptDesktopDementedSlotTricks( Script::CStruct *pParams, Script::CScript *pScript )
{
	if( !s_run.actif ) return false;
	Script::CArray *a = NULL;
	if( !pParams->GetArray( crc( "required_tricks" ), &a, Script::NO_ASSERT ) || !a ) return false;
	Obj::CSkaterProfile *p = Mdl::Skate::Instance()->GetCurrentProfile();
	Script::CStruct *map = p->GetTrickMapping( crc( "trick_mapping" ));
	bool change = false;
	std::vector<uint32> pris;	// slots filled for this goal, not reused for its other tricks
	for( uint32 i = 0; i < a->GetSize(); ++i )
	{
		const uint32 trick = a->GetChecksum( i );
		if( !trick || cle_de( map, trick )) continue;
		const int ns = (int)p->GetNumSpecialTrickSlots();
		bool deja = false;
		for( int s = 0; s < ns && !deja; ++s ) deja = p->GetSpecialTrickInfo( s ).m_TrickName == trick;
		if( deja ) continue;
		const int f = famille_de_trick( trick );
		if( f >= 0 )
		{
			std::vector<uint32> v, libres; famille_cles( f, v );
			std::vector<uint32> ok;
			for( uint32 c : v )
			{
				bool p2 = false; for( uint32 x : pris ) p2 |= x == c;
				if( p2 ) continue;
				ok.push_back( c );
				if( !trick_a( map, c )) libres.push_back( c );
			}
			if( ok.empty()) continue;
			const uint32 c = libres.empty() ? ok[hasard( (uint32)ok.size())] : libres[hasard( (uint32)libres.size())];
			map->RemoveComponent( c );
			map->AddChecksum( c, trick );
			pris.push_back( c );
			change = true;
			VLOG( "DSK", "demented: goal trick %08x slotted on %08x (%s)", trick, c, libres.empty() ? "replaced" : "free" );
			continue;
		}
		// A special: an empty special slot, else a random one.
		if( ns <= 0 ) { VLOG( "DSK", "demented: goal trick %08x needs a special slot, none", trick ); continue; }
		std::vector<int> libres, ok;
		for( int s = 0; s < ns; ++s )
		{
			bool p2 = false; for( uint32 x : pris ) p2 |= x == ( 0x80000000u | s );
			if( p2 ) continue;
			ok.push_back( s );
			if( p->GetSpecialTrickInfo( s ).IsUnassigned()) libres.push_back( s );
		}
		if( ok.empty()) continue;
		int s = libres.empty() ? ok[hasard( (uint32)ok.size())] : libres[hasard( (uint32)libres.size())];
		// a key combo of its kind that no other special uses
		Script::CStruct *st = Script::GetStructure( crc( s_sp_types[type_special( trick )] ), Script::NO_ASSERT );
		uint32 combo = 0;
		for( Script::CComponent *c = st ? st->GetNextComponent( NULL ) : NULL; c && !combo; c = st->GetNextComponent( c ))
		{
			const uint32 k = c->mNameChecksum ? c->mNameChecksum : c->mChecksum;
			bool utilise = false;
			for( int o = 0; o < ns; ++o ) if( o != s && p->GetSpecialTrickInfo( o ).m_TrickSlot == k ) utilise = true;
			if( !utilise ) combo = k;
		}
		if( !combo ) combo = p->GetSpecialTrickInfo( s ).m_TrickSlot;
		// Craziest Footage's McTwist goes on Right, Down + Circle (Marcus), in
		// the slot that has that combo if one does
		if( trick == crc( "Trick_McTwist" ))
		{
			combo = crc( "SpAir_R_D_Circle" );
			for( int o = 0; o < ns; ++o )
				if( p->GetSpecialTrickInfo( o ).m_TrickSlot == combo ) { s = o; break; }
		}
		if( !combo ) continue;
		Obj::SSpecialTrickInfo inf;
		inf.m_TrickSlot = combo;
		inf.m_TrickName = trick;
		inf.m_isCat = false;
		p->SetSpecialTrickInfo( s, inf );
		pris.push_back( 0x80000000u | s );
		change = true;
		VLOG( "DSK", "demented: goal special %08x slotted in special slot %d (%s)", trick, s, libres.empty() ? "replaced" : "free" );
	}
	if( change )
	{
		maj_tricks();
		panneau( "Missing trick slotted in" );
	}
	return true;
}


// Demented goal markers (Marcus 2026-11-28): the goal givers' floating star
// is one of the props from his THUGSTUFF Goal Markers folder
// (desktop/tools/markers_to_thug.py -> models/desktop_mk_<key>), rolled per
// goal from the run seed, so the same seed gives the same markers. Only the
// ones installed are dealt; with none installed the star stays.
extern "C" void desktop_host_path( const char *vita, char *out, size_t out_size );
static const char *s_marqueurs[] = {
	"beretta", "bittrip_core", "cactus_flower", "cactus_tag", "circus_tent", "controller", "domino", "donut",
	"empty_bottle", "fake_teeth", "fan", "fish", "frypan", "gramophone", "grenade", "high_listel",
	"high_potion", "j_ring", "kunai", "mango", "memory_card", "nitroglycerin", "peanut", "phone",
	"pocket_watch", "potion", "revolver", "sand_bag", "sausage", "skate_wheel", "stitchling", "teapot",
	"teddy_bear", "th3_cas", "th3_parked", "th3_replay", "th3_save", "th4_casparked", "th4_save", "valna_doll",
	"vigna_doll", "whale", "whiskey",
};
// @script | DesktopDmMarker | desktop: Demented only; arrow = a random installed goal marker model for goal_id (false outside Demented or with none installed)
bool ScriptDesktopDmMarker( Script::CStruct *pParams, Script::CScript *pScript )
{
	if( !s_run.actif || s_run.fini || !pScript || !pScript->GetParams()) return false;
	static std::vector<const char *> s_la;
	static bool s_vu = false;
	if( !s_vu )
	{
		s_vu = true;
		for( size_t i = 0; i < sizeof( s_marqueurs ) / sizeof( s_marqueurs[0] ); ++i )
		{
			char vita[256], hote[1024];
			snprintf( vita, sizeof( vita ), "ux0:data/thug/Data/models/desktop_mk_%s/desktop_mk_%s.mdl.xbx", s_marqueurs[i], s_marqueurs[i] );
			desktop_host_path( vita, hote, sizeof( hote ));
			FILE *f = fopen( hote, "rb" );
			if( f ) { fclose( f ); s_la.push_back( s_marqueurs[i] ); }
		}
		VLOG( "DSK", "demented: %d goal marker models installed", (int)s_la.size());
	}
	if( s_la.empty()) return false;
	uint32 but = 0;
	pParams->GetChecksum( crc( "goal_id" ), &but, Script::NO_ASSERT );
	const uint64 g = sous_graine( s_run.graine, 0x4D4B0000ull ^ (uint64)but );
	static char nom[64];
	snprintf( nom, sizeof( nom ), "desktop_mk_%s", s_la[(size_t)( g % s_la.size())] );
	pScript->GetParams()->AddString( crc( "arrow" ), nom );
	return true;
}

} // namespace CFuncs

#endif // THUG_DESKTOP
