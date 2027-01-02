/*****************************************************************************
**  THUG desktop -- each old game's career plays by that game's own rules   **
**  Code/Sk/Modules/Skate/desktop_rules.cpp                                 **
**                                                                          **
**  Marcus (2027-01-01): "as accurate as possible, even with the rules of   **
**  thps1-4 each individually having their rules": no getting off the       **
**  board, no manuals in the games that had none, no manual tricks a game   **
**  didn't have.                                                            **
**                                                                          **
**  The Pro Skater 3 career, from THPS3's own scripts (groundtricks,        **
**  grindscripts, liptricks, airtricks, tricks):                            **
**  - a plain manual only has the Pivot; the flatland tricks are reached    **
**    from a special manual, with THPS3's inputs;                           **
**  - its own grind to grind, lip to lip and double tap inputs;             **
**  - no walking, wallplant, wall push, acid drop, spine transfer, skitch,  **
**    pressure flips, power slide or perfect / sloppy landings (none of     **
**    those are in its scripts).                                            **
**  The tables themselves are compiled by custom_music.cpp (desktop_th3_r_).**
*****************************************************************************/

#ifdef THUG_DESKTOP

#include <core/defines.h>

#include <gel/scripting/script.h>
#include <gel/scripting/struct.h>
#include <gel/scripting/checksum.h>
#include <gel/scripting/symboltable.h>
#include <gel/scripting/array.h>
#include <gel/scripting/component.h>
#include "vita_log.h"

bool desktop_th4_active( void );			// desktop_th4_glue.cpp
extern "C" bool desktop_th3_classic( void );	// desktop_th3_glue.cpp
extern "C" int desktop_th3_game( void );

// Whose rules the level in progress plays by: 1-4 = that Pro Skater's
// career, 0 = THUG's.
int desktop_rules_game( void )
{
	if( desktop_th4_active()) return 4;
	if( desktop_th3_classic()) return desktop_th3_game();
	return 0;
}

// Pro Skater 1-3: none of the moves THPS4 and THUG added (spine transfer,
// skitch, acid drop, wallplant, wall push, perfect landings...).
bool desktop_rules_classic( void )
{
	const int g = desktop_rules_game();
	return g >= 1 && g <= 3;
}

// Career flags a game's rules force on (THUG's own expert mode switches).
bool desktop_rules_flag( int flag )
{
	const int g = desktop_rules_game();
	if( g == 0 ) return false;
	static int s_marche = -2, s_revert, s_manuel;
	if( s_marche == -2 )
	{
		s_marche = Script::GetInteger( Script::GenerateCRC( "FLAG_EXPERT_MODE_NO_WALKING" ), Script::NO_ASSERT );
		s_revert = Script::GetInteger( Script::GenerateCRC( "FLAG_EXPERT_MODE_NO_REVERTS" ), Script::NO_ASSERT );
		s_manuel = Script::GetInteger( Script::GenerateCRC( "FLAG_EXPERT_MODE_NO_MANUALS" ), Script::NO_ASSERT );
	}
	if( flag == 0 ) return false;
	if( flag == s_marche ) return true;			// nobody gets off the board before THUG
	if( flag == s_revert ) return g <= 2;		// THPS3 brought the revert
	if( flag == s_manuel ) return g == 1;		// THPS2 brought the manual
	return false;
}

