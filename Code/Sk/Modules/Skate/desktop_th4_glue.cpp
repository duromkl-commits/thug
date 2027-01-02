/*****************************************************************************
**  THUG desktop -- the Pro Skater 4 career                                 **
**  Code/Sk/Modules/Skate/desktop_th4_glue.cpp                              **
**                                                                          **
**  Story Mode > PRO SKATER 4 > Continue / New / Load Career > pick a       **
**  skater > Play Career plays the converted THPS4 levels' own goals in     **
**  career mode. Each skater has a career of their own (Marcus 2026-11-30): **
**  pro points, goals, unlocked levels and the last level played. Like      **
**  THPS4's own save, one "PS4 Career" save holds every skater's career:    **
**  a real game save (save\<name>-PS4Career), saved, loaded and deleted     **
**  through the game's memory card menus (mcfuncs.cpp, file type PS4Career) **
**  and auto-loaded at boot like the story save. Careers live in memory     **
**  (s_table) between saves. THUG's story memory is set aside on the way in **
**  and put back on the way out, so neither touches the other.              **
**  The thug_ps4_career_*.dat files of earlier builds are read in once and  **
**  removed when a PS4 Career save holding them is loaded.                  **
**                                                                          **
**  THPS4's rules (its gamemenu.qb / goal_utilities.qb): College is open;   **
**  every other level is bought for 8 pro points in the level select (the   **
**  points are spent), Kona and Shipyard once College, San Francisco and    **
**  Alcatraz are open, London and the Zoo once Kona and the Shipyard are.   **
**  THPS4 sold Carnival and Chicago in its secrets shop; here they cost 8   **
**  each once London and the Zoo are open. Global flags 500-508 mark the    **
**  open levels, 509 the ones up for sale (only while the career runs).     **
**  Goal locks: see verrous().                                              **
*****************************************************************************/

#ifdef THUG_DESKTOP

#include <core/defines.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#include <gel/scripting/script.h>
#include <gel/scripting/struct.h>
#include <gel/scripting/checksum.h>
#include <gel/scripting/utils.h>
#include <sk/modules/skate/skate.h>
#include <sk/modules/skate/goalmanager.h>
#include <sk/modules/skate/goal.h>
#include <gel/scripting/array.h>
#include <sk/objects/skatercareer.h>
#include <sk/objects/skaterprofile.h>
#include <ctype.h>
#include <vector>

#include "desktop_extras.h"
#include "vita_log.h"

