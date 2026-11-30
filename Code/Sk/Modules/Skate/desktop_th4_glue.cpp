/*****************************************************************************
**  THUG desktop -- the Pro Skater 4 career                                 **
**  Code/Sk/Modules/Skate/desktop_th4_glue.cpp                              **
**                                                                          **
**  Story Mode > PRO SKATER 4 > Play Career > pick a skater > Play Career   **
**  plays the converted THPS4 levels' own goals in career mode. Each skater **
**  has a career of their own (Marcus 2026-11-30): pro points, goals,       **
**  unlocked levels and the last level played, in                           **
**  thug_ps4_career_<skater crc>.dat next to the exe. THUG's story memory   **
**  is set aside on the way in and put back on the way out, so neither      **
**  touches the other (Save Game and the after-goal save prompt write the   **
**  PS4 file while it runs).                                                **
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

#include "desktop_extras.h"
#include "vita_log.h"

namespace
{

static const char *s_ancien = "thug_ps4_career.dat";	// before per-skater careers
static char        s_fichier[64] = "thug_ps4_career.dat";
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

// The current skater's career file
static void nom_fichier( char *o, size_t n )
{
	Obj::CSkaterProfile *pr = Mdl::Skate::Instance()->GetCurrentProfile();
	snprintf( o, n, "thug_ps4_career_%08x.dat", pr ? (unsigned)pr->GetSkaterNameChecksum() : 0u );
}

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
	const int ok = w ? extras_file_write( s_fichier, b, w ) : 0;
	free( b );
	VLOG( "PS4", "career %s %s (%u bytes, %d pro points, %d to spend)", s_fichier, ok ? "saved" : "NOT saved", w, gm->GetTotalNumberOfGoalPointsEarned(), gm->GetNumberOfGoalPoints());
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

	nom_fichier( s_fichier, sizeof( s_fichier ));
	unsigned n = 0;
	uint8 *b = s_neuf ? NULL : (uint8 *)extras_file_read( s_fichier, &n );
	const char *source = "new";
	if( b ) source = "loaded";
	else if( !s_neuf )
	{
		// the one career from before per-skater careers goes to the first
		// skater who plays without a career of their own
		unsigned m = 0;
		void *fait = extras_file_read( "thug_ps4_career.moved", &m );
		if( !fait && ( b = (uint8 *)extras_file_read( s_ancien, &n )))
		{
			extras_file_write( "thug_ps4_career.moved", s_fichier, (unsigned)strlen( s_fichier ));
			source = "moved over from thug_ps4_career.dat";
		}
		free( fait );
	}
	s_neuf = false;
	Script::CStruct s;
	if( b ) Script::ReadFromBuffer( &s, b );
	free( b );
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
	VLOG( "PS4", "career in: %s %s, %d pro points, %d to spend, levels open %03x", s_fichier, source, gm->GetTotalNumberOfGoalPointsEarned(), gm->GetNumberOfGoalPoints(), s_ouverts );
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
// (THUG's story set aside, the PS4 one loaded); save = writes the PS4 save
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
		char f[64];
		nom_fichier( f, sizeof( f ));
		unsigned n = 0;
		uint8 *b = (uint8 *)extras_file_read( f, &n );
		int pts = 0;
		if( b )
		{
			Script::CStruct s;
			Script::ReadFromBuffer( &s, b );
			s.GetInteger( Script::GenerateCRC( "totalGoalPointsEarned" ), &pts, Script::NO_ASSERT );
			free( b );
		}
		pScript->GetParams()->AddInteger( "th4_points", pts );
		return b != NULL;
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
	else if( pParams->ContainsFlag( Script::GenerateCRC( "save" )) && s_actif )
	{
		Game::CGoalManager *gm = Game::GetGoalManager();
		if( gm ) gm->LevelUnload();
		sauve();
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