namespace
{

// THUG's trick tables and what Pro Skater 3 has in their place
// (NULL = nothing: THPS3 has no such move).
struct Table { const char *thug; const char *th3; uint32 crc_thug, crc_th3; };
Table s_tables[] = {
	{ "GroundTricks",					"desktop_th3_r_GroundTricks" },
	{ "SkateToWalkTricks",				NULL },
	{ "PressureTricks2",				NULL },
	{ "WallplantOllie",					NULL },
	// manuals
	{ "ManualBranches",					"desktop_th3_r_ManualBranches" },
	{ "NoseManualBranches",				"desktop_th3_r_NoseManualBranches" },
	{ "FlatLandBranches",				"desktop_th3_r_FlatlandBranches" },	// special manuals only, see below
	{ "ToRail_Branches",				"desktop_th3_r_ToRail_Branches" },
	{ "CasperBranches",					"desktop_th3_r_CasperBranches" },
	{ "TruckstandBranches",				"desktop_th3_r_TruckstandBranches" },
	{ "HandstandBranches",				"desktop_th3_r_HandstandBranches" },
	{ "AntiCasperBranches",				NULL },
	{ "PogoBranches",					NULL },
	{ "SwitchFootPogo_Branches",		NULL },
	// grinds (Extra_FS_Grinds / Extra_BS_Grinds: by grind, see below)
	{ "GrindTaps_FS",					NULL },
	{ "GrindTaps_BS",					NULL },
	{ "GrindRelease",					NULL },
	// lip tricks
	{ "LipTrickExtras",					"desktop_th3_r_LipTrickExtras" },
	{ "InvertExtras",					"desktop_th3_r_InvertExtras" },
	// Double taps in the air: THPS3's are the Kickflip, Heelflip, Impossible
	// and both Shove-Its (THUG's same tables), Kickflip to Indy / Crail and the
	// Beni Fingerflip. No other trick turns into a second one.
	{ "DoubleKickflip",					"desktop_th3_r_KickflipExtras" },
	{ "Trick_SackTap",					"BenihanaFingerflip" },
	{ "Extra_360BackfootShoveIt",		NULL },
	{ "Extra_VarialKickflip",			NULL },
	{ "Extra_VarialHeelflip",			NULL },
	{ "Extra_360Hardflip",				NULL },
	{ "Extra_360InwardHeelflip",		NULL },
	{ "Extra_DBackfootKickflip",		NULL },
	{ "Extra_DBackfootHeelflip",		NULL },
	{ "Extra_OllieAirwalk",				NULL },
	{ "Extra_OllieNorth",				NULL },
	{ "Extra_FFImpossible",				NULL },
	{ "Extra_DoubleFingerFlip",			NULL },
	{ "Extra_DoubleSalFlip",			NULL },
	{ "Trick_360Varial",				NULL },
	{ "Trick_OneFootJapan",				NULL },
	{ "Extra_TuckKnee",					NULL },
	{ "Trick_BetweenTheLegs",			NULL },
	{ "Extra_CannonballFingerflip",		NULL },
	{ "Trick_Stalefish_Layback",		NULL },
	{ "Trick_CrookedCop",				NULL },
	{ "Trick_ChristAir",				NULL },
	{ "Trick_DelMarIndy",				NULL },
	{ "Trick_OneFootTailgrab",			NULL },
	{ "Trick_Judo",						NULL },
	{ "Extra_BSShifty",					NULL },
	{ "Trick_Method",					NULL },
	{ "Trick_Rocket",					NULL },
	{ "Trick_Seatbelt",					NULL },
	{ "Trick_Stiffy",					NULL },
};
const int NB_TABLES = sizeof( s_tables ) / sizeof( s_tables[0] );

uint32 existe( const char *nom )
{
	const uint32 c = Script::GenerateCRC( nom );
	return Script::GetArray( c, Script::NO_ASSERT ) ? c : 0;
}

// THPS3's grind to grind table depends on the grind in progress: 50-50,
// nose side, tail side; a boardslide or lipslide has none.
uint32 grind_th3( bool fs, Script::CStruct *p )
{
	uint32 init = 0;
	if( p ) p->GetChecksum( Script::GenerateCRC( "initanim" ), &init, Script::NO_ASSERT );
	static const char *s_sans[] = { "Init_FSBoardslide", "Init_BSBoardslide", "Init_FSLipslide", "Init_BSLipslide" };
	for( int i = 0; i < 4; ++i ) if( init == Script::GenerateCRC( s_sans[i] )) return 0;
	if( init == Script::GenerateCRC( "Init_FiftyFifty" ))
		return existe( fs ? "desktop_th3_r_5050_FS" : "desktop_th3_r_5050_BS" );
	const bool nose = p && ( p->ContainsFlag( Script::GenerateCRC( "Nollie" )) || p->ContainsComponentNamed( Script::GenerateCRC( "Nollie" )));
	if( nose ) return existe( fs ? "desktop_th3_r_Nose_FS" : "desktop_th3_r_Nose_BS" );
	return existe( fs ? "desktop_th3_r_Tail_FS" : "desktop_th3_r_Tail_BS" );
}

} // namespace