namespace
{

static const char *s_ancien = "thug_ps4_career.dat";	// before per-skater careers (old builds)
static const char *s_deplace = "thug_ps4_career.moved";	// ... and which skater it went to
static const char *s_dossiers[] = { "Sch", "SF2", "Alc", "Kon", "Jnk", "Lon", "Zoo", "Cnv", "Hof" };
static const char *s_noms[] = { "College", "San Francisco", "Alcatraz", "Kona", "Shipyard", "London", "Zoo", "Carnival", "Chicago" };
enum { NB = sizeof( s_dossiers ) / sizeof( s_dossiers[0] ), POINTS_NIVEAU = 8, DRAPEAU = 500, DRAPEAU_VENTE = 509, DRAPEAU_ZERO = 511 };

static bool               s_actif = false;
static Script::CStruct   *sp_histoire = NULL;	// THUG's story, set aside
static bool               s_zero = false;		// THUG Zero flag, set aside
static int                s_ouverts = 0;		// bit i = level i open
static uint32             s_niveau = 0;			// last THPS4 level played (load script)
static bool               s_choix = false;		// skater select / ss menu for the PS4 career
static bool               s_neuf = false;		// Start New Career: ignore the saved file
static bool               s_a_sauver = false;
// every skater's career, each written out with Script::WriteToBuffer (kept
// as bytes, not CStructs, so many careers don't fill the script pools)
struct Carriere { uint32 cle; uint8 *b; uint32 n; int pts; };
static std::vector<Carriere> s_table;
static bool               s_migre = true;		// old .dat files may still be read in (no PS4 save loaded yet)
// THUG's story keeps its progress in career global flags too: kept aside on
// the way in and put back on the way out, so nothing the THPS4 scripts set
// leaks into the story (Marcus saw story goals vanish after a PS4 visit)
enum { NB_DRAPEAUX = 512 };
static bool               s_drapeaux[NB_DRAPEAUX];

static int niveau( uint32 load_script )
{
	char t[32];
	for( int i = 0; i < NB; ++i )
	{
		snprintf( t, sizeof( t ), "load_TH4_%s", s_dossiers[i] );
		if( Script::GenerateCRC( t ) == load_script ) return i;
	}
	return -1;
}

// The levels THPS4 lets you buy now: closed, prerequisites open.
static bool en_vente( int i, int ouv )
{
	if( ouv & ( 1 << i )) return false;
	const int b = 1 << 0 | 1 << 1 | 1 << 2, c = 1 << 3 | 1 << 4, d = 1 << 5 | 1 << 6;
	switch( i )
	{
	case 0: case 1: case 2: return true;
	case 3: case 4: return ( ouv & b ) == b;
	case 5: case 6: return ( ouv & c ) == c;
	default: return ( ouv & d ) == d;
	}
}

static void drapeaux( int ouv, bool actif )
{
	Obj::CSkaterCareer *c = Mdl::Skate::Instance()->GetCareer();
	for( int i = 0; i < NB; ++i )
		if( actif && ( ouv & ( 1 << i ))) c->SetGlobalFlag( DRAPEAU + i ); else c->UnSetGlobalFlag( DRAPEAU + i );
	if( actif ) c->SetGlobalFlag( DRAPEAU_VENTE ); else c->UnSetGlobalFlag( DRAPEAU_VENTE );
}

// the current skater's key in the table
static uint32 cle( void )
{
	Obj::CSkaterProfile *pr = Mdl::Skate::Instance()->GetCurrentProfile();
	return pr ? pr->GetSkaterNameChecksum() : 0u;
}

static int cherche( uint32 k )
{
	for( size_t i = 0; i < s_table.size(); ++i ) if( s_table[i].cle == k ) return (int)i;
	return -1;
}

static int points_de( const uint8 *b )
{
	Script::CStruct s;
	Script::ReadFromBuffer( &s, (uint8 *)b );
	int pts = 0;
	s.GetInteger( Script::GenerateCRC( "totalGoalPointsEarned" ), &pts, Script::NO_ASSERT );
	return pts;
}

// takes b (malloc'd)
static void pose( uint32 k, uint8 *b, uint32 n, int pts )
{
	const int i = cherche( k );
	if( i >= 0 ) { free( s_table[i].b ); s_table[i].b = b; s_table[i].n = n; s_table[i].pts = pts; }
	else { Carriere c = { k, b, n, pts }; s_table.push_back( c ); }
}

static void vide( void )
{
	for( size_t i = 0; i < s_table.size(); ++i ) free( s_table[i].b );
	s_table.clear();
}

// An old per-skater file (thug_ps4_career_<key>.dat) into the table
static bool importe( uint32 k, const char *f )
{
	unsigned n = 0;
	uint8 *b = (uint8 *)extras_file_read( f, &n );
	if( !b ) return false;
	if( cherche( k ) >= 0 ) { free( b ); return false; }
	pose( k, b, n, points_de( b ));
	VLOG( "PS4", "career %s read in (old file)", f );
	return true;
}

static void importe_cb( const char *nom, void * )
{
	unsigned k = 0;
	if( sscanf( nom, "thug_ps4_career_%8x.dat", &k ) == 1 ) importe( k, nom );
}

// the current skater's career, NULL if none (the old files read in while
// no PS4 save has been loaded)
static Carriere *carriere( void )
{
	const uint32 k = cle();
	if( cherche( k ) < 0 && s_migre )
	{
		char f[64];
		snprintf( f, sizeof( f ), "thug_ps4_career_%08x.dat", (unsigned)k );
		if( !importe( k, f ))
		{
			// the one career from before per-skater careers goes to the
			// first skater who plays without a career of their own
			unsigned m = 0;
			void *fait = extras_file_read( s_deplace, &m );
			if( !fait && importe( k, s_ancien )) extras_file_write( s_deplace, f, (unsigned)strlen( f ));
			free( fait );
		}
	}
	const int i = cherche( k );
	return i >= 0 ? &s_table[i] : NULL;
}

// the running career into the table
static void sauve( void )
{
	Game::CGoalManager *gm = Game::GetGoalManager();
	if( !gm ) return;
	Script::CStruct s;
	gm->DesktopExport( &s );
	s.AddInteger( "desktop_th4_open", s_ouverts );
	if( s_niveau ) s.AddChecksum( "desktop_th4_level", s_niveau );
	const uint32 n = Script::CalculateBufferSize( &s, 4 * 1024 * 1024 );
	uint8 *b = (uint8 *)malloc( n );
	if( !b ) return;
	const uint32 w = Script::WriteToBuffer( &s, b, n, Script::NO_ASSERT );
	if( !w ) { free( b ); return; }
	pose( cle(), b, w, gm->GetTotalNumberOfGoalPointsEarned());
	VLOG( "PS4", "career %08x kept (%u bytes, %d pro points, %d to spend; Save Game writes it)", (unsigned)cle(), w, gm->GetTotalNumberOfGoalPointsEarned(), gm->GetNumberOfGoalPoints());
}

static void entre( void )
{
	if( s_actif ) return;
	Game::CGoalManager *gm = Game::GetGoalManager();
	if( !gm ) return;
	sp_histoire = new Script::CStruct;
	gm->DesktopExport( sp_histoire );
	Obj::CSkaterCareer *c = Mdl::Skate::Instance()->GetCareer();
	s_zero = c->GetGlobalFlag( DRAPEAU_ZERO );
	for( int i = 0; i < NB_DRAPEAUX; ++i ) s_drapeaux[i] = c->GetGlobalFlag( i );
	c->UnSetGlobalFlag( DRAPEAU_ZERO );

	Carriere *car = s_neuf ? NULL : carriere();
	const uint8 *b = car ? car->b : NULL;
	const char *source = b ? "loaded" : "new";
	s_neuf = false;
	Script::CStruct s;
	if( b ) Script::ReadFromBuffer( &s, (uint8 *)b );
	gm->DesktopImport( b ? &s : NULL );
	s_niveau = 0;
	s_ouverts = 1;
	int ouv = -1;
	if( b )
	{
		s.GetChecksum( "desktop_th4_level", &s_niveau, Script::NO_ASSERT );
		if( s.GetInteger( "desktop_th4_open", &ouv, Script::NO_ASSERT )) s_ouverts = ouv | 1;
		else
		{
			// older save: the levels its 8-points-each rule had opened
			int k = 1 + gm->GetTotalNumberOfGoalPointsEarned() / POINTS_NIVEAU;
			if( k > NB ) k = NB;
			s_ouverts = ( 1 << k ) - 1;
		}
	}
	if( niveau( s_niveau ) < 0 ) s_niveau = 0;
	s_actif = true;
	drapeaux( s_ouverts, true );
	VLOG( "PS4", "career in: %08x %s, %d pro points, %d to spend, levels open %03x", (unsigned)cle(), source, gm->GetTotalNumberOfGoalPointsEarned(), gm->GetNumberOfGoalPoints(), s_ouverts );
}

static void sort( void )
{
	if( !s_actif ) return;
	sauve();
	Game::CGoalManager *gm = Game::GetGoalManager();
	if( gm ) gm->DesktopImport( sp_histoire );
	delete sp_histoire;
	sp_histoire = NULL;
	drapeaux( 0, false );
	Obj::CSkaterCareer *c = Mdl::Skate::Instance()->GetCareer();
	int change = 0;
	for( int i = 0; i < NB_DRAPEAUX; ++i )
	{
		if( i >= DRAPEAU && i <= DRAPEAU_VENTE ) continue;
		const bool v = c->GetGlobalFlag( i );
		if( i != DRAPEAU_ZERO && v != s_drapeaux[i] )
		{
			if( change++ < 40 ) VLOG( "PS4", "career out: global flag %d was %d, now %d (put back)", i, s_drapeaux[i], v );
		}
		if( s_drapeaux[i] ) c->SetGlobalFlag( i ); else c->UnSetGlobalFlag( i );
	}
	if( s_zero ) c->SetGlobalFlag( DRAPEAU_ZERO );
	s_actif = false;
	s_a_sauver = false;
	VLOG( "PS4", "career out: THUG story put back" );
}


// THPS4's goal locks (THUG ignores them, CGoal::IsLocked): a goal another
// goal names in reward_goal opens when that one is beaten; the level's Pro
// Challenge opens at 90 pro points (THPS4's points_to_pro_challenge);
// beating a Pro Challenge turns you pro, which opens every pro_goal.
// Worked out again each time (not from the save), so older PS4 saves,
// written while nothing was locked, follow the same rules.
enum { POINTS_PRO = 90 };
static int  s_pts_vus = -1;

static bool recompense( Game::CGoalManager *gm, uint32 id )
{
	const uint32 k_rec = Script::GenerateCRC( "reward_goal" );
	for( int i = 0; i < gm->GetNumGoals(); ++i )
	{
		Game::CGoal *g = gm->GetGoalByIndex( i );
		if( !g || !g->HasWonGoal()) continue;
		Script::CStruct *p = g->GetParams();
		uint32 r = 0;
		Script::CArray *a = NULL;
		if( p->GetChecksum( k_rec, &r, Script::NO_ASSERT )) { if( r == id ) return true; }
		else if( p->GetArray( k_rec, &a, Script::NO_ASSERT ))
			for( uint32 k = 0; k < a->GetSize(); ++k ) if( a->GetChecksum( k ) == id ) return true;
	}
	return false;
}

// THPS4 removes a Pro Challenge's ped unless you play its pro
// (pro_challenge_pro_name, goal_utilities.qb); "Custom" is the created
// skater's. Here every skater who isn't one of THPS4's 14 pros gets the
// Custom one. Matched on the skater's display name (several variants of a
// pro share it).
static const char *s_pros[][2] = {
	{ "Tony", "Tony Hawk" }, { "Jamie", "Jamie Thomas" }, { "Bam", "Bam Margera" },
	{ "Elissa", "Elissa Steamer" }, { "Rune", "Rune Glifberg" }, { "Steve", "Steve Caballero" },
	{ "Geoff", "Geoff Rowley" }, { "Andrew", "Andrew Reynolds" }, { "Chad", "Chad Muska" },
	{ "Kareem", "Kareem Campbell" }, { "Bob", "Bob Burnquist" }, { "Bucky", "Bucky Lasek" },
	{ "Eric", "Eric Koston" }, { "Rodney", "Rodney Mullen" } };

static bool meme( const char *a, const char *b )
{
	for( ; *a && *b; ++a, ++b ) if( tolower( (unsigned char)*a ) != tolower( (unsigned char)*b )) return false;
	return !*a && !*b;
}

// the challenge name (Tony, Custom...) the current skater plays
static const char *defi_du_skater( void )
{
	Obj::CSkaterProfile *pr = Mdl::Skate::Instance()->GetCurrentProfile();
	const char *nom = pr ? pr->GetDisplayName() : NULL;
	if( nom )
		for( size_t i = 0; i < sizeof( s_pros ) / sizeof( s_pros[0] ); ++i )
			if( meme( nom, s_pros[i][1] )) return s_pros[i][0];
	return "Custom";
}

static bool pas_mon_defi( Script::CStruct *p )
{
	const char *qui = NULL;
	if( !p->GetString( Script::GenerateCRC( "pro_challenge_pro_name" ), &qui, Script::NO_ASSERT ) || !qui ) return false;
	return !meme( qui, defi_du_skater());
}

static bool verrou( Game::CGoalManager *gm, Game::CGoal *g, int pts )
{
	if( g->HasWonGoal()) return false;
	Script::CStruct *p = g->GetParams();
	if( p->ContainsFlag( Script::GenerateCRC( "pro_specific_challenge" )) && ( pts < POINTS_PRO || pas_mon_defi( p ))) return true;
	if( p->ContainsFlag( Script::GenerateCRC( "pro_goal" )) && !gm->IsPro()) return true;
	if( p->ContainsFlag( Script::GenerateCRC( "unlocked_by_another" )) && !recompense( gm, g->GetGoalId())) return true;
	return false;
}

static void toast( const char *t )
{
	Script::CStruct p;
	p.AddString( "text", t );
	Script::SpawnScript( "desktop_th4_toast", &p );
}

// en_jeu: in the level after a goal (newly open goals start up, notices);
// else right after the level's goals were read (before they start up)
static void verrous( bool en_jeu )
{
	Game::CGoalManager *gm = Game::GetGoalManager();
	if( !gm ) return;
	const int pts = gm->GetTotalNumberOfGoalPointsEarned();
	bool pro = false;
	if( !gm->IsPro())
		for( int i = 0; i < gm->GetNumGoals(); ++i )
		{
			Game::CGoal *g = gm->GetGoalByIndex( i );
			if( g && g->HasWonGoal() && g->GetParams()->ContainsFlag( Script::GenerateCRC( "pro_specific_challenge" )))
			{
				gm->TurnPro();
				pro = true;
				break;
			}
		}
	int ferme = 0, ouvert = 0;
	for( int i = 0; i < gm->GetNumGoals(); ++i )
	{
		Game::CGoal *g = gm->GetGoalByIndex( i );
		if( !g ) continue;
		const bool v = verrou( gm, g, pts );
		if( !v && g->IsLocked() && en_jeu ) ++ouvert;
		g->DesktopTH4Lock( v, en_jeu );
		if( v ) ++ferme;
	}
	if( en_jeu )
	{
		if( s_pts_vus >= 0 && s_pts_vus < POINTS_PRO && pts >= POINTS_PRO ) toast( "Pro Challenges unlocked!" );
		if( pro ) toast( "You just turned pro!\\nPro goals are open in every level." );
	}
	s_pts_vus = pts;
	VLOG( "PS4", "goal locks: %d locked, %d just opened, %d pro points, %s", ferme, ouvert, pts, gm->IsPro() ? "pro" : "am" );
}
} // namespace

