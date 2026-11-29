/*****************************************************************************
**  THUG desktop -- the Pro Skater 4 career                                 **
**  Code/Sk/Modules/Skate/desktop_th4_glue.cpp                              **
**                                                                          **
**  Story Options > PRO SKATER 4 plays the converted THPS4 levels' own      **
**  goals in career mode. Its progress is kept apart from THUG's story:     **
**  on the way in, the goal manager's memory (beaten goals, points, cash)   **
**  is set aside and the PS4 career's is loaded from thug_ps4_career.dat    **
**  next to the exe; on the way back to the main menu it is saved there and **
**  THUG's is put back. So Start New Story or loading a story save never    **
**  touches it, and story saves never get PS4 goals in them (Save Game and  **
**  the after-goal save prompt write the PS4 file instead while it runs).   **
**                                                                          **
**  Levels unlock with pro points (one per goal), as in THPS4: 8 per level, **
**  in THPS4's order (College, San Francisco, Alcatraz, Kona, Shipyard,     **
**  London, Zoo). THPS4 sold Carnival and Chicago in its secrets shop; here **
**  they come after the Zoo, 8 points each. The level select lists only     **
**  the THPS4 levels while the PS4 career runs, and THUG's story doesn't    **
**  list them at all. Global flags 500-508 mark the unlocked levels (only   **
**  set while the PS4 career runs).                                         **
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

#include "desktop_extras.h"
#include "vita_log.h"

namespace
{

static const char *s_fichier = "thug_ps4_career.dat";
static const char *s_dossiers[] = { "Sch", "SF2", "Alc", "Kon", "Jnk", "Lon", "Zoo", "Cnv", "Hof" };
static const char *s_noms[] = { "College", "San Francisco", "Alcatraz", "Kona", "Shipyard", "London", "Zoo", "Carnival", "Chicago" };
enum { NB = sizeof( s_dossiers ) / sizeof( s_dossiers[0] ), POINTS_NIVEAU = 8, DRAPEAU = 500, DRAPEAU_ZERO = 511 };

static bool               s_actif = false;
static Script::CStruct   *sp_histoire = NULL;	// THUG's story, set aside
static bool               s_zero = false;		// THUG Zero flag, set aside
static int                s_ouverts = 0;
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

static int ouverts( void )
{
	Game::CGoalManager *gm = Game::GetGoalManager();
	const int n = 1 + ( gm ? gm->GetTotalNumberOfGoalPointsEarned() : 0 ) / POINTS_NIVEAU;
	return n < NB ? n : NB;
}

static void drapeaux( int n )
{
	Obj::CSkaterCareer *c = Mdl::Skate::Instance()->GetCareer();
	for( int i = 0; i < NB; ++i )
		if( i < n ) c->SetGlobalFlag( DRAPEAU + i ); else c->UnSetGlobalFlag( DRAPEAU + i );
}

static void sauve( void )
{
	Game::CGoalManager *gm = Game::GetGoalManager();
	if( !gm ) return;
	Script::CStruct s;
	gm->DesktopExport( &s );
	const uint32 n = Script::CalculateBufferSize( &s, 4 * 1024 * 1024 );
	uint8 *b = (uint8 *)malloc( n );
	if( !b ) return;
	const uint32 w = Script::WriteToBuffer( &s, b, n, Script::NO_ASSERT );
	const int ok = w ? extras_file_write( s_fichier, b, w ) : 0;
	free( b );
	VLOG( "PS4", "career %s (%u bytes, %d pro points)", ok ? "saved" : "NOT saved", w, gm->GetTotalNumberOfGoalPointsEarned());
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

	unsigned n = 0;
	uint8 *b = (uint8 *)extras_file_read( s_fichier, &n );
	Script::CStruct s;
	if( b ) Script::ReadFromBuffer( &s, b );
	free( b );
	gm->DesktopImport( b ? &s : NULL );
	s_actif = true;
	s_ouverts = ouverts();
	drapeaux( s_ouverts );
	VLOG( "PS4", "career in: %s, %d pro points, %d levels open", b ? "loaded" : "new", gm->GetTotalNumberOfGoalPointsEarned(), s_ouverts );
}

static void sort( void )
{
	if( !s_actif ) return;
	sauve();
	Game::CGoalManager *gm = Game::GetGoalManager();
	if( gm ) gm->DesktopImport( sp_histoire );
	delete sp_histoire;
	sp_histoire = NULL;
	drapeaux( 0 );
	Obj::CSkaterCareer *c = Mdl::Skate::Instance()->GetCareer();
	int change = 0;
	for( int i = 0; i < NB_DRAPEAUX; ++i )
	{
		if( i >= DRAPEAU && i < DRAPEAU + NB ) continue;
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

static bool verrou( Game::CGoalManager *gm, Game::CGoal *g, int pts )
{
	if( g->HasWonGoal()) return false;
	Script::CStruct *p = g->GetParams();
	if( p->ContainsFlag( Script::GenerateCRC( "pro_specific_challenge" )) && pts < POINTS_PRO ) return true;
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
	if( s_actif && niveau( Mdl::Skate::Instance()->m_cur_level ) < 0 ) sort();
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
	const int n = ouverts();
	for( int i = s_ouverts; i < n; ++i )
	{
		char t[96];
		snprintf( t, sizeof( t ), "%s unlocked!\\nChange Level from the pause menu.", s_noms[i] );
		Script::CStruct p;
		p.AddString( "text", t );
		Script::SpawnScript( "desktop_th4_toast", &p );
	}
	if( n != s_ouverts ) drapeaux( n );
	s_ouverts = n;
}
} // namespace Mdl

namespace CFuncs
{

// @script | DesktopTH4Career | desktop: on = the Pro Skater 4 career starts
// (THUG's story set aside, the PS4 one loaded); save = writes the PS4 save
bool ScriptDesktopTH4Career( Script::CStruct *pParams, Script::CScript *pScript )
{
	if( pParams->ContainsFlag( Script::GenerateCRC( "on" ))) entre();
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
	return true;
}

} // namespace CFuncs

#endif