static uint32 table_du_jeu( uint32 table, Script::CStruct *p )
{
	const uint32 rien = Script::GenerateCRC( "NoTricks" );
	static const uint32 s_fs = Script::GenerateCRC( "Extra_FS_Grinds" ), s_bs = Script::GenerateCRC( "Extra_BS_Grinds" );
	static const uint32 s_flat = Script::GenerateCRC( "FlatLandBranches" );
	if( table == s_fs || table == s_bs )
	{
		const uint32 t = grind_th3( table == s_fs, p );
		return t ? t : rien;
	}
	// A plain Manual / Nose Manual (CheckCheese in its params) or a Pivot
	// (PlayCessSound) leads to no flatland trick in THPS3
	if( table == s_flat && p && ( p->ContainsFlag( Script::GenerateCRC( "CheckCheese" )) || p->ContainsFlag( Script::GenerateCRC( "PlayCessSound" ))))
		return rien;
	for( int i = 0; i < NB_TABLES; ++i )
	{
		Table &t = s_tables[i];
		if( !t.crc_thug )
		{
			t.crc_thug = Script::GenerateCRC( t.thug );
			t.crc_th3 = t.th3 ? Script::GenerateCRC( t.th3 ) : rien;
		}
		if( t.crc_thug != table ) continue;
		return !t.th3 || Script::GetArray( t.crc_th3, Script::NO_ASSERT ) ? t.crc_th3 : table;
	}
	return table;
}

// trickcomponent.cpp: a script hands the trick system the table 'table' (p =
// that script's own params): the one the career's game really has.
uint32 desktop_rules_tricks( uint32 table, Script::CStruct *p )
{
	if( desktop_rules_game() != 3 ) return table;
	const uint32 t = table_du_jeu( table, p );
	if( t != table )
	{
		static uint32 s_dits[64];	// log each swap once
		static int s_nb_dits = 0;
		int i = 0;
		while( i < s_nb_dits && s_dits[i] != ( table ^ t )) ++i;
		if( i == s_nb_dits && i < 64 )
		{
			s_dits[s_nb_dits++] = table ^ t;
			Script::CArray *a = Script::GetArray( t, Script::NO_ASSERT );
			const char *nom = table == Script::GenerateCRC( "Extra_FS_Grinds" ) ? "Extra_FS_Grinds" : table == Script::GenerateCRC( "Extra_BS_Grinds" ) ? "Extra_BS_Grinds" : "?";
			for( int k = 0; k < NB_TABLES; ++k ) if( s_tables[k].crc_thug == table ) nom = s_tables[k].thug;
			VLOG( "RULES", "THPS3 rules: %s replaced by THPS3's own (%d inputs)", nom, a ? (int)a->GetSize() : -1 );
		}
	}
	return t;
}