bool desktop_th4_active( void ) { return s_actif; }

// GoalManager_LevelLoad: back in the main menu (or any non-THPS4 level),
// the PS4 career ends. Before the goal manager reads its memory.
void desktop_th4_level_load( void )
{
	const uint32 l = Mdl::Skate::Instance()->m_cur_level;
	if( s_actif && niveau( l ) < 0 ) sort();
	else if( s_actif ) s_niveau = l;
}

// GoalManager_LevelLoad, once the goals' memory is read: THPS4's locks.
void desktop_th4_relock( void )
{
	if( s_actif ) verrous( false );
}

// A story about to be reset or loaded (GoalManager_ResetCareer, a story
// save read): the PS4 career, if still running, is saved and set aside first.
void desktop_th4_leave( void )
{
	sort();
}

// GoalManager_LevelUnload: the level's goals were just written to memory.
void desktop_th4_level_unload( void )
{
	if( s_actif ) sauve();
}

// A goal was won (CGoal::Win). Saved and checked for unlocks once no goal
// is running.
void desktop_th4_goal_won( void )
{
	if( s_actif ) s_a_sauver = true;
}

// ---- the PS4 Career save (mcfuncs.cpp, file type PS4Career) ----

// SaveToMemoryCard, before its pools: the running career and any old
// .dat careers into the table
void desktop_th4_refresh( void )
{
	if( s_migre )
	{
		extras_file_list( "thug_ps4_career_", ".dat", importe_cb, NULL );
		unsigned m = 0;
		void *fait = extras_file_read( s_deplace, &m );
		if( !fait && cle() && cherche( cle()) < 0 && importe( cle(), s_ancien ))
			extras_file_write( s_deplace, "saved", 5 );
		free( fait );
	}
	if( !s_actif ) return;
	Game::CGoalManager *gm = Game::GetGoalManager();
	if( gm ) gm->LevelUnload();
	sauve();
}

unsigned desktop_th4_save_size( void )
{
	unsigned n = 0;
	for( size_t i = 0; i < s_table.size(); ++i ) n += s_table[i].n + 64;
	n = 2 * n + 256 * 1024;
	return ( n + 65535 ) & ~65535u;
}

// skaters = [ keys ], c0, c1... = [ byte count, pro points, the bytes 4 per int ]
void desktop_th4_save_into( Script::CStruct *p )
{
	p->AddInteger( "desktop_ps4_version", 1 );
	if( s_table.empty()) return;
	Script::CArray *cles = new Script::CArray;
	cles->SetSizeAndType( (int)s_table.size(), ESYMBOLTYPE_NAME );
	char nom[16];
	for( size_t i = 0; i < s_table.size(); ++i )
	{
		const Carriere &c = s_table[i];
		cles->SetChecksum( (uint32)i, c.cle );
		const uint32 mots = ( c.n + 3 ) / 4;
		Script::CArray *a = new Script::CArray;
		a->SetSizeAndType( (int)( 2 + mots ), ESYMBOLTYPE_INTEGER );
		a->SetInteger( 0, (int)c.n );
		a->SetInteger( 1, c.pts );
		for( uint32 w = 0; w < mots; ++w )
		{
			uint32 v = 0;
			for( uint32 o = 0; o < 4 && w * 4 + o < c.n; ++o ) v |= (uint32)c.b[w * 4 + o] << ( 8 * o );
			a->SetInteger( 2 + w, (int)v );
		}
		snprintf( nom, sizeof( nom ), "c%d", (int)i );
		p->AddArrayPointer( nom, a );
	}
	p->AddArrayPointer( "skaters", cles );
	VLOG( "PS4", "PS4 Career save: %d skater careers written", (int)s_table.size());
}