// Headless test runs only (THUG_PS3_TEST): every table is there and every
// trick it leads to exists.
void desktop_rules_selftest( void )
{
	static const char *s_grinds[] = { "desktop_th3_r_5050_FS", "desktop_th3_r_5050_BS", "desktop_th3_r_Nose_FS",
		"desktop_th3_r_Nose_BS", "desktop_th3_r_Tail_FS", "desktop_th3_r_Tail_BS" };
	int nb = 0, mauvais = 0;
	for( int i = 0; i < NB_TABLES + 6; ++i )
	{
		const char *nom = i < NB_TABLES ? s_tables[i].th3 : s_grinds[i - NB_TABLES];
		if( i < NB_TABLES && !Script::GetArray( Script::GenerateCRC( s_tables[i].thug ), Script::NO_ASSERT ))
			{ VLOG( "RULES", "selftest: THUG has no table %s", s_tables[i].thug ); ++mauvais; }
		if( !nom ) continue;
		Script::CArray *a = Script::GetArray( Script::GenerateCRC( nom ), Script::NO_ASSERT );
		if( !a ) { VLOG( "RULES", "selftest: table %s missing", nom ); ++mauvais; continue; }
		for( uint32 k = 0; k < a->GetSize(); ++k )
		{
			Script::CStruct *e = a->GetStructure( k ), *decl = NULL;
			++nb;
			if( !e->GetStructure( Script::GenerateCRC( "Trigger" ), &decl, Script::NO_ASSERT )) { VLOG( "RULES", "selftest: %s[%d] has no trigger", nom, (int)k ); ++mauvais; }
			uint32 scr = 0;
			if( !e->GetChecksum( Script::GenerateCRC( "scr" ), &scr, Script::NO_ASSERT ))
			{
				// { Trigger = { ... } Trick_X }: Trick_X is a structure of its own
				uint32 trick = 0;
				e->GetChecksum( (uint32)0, &trick, Script::NO_ASSERT );
				Script::CStruct *t = trick ? Script::GetStructure( trick, Script::NO_ASSERT ) : NULL;
				if( t ) t->GetChecksum( Script::GenerateCRC( "scr" ), &scr, Script::NO_ASSERT );
				else e->GetChecksum( Script::GenerateCRC( "scr" ), &scr, Script::NO_ASSERT );
			}
			if( !scr || !Script::ScriptExists( scr )) { VLOG( "RULES", "selftest: %s[%d] leads nowhere (%08x)", nom, (int)k, scr ); ++mauvais; }
		}
	}
	// the tables that depend on the trick in progress
	static const struct { const char *table, *init, *drapeau, *attendu; } s_cas[] = {
		{ "FlatLandBranches", NULL, "CheckCheese", "NoTricks" },				// plain manual
		{ "FlatLandBranches", NULL, "PlayCessSound", "NoTricks" },				// pivot
		{ "FlatLandBranches", NULL, "IsSpecial", "desktop_th3_r_FlatlandBranches" },
		{ "Extra_FS_Grinds", "Init_FiftyFifty", NULL, "desktop_th3_r_5050_FS" },
		{ "Extra_BS_Grinds", "Init_FiftyFifty", NULL, "desktop_th3_r_5050_BS" },
		{ "Extra_FS_Grinds", "Init_FSBoardslide", NULL, "NoTricks" },
		{ "Extra_BS_Grinds", "Init_Nosegrind", "Nollie", "desktop_th3_r_Nose_BS" },
		{ "Extra_FS_Grinds", "Init_Tailgrind", NULL, "desktop_th3_r_Tail_FS" },
		{ "Extra_FlatOut", NULL, NULL, "Extra_FlatOut" },						// not a table of ours: left alone
	};
	for( unsigned i = 0; i < sizeof( s_cas ) / sizeof( s_cas[0] ); ++i )
	{
		Script::CStruct *p = new Script::CStruct;
		if( s_cas[i].init ) p->AddChecksum( "initanim", Script::GenerateCRC( s_cas[i].init ));
		if( s_cas[i].drapeau ) p->AddChecksum( (uint32)0, Script::GenerateCRC( s_cas[i].drapeau ));
		++nb;
		if( table_du_jeu( Script::GenerateCRC( s_cas[i].table ), p ) != Script::GenerateCRC( s_cas[i].attendu ))
			{ VLOG( "RULES", "selftest: %s with %s %s is not %s", s_cas[i].table, s_cas[i].init ? s_cas[i].init : "-", s_cas[i].drapeau ? s_cas[i].drapeau : "-", s_cas[i].attendu ); ++mauvais; }
		delete p;
	}
	Script::SpawnScript( "desktop_rules_selftest_manual" );
	VLOG( "RULES", "selftest: game %d, %d inputs checked, %d wrong; walking off %d, reverts off %d, manuals off %d", desktop_rules_game(), nb, mauvais,
		(int)desktop_rules_flag( Script::GetInteger( "FLAG_EXPERT_MODE_NO_WALKING", Script::NO_ASSERT )),
		(int)desktop_rules_flag( Script::GetInteger( "FLAG_EXPERT_MODE_NO_REVERTS", Script::NO_ASSERT )),
		(int)desktop_rules_flag( Script::GetInteger( "FLAG_EXPERT_MODE_NO_MANUALS", Script::NO_ASSERT )));
}

namespace CFuncs
{

// @script | DesktopClassicRules | desktop: true while a Pro Skater 1-3 career
// level is on (their rules: no perfect landings, ...)
bool ScriptDesktopClassicRules( Script::CStruct *pParams, Script::CScript *pScript )
{
	return desktop_rules_classic();
}

} // namespace CFuncs

#endif // THUG_DESKTOP