void desktop_th4_load_from( Script::CStruct *p )
{
	sort();
	vide();
	s_migre = false;
	Script::CArray *cles = NULL;
	p->GetArray( "skaters", &cles, Script::NO_ASSERT );
	char nom[16];
	for( uint32 i = 0; cles && i < cles->GetSize(); ++i )
	{
		Script::CArray *a = NULL;
		snprintf( nom, sizeof( nom ), "c%d", (int)i );
		if( !p->GetArray( nom, &a, Script::NO_ASSERT ) || !a || a->GetSize() < 2 ) continue;
		const uint32 n = (uint32)a->GetInteger( 0 );
		if( a->GetSize() < 2 + ( n + 3 ) / 4 ) continue;
		uint8 *b = (uint8 *)malloc( n ? n : 1 );
		if( !b ) continue;
		for( uint32 o = 0; o < n; ++o ) b[o] = (uint8)( (uint32)a->GetInteger( 2 + o / 4 ) >> ( 8 * ( o % 4 )));
		pose( cles->GetChecksum( i ), b, n, a->GetInteger( 1 ));
		// an earlier build's file of this career is in the save now
		char f[64];
		snprintf( f, sizeof( f ), "thug_ps4_career_%08x.dat", (unsigned)cles->GetChecksum( i ));
		if( extras_file_remove( f )) VLOG( "PS4", "old career file %s removed (it is in the PS4 Career save)", f );
	}
	unsigned m = 0;
	void *fait = extras_file_read( s_deplace, &m );
	if( fait && !s_table.empty())
	{
		extras_file_remove( s_ancien );
		extras_file_remove( s_deplace );
	}
	free( fait );
	VLOG( "PS4", "PS4 Career save loaded: %d skater careers", (int)s_table.size());
}

// the files menu line: th4_careers skaters, th4_best = most pro points
void desktop_th4_summary( Script::CStruct *s, Script::CStruct *main_data )
{
	int n = 0, best = 0;
	if( main_data )
	{
		Script::CArray *cles = NULL;
		main_data->GetArray( "skaters", &cles, Script::NO_ASSERT );
		char nom[16];
		for( uint32 i = 0; cles && i < cles->GetSize(); ++i )
		{
			Script::CArray *a = NULL;
			snprintf( nom, sizeof( nom ), "c%d", (int)i );
			if( !main_data->GetArray( nom, &a, Script::NO_ASSERT ) || !a || a->GetSize() < 2 ) continue;
			++n;
			if( a->GetInteger( 1 ) > best ) best = a->GetInteger( 1 );
		}
	}
	else
		for( size_t i = 0; i < s_table.size(); ++i ) { ++n; if( s_table[i].pts > best ) best = s_table[i].pts; }
	s->AddInteger( "th4_careers", n );
	s->AddInteger( "th4_best", best );
}

namespace Mdl
{
void DesktopTH4Update( Skate &mdl )
{
	if( !s_actif || !s_a_sauver ) return;
	Game::CGoalManager *gm = Game::GetGoalManager();
	if( !gm || gm->GetNumActiveGoals() > 0 ) return;
	s_a_sauver = false;
	verrous( true );
	gm->LevelUnload();	// the goals' state into memory
	sauve();
}
} // namespace Mdl

namespace CFuncs
{

// @script | DesktopTH4Career | desktop: on = the Pro Skater 4 career starts
// (THUG's story set aside, the skater's PS4 career put in); pick/unpick/
// picking = skater select for it; new = this skater starts over; points =
// th4_points; any = careers to continue; reset = all careers dropped; buy
bool ScriptDesktopTH4Career( Script::CStruct *pParams, Script::CScript *pScript )
{
	if( pParams->ContainsFlag( Script::GenerateCRC( "on" )))
	{
		entre();
		s_choix = false;
		pScript->GetParams()->AddChecksum( "th4_level", s_niveau ? s_niveau : Script::GenerateCRC( "load_TH4_Sch" ));
	}
	else if( pParams->ContainsFlag( Script::GenerateCRC( "pick" ))) { s_choix = true; s_neuf = false; }
	else if( pParams->ContainsFlag( Script::GenerateCRC( "unpick" ))) s_choix = false;
	else if( pParams->ContainsFlag( Script::GenerateCRC( "picking" ))) return s_choix;
	else if( pParams->ContainsFlag( Script::GenerateCRC( "new" ))) s_neuf = true;
	// the current skater's pro points (the select screen), th4_points
	else if( pParams->ContainsFlag( Script::GenerateCRC( "points" )))
	{
		Carriere *car = carriere();
		pScript->GetParams()->AddInteger( "th4_points", car ? car->pts : 0 );
		return car != NULL;
	}
	// any career in memory (Continue Career)
	else if( pParams->ContainsFlag( Script::GenerateCRC( "any" )))
	{
		if( !s_table.empty()) return true;
		if( !s_migre ) return false;
		unsigned m = 0;
		void *v = extras_file_read( s_ancien, &m );
		free( v );
		return v || extras_file_list( "thug_ps4_career_", ".dat", importe_cb, NULL ) > 0;
	}
	// Start New Career (career options): every skater's career dropped
	else if( pParams->ContainsFlag( Script::GenerateCRC( "reset" )))
	{
		sort();
		vide();
		s_migre = false;
		VLOG( "PS4", "new PS4 career: all careers cleared (until a PS4 Career save is loaded)" );
	}
	// buy level (a load script) for 8 pro points
	else if( pParams->ContainsFlag( Script::GenerateCRC( "buy" )) && s_actif )
	{
		uint32 l = 0;
		pParams->GetChecksum( Script::GenerateCRC( "level" ), &l, Script::NO_ASSERT );
		const int i = niveau( l );
		Game::CGoalManager *gm = Game::GetGoalManager();
		if( i < 0 || !gm || !en_vente( i, s_ouverts ) || !gm->HasGoalPoints( POINTS_NIVEAU )) return false;
		gm->SpendGoalPoints( POINTS_NIVEAU );
		s_ouverts |= 1 << i;
		drapeaux( s_ouverts, true );
		gm->LevelUnload();
		sauve();
		VLOG( "PS4", "%s bought, %d pro points left to spend", s_noms[i], gm->GetNumberOfGoalPoints());
		return true;
	}
	return true;
}

// @script | DesktopTH4Active | desktop: true while the Pro Skater 4 career runs
bool ScriptDesktopTH4Active( Script::CStruct *pParams, Script::CScript *pScript )
{
	return s_actif;
}

// @script | DesktopTH4Level | desktop: true when level (a load script) is a
// THPS4 level; adds th4_flag, the global flag set while it is unlocked
bool ScriptDesktopTH4Level( Script::CStruct *pParams, Script::CScript *pScript )
{
	uint32 l = 0;
	pParams->GetChecksum( Script::GenerateCRC( "level" ), &l, Script::NO_ASSERT );
	const int i = niveau( l );
	if( i < 0 ) return false;
	pScript->GetParams()->AddInteger( "th4_flag", DRAPEAU + i );
	// closed but for sale (THPS4: 8 pro points, prerequisites open): shown
	// as open with its price, choosing it asks to spend the points
	Game::CGoalManager *gm = Game::GetGoalManager();
	if( s_actif && en_vente( i, s_ouverts ))
	{
		pScript->GetParams()->AddInteger( "th4_cost", POINTS_NIVEAU );
		if( gm && gm->HasGoalPoints( POINTS_NIVEAU )) pScript->GetParams()->AddInteger( "th4_buy", DRAPEAU_VENTE );
	}
	return true;
}

} // namespace CFuncs

#endif
