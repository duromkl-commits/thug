/*****************************************************************************
**  THUG desktop -- the Pro Skater 3 career                                 **
**  Code/Sk/Modules/Skate/desktop_th3_glue.cpp                              **
**                                                                          **
**  Story Mode > PRO SKATER 3 > Play Career > pick a skater > Play Level    **
**  (and PRO SKATER 1 the same way: s_jeu = 1, s_tab1, thps1_career.txt)   **
**  lists THPS3's nine career levels (the ReTHAWed conversions, rt_*), each **
**  open by THPS3's own rules (goal_scripts.qb EndRun_CheckForLevelsOpen).  **
**  A level plays as THPS3 did: two-minute runs (THUG's Single Session) with **
**  every goal live at once. The goals, their texts and scores come from    **
**  Marcus's THPS3 PC data (FoundryGoalParams & co, <Level>ScoreParams):     **
**                                                                          **
**    0-2 High / Pro / Sick score   (score during the run)                 **
**    3   S-K-A-T-E                 (letters at THPS3's TRG_Goal_Letter     **
**                                   nodes, the line THPS3 gave that pro)  **
**    4   Secret Tape               (TRG_Goal_Secret_Tape)                  **
**    5   Trickspot                 (street or vert, by the skater's style) **
**    6-8 the level's three scripted goals                                  **
**                                                                          **
**  The scripted goals and trickspots run on ReTHAWed's own level scripts,  **
**  kept in the converted levels: they flag goals named                     **
**  z_<zone>_classic_goal_collect<N> through the GoalManager_ functions.    **
**  Those names are answered here (desktop_th3_goal_hook, GoalManager.cpp)  **
**  and mapped to THPS3's goals. The THPS3 scripts' own Got_ScriptedN /     **
**  Got_TrickSpot calls land here too (DesktopTH3Got).                      **
**                                                                          **
**  Rio, Skater Island and Tokyo are THPS3's competitions, run as its      **
**  StandardGameFlow did (gameflow.qb, comp_scripts.qb, judges.qb): three   **
**  one-minute heats, each opened by "First Run / Second Run / Final Run",  **
**  judged by five judges (THUG still has THPS3/4's CCompetition: the run   **
**  score maps to points through <Level>ScoreParams, bails cost points),   **
**  then the standings of eight skaters (the best two heats count). After  **
**  the final heat (or End Competition) the placing: 1st/2nd/3rd = gold/    **
**  silver/bronze with THPS3's end cameras, then the end-of-run menu.       **
**  Cameras, peds and the level's own comp scripts come from the level's   **
**  <Level>CompParams (RioCompParams...).                                   **
**                                                                          **
**  The pause menu is THPS3's career one (Continue, Retry, Edit Tricks,     **
**  View Goals List, Sound Options, End Run / End Competition, Skip to     **
**  Restart; custom_music.cpp desktop_th3_pause_items). A run ends at time  **
**  up or End Run once the skater lands, then the high scores and the      **
**  end-of-run menu (Continue / Retry start a new run): no skating with no **
**  clock (DesktopTH3Run).                                                  **
**                                                                          **
**  Each skater has a career of their own (like the PS4 one), all kept in   **
**  thug_ps3_career.dat next to the game and saved as soon as a goal falls. **
**  Global flags 480-488 mark the open levels while the career is picked.   **
*****************************************************************************/

#ifdef THUG_DESKTOP

#include <core/defines.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <ctype.h>
#include <math.h>
#include <map>
#include <deque>
#include <vector>
#include <string>

#include <gel/scripting/script.h>
#include <gel/scripting/struct.h>
#include <gel/scripting/checksum.h>
#include <gel/scripting/utils.h>
#include <gel/scripting/symboltable.h>
#include <gel/scripting/component.h>
#include <sk/modules/skate/skate.h>
#include <sk/modules/skate/gamemode.h>
#include <sk/modules/skate/goalmanager.h>
#include <sk/modules/skate/goal.h>
#include <sk/modules/skate/score.h>
#include <sk/modules/skate/competition.h>
#include <sk/modules/frontend/frontend.h>
#include <sk/objects/skater.h>
#include <sk/objects/skatercareer.h>
#include <sk/objects/skaterprofile.h>
#include <sk/objects/playerprofilemanager.h>
#include <sk/scripting/nodearray.h>
#include <sys/timer.h>
#include <sys/mem/memman.h>
#include <gel/components/animationcomponent.h>
#include <gel/object/compositeobjectmanager.h>

#include "desktop_extras.h"
#include "vita_log.h"

#include <string>

void desktop_rules_selftest( void );	// desktop_rules.cpp

namespace
{

static inline uint32 crc( const char *s ) { return Script::GenerateCRC( s ); }

enum { G_HIGH, G_PRO, G_SICK, G_SKATE, G_TAPE, G_TS, G_S1, G_S2, G_S3, NB_G };
enum { NB_NIV = 9, DRAPEAU3_ = 480, DRAPEAU1 = 490, TEMPS_COMP = 60 };
#define DRAPEAU3 ( s_jeu == 1 ? DRAPEAU1 : DRAPEAU3_ )

struct Id3 { const char *nom; int but; int drapeaux; };	// ReTHAWed goal -> THPS3 goal, flags it needs

struct Niveau3
{
	const char *dossier, *zone, *nom;
	bool comp;
	int s[3];			// High/Pro/Sick, or Bronze/Silver/Gold
	const char *ts_rue, *ts_vert, *sc[3];
	Id3 ids[3];
};

static int s_jeu = 3;	// whose career: 3 = Pro Skater 3, 1 = Pro Skater 1

// THPS3's texts and scores (goal_scripts.qb <Level>ScoreParams, the designer
// scripts' <Level>GoalParams), in THPS3's career order.
static const Niveau3 s_tab3[NB_NIV] = {
	{ "rt_found", "found", "Foundry", false, { 10000, 30000, 60000 },
	  "50-50 TC's Rail", "Cannonball Over the Half Pipe",
	  { "Grind the Molten Bucket", "Un-Jam 5 Valves", "Soak the Foreman" },
	  { { "collect2", G_S1, 1 }, { "collect3", G_S2, 5 }, { "collect", G_S3, 1 } } },
	{ "rt_th3can", "th3can", "Canada", false, { 35000, 70000, 120000 },
	  "Nosegrind Around the Horn", "Melon Grab Over the Blade",
	  { "Bury that Bully!", "Impress the Skaters", "Get Chuck Unstuck" },
	  { { "collect2", G_S1, 1 }, { "collect3", G_S2, 5 }, { "collect", G_S3, 1 } } },
	{ "rt_rio", "rio", "Rio", true, { 25000, 70000, 120000 },
	  NULL, NULL, { NULL, NULL, NULL }, { { NULL, 0, 0 }, { NULL, 0, 0 }, { NULL, 0, 0 } } },
	{ "rt_sub", "sub", "Suburbia", false, { 55000, 110000, 200000 },
	  "Heelflip the Trailer Hop", "Nosegrab Between The Ramps",
	  { "Help The Thin Man", "Restore Power To The Dish", "Squash 5 Pumpkins" },
	  { { "collect2", G_S1, 1 }, { "collect3", G_S2, 4 }, { "collect", G_S3, 5 } } },
	{ "rt_th3ap", "th3ap", "Airport", false, { 75000, 150000, 300000 },
	  "Crooked Grind Around Baggage Claim", "Airwalk Over an Escalator",
	  { "Get the tickets to your Skate Buddy", "Stop the pickpockets", "Visit 10 countries" },
	  { { "collect2", G_S1, 1 }, { "collect3", G_S2, 5 }, { "collect", G_S3, 10 } } },
	{ "rt_si", "si", "Skater Island", true, { 45000, 80000, 150000 },
	  NULL, NULL, { NULL, NULL, NULL }, { { NULL, 0, 0 }, { NULL, 0, 0 }, { NULL, 0, 0 } } },
	{ "rt_la", "la", "Los Angeles", false, { 100000, 190000, 400000 },
	  "Varial Kickflip the Tower Rails Gap", "One Foot Japan the Tower Poppin' Transfer",
	  { "Start the Earthquake", "Block the Car Chase", "Free Ballin'" },
	  { { "collect2", G_S1, 1 }, { "collect3", G_S2, 1 }, { "collect", G_S3, 2 } } },
	{ "rt_tok", "tok", "Tokyo", true, { 100000, 150000, 200000 },
	  NULL, NULL, { NULL, NULL, NULL }, { { NULL, 0, 0 }, { NULL, 0, 0 }, { NULL, 0, 0 } } },
	{ "rt_crushp", "crushp", "Cruise Ship", false, { 150000, 225000, 500000 },
	  "Noseblunt Slide an Awning", "Invert the High Wires",
	  { "Raise the Ferry", "Trash the Museum", "Impress the Neversoft Girls" },
	  { { "collect2", G_S1, 1 }, { "collect3", G_S2, 1 }, { "collect", G_S3, 7 } } },
};

// Pro Skater 1: its PS1 exe's own level table (SLUS_008.60 at 0x95b98: name,
// object noun, high / pro score) in its career order. Five tapes a level:
// HI SCORE, PRO SCORE, S-K-A-T-E, 5 <objects> (G_S1) and the HIDDEN TAPE; the
// Skate Park, Burnside and Roswell are competitions. School and Downhill Jam
// are THUG's own (Old School, Old Downhill Jam); Streets (rt_th1sf) is
// converted from the PS1 disc, ReTHAWed never remade it.
// The letters, tape and object positions come from thps1_career.txt (the
// level threads' findings, see th1_data below), not from this table.
static const Niveau3 s_tab1[NB_NIV] = {
	{ "rt_ware", "ware", "Warehouse", false, { 5000, 15000, 0 }, NULL, NULL, { "boxes", NULL, NULL }, { { NULL, 0, 0 }, { NULL, 0, 0 }, { NULL, 0, 0 } } },
	{ "SC", "sc", "School", false, { 7500, 25000, 0 }, NULL, NULL, { "lunch tables", NULL, NULL }, { { NULL, 0, 0 }, { NULL, 0, 0 }, { NULL, 0, 0 } } },
	{ "rt_ma", "ma", "Mall", false, { 10000, 30000, 0 }, NULL, NULL, { "mall directories", NULL, NULL }, { { NULL, 0, 0 }, { NULL, 0, 0 }, { NULL, 0, 0 } } },
	{ "rt_ch", "ch", "Skate Park", true, { 0, 0, 0 }, NULL, NULL, { NULL, NULL, NULL }, { { NULL, 0, 0 }, { NULL, 0, 0 }, { NULL, 0, 0 } } },
	{ "rt_dn", "dn", "Downtown", false, { 15000, 40000, 0 }, NULL, NULL, { "signs", NULL, NULL }, { { NULL, 0, 0 }, { NULL, 0, 0 }, { NULL, 0, 0 } } },
	{ "DJ", "dj", "Downhill Jam", false, { 20000, 40000, 0 }, NULL, NULL, { "valves", NULL, NULL }, { { NULL, 0, 0 }, { NULL, 0, 0 }, { NULL, 0, 0 } } },
	{ "rt_burn", "burn", "Burnside", true, { 0, 0, 0 }, NULL, NULL, { NULL, NULL, NULL }, { { NULL, 0, 0 }, { NULL, 0, 0 }, { NULL, 0, 0 } } },
	{ "rt_th1sf", "th1sf", "Streets", false, { 25000, 50000, 0 }, NULL, NULL, { "cop cars", NULL, NULL }, { { NULL, 0, 0 }, { NULL, 0, 0 }, { NULL, 0, 0 } } },
	{ "rt_ros", "ros", "Roswell", true, { 0, 0, 0 }, NULL, NULL, { NULL, NULL, NULL }, { { NULL, 0, 0 }, { NULL, 0, 0 }, { NULL, 0, 0 } } },
};
#define s_tab ( s_jeu == 1 ? s_tab1 : s_tab3 )

// Pro Skater 1's per-level data, read from thps1_career.txt next to the game:
//   <folder> S|K|A|T|E|tape x y z     a pickup, in the level's coordinates
//   <folder> object x y z [model|-] [radius]  one of the 5 objects (within
//                                     radius, 96 by default = got); with a
//                                     model, it stands there until then
//   unlock <folder> <tapes> <medals>  what opens that level
//   <folder> start x y z heading        where THPS1 starts a run (heading in
//                                     degrees, like a restart node's Angles Y)
// Levels with no line for a pickup simply don't have it yet.
struct Th1 { bool a[6]; float p[6][3]; int nobj; float obj[8][3]; char modele[8][96]; float rayon[8]; int tapes, medals; bool depart; float dep[4]; };
static Th1 s_th1[NB_NIV];
static bool s_th1_lu = false;

static void th1_data( void )
{
	if( s_th1_lu ) return;
	s_th1_lu = true;
	memset( s_th1, 0, sizeof( s_th1 ));
	for( int i = 1; i < NB_NIV; ++i ) s_th1[i].tapes = 999;	// closed until the file says
	unsigned n = 0;
	char *t = (char *)extras_file_read( "thps1_career.txt", &n );
	if( !t ) { VLOG( "PS1", "thps1_career.txt not found" ); return; }
	std::string tout( t, n );
	free( t );
	size_t d = 0;
	int lignes = 0;
	while( d < tout.size())
	{
		size_t f = tout.find( '\n', d );
		if( f == std::string::npos ) f = tout.size();
		const std::string l = tout.substr( d, f - d );
		d = f + 1;
		char a[32], b[32];
		float x, y, z;
		int u, v;
		if( l.empty() || l[0] == '#' ) continue;
		int niv = -1;
		if( sscanf( l.c_str(), "unlock %31s %d %d", a, &u, &v ) == 3 )
		{
			for( int i = 0; i < NB_NIV; ++i ) if( s_tab1[i].dossier && !strcasecmp( a, s_tab1[i].dossier )) niv = i;
			if( niv >= 0 ) { s_th1[niv].tapes = u; s_th1[niv].medals = v; ++lignes; }
			continue;
		}
		if( sscanf( l.c_str(), "%31s %31s %f %f %f", a, b, &x, &y, &z ) != 5 ) continue;
		for( int i = 0; i < NB_NIV; ++i ) if( s_tab1[i].dossier && !strcasecmp( a, s_tab1[i].dossier )) niv = i;
		if( niv < 0 ) continue;
		Th1 &e = s_th1[niv];
		if( !strcasecmp( b, "start" ))
		{
			float h = 0.0f;
			sscanf( l.c_str(), "%*s %*s %*f %*f %*f %f", &h );
			e.depart = true; e.dep[0] = x; e.dep[1] = y; e.dep[2] = z; e.dep[3] = h; ++lignes;
			continue;
		}
		static const char *k[6] = { "S", "K", "A", "T", "E", "tape" };
		for( int j = 0; j < 6; ++j )
			if( !strcasecmp( b, k[j] )) { e.a[j] = true; e.p[j][0] = x; e.p[j][1] = y; e.p[j][2] = z; ++lignes; }
		if( !strcasecmp( b, "object" ) && e.nobj < 8 )
		{
			e.obj[e.nobj][0] = x; e.obj[e.nobj][1] = y; e.obj[e.nobj][2] = z;
			char mo[96] = "";
			float r = 96.0f;
			const int k2 = sscanf( l.c_str(), "%*s %*s %*f %*f %*f %95s %f", mo, &r );
			if( k2 < 1 || !strcmp( mo, "-" )) mo[0] = 0;
			strcpy( e.modele[e.nobj], mo );
			e.rayon[e.nobj] = r > 0 ? r : 96.0f;
			++e.nobj; ++lignes;
		}
	}
	VLOG( "PS1", "thps1_career.txt: %d lines used", lignes );
}

// The secret tapes: ReTHAWed dropped THPS3's TRG_Goal_Secret_Tape nodes;
// their THPS3 positions (Foun/Can/Sub/Ap/LA/Shp.qb, Z negated like every node)
static const float s_cassettes[NB_NIV][3] = {
	{ -4060.66f, 429.001f, 243.578f }, { 5777.41f, 504.17f, 7354.06f }, { 0, 0, 0 },
	{ -1206.68f, 583.329f, 1351.71f }, { -2482.72f, -617.968f, 826.68f }, { 0, 0, 0 },
	{ 527.524f, 649.466f, 5611.26f }, { 0, 0, 0 }, { 692.856f, 934.205f, 3993.82f } };

static const char *s_modeles[6] = {
	"gameobjects\\skate\\letter_s\\letter_s.mdl", "gameobjects\\skate\\letter_k\\letter_k.mdl",
	"gameobjects\\skate\\letter_a\\letter_a.mdl", "gameobjects\\skate\\letter_t\\letter_t.mdl",
	"gameobjects\\skate\\letter_e\\letter_e.mdl", "gameobjects\\secret_tape\\secret_tape.mdl" };
static const char *s_medailles[4] = { "", "BRONZE", "SILVER", "GOLD" };

// ---- careers ----

struct Car3 { uint16 buts[NB_NIV]; uint8 medaille[NB_NIV]; };	// medaille 0 none, 1-3 bronze-gold
static std::map<uint32, Car3> s_car;
static bool s_lu = false;
#define s_fichier ( s_jeu == 1 ? "thug_ps1_career.dat" : "thug_ps3_career.dat" )

static uint32 cle( void )
{
	Obj::CSkaterProfile *pr = Mdl::Skate::Instance()->GetCurrentProfile();
	return pr ? pr->GetSkaterNameChecksum() : 0u;
}

static void lit( void )
{
	if( s_lu ) return;
	s_lu = true;
	s_car.clear();	// this game's careers only
	unsigned n = 0;
	char *t = (char *)extras_file_read( s_fichier, &n );
	if( !t ) return;
	std::string tout( t, n );
	free( t );
	size_t d = 0;
	while( d < tout.size())
	{
		size_t f = tout.find( '\n', d );
		if( f == std::string::npos ) f = tout.size();
		const std::string ligne = tout.substr( d, f - d );
		d = f + 1;
		unsigned k = 0, b[NB_NIV], m[NB_NIV];
		if( sscanf( ligne.c_str(), "%x %u %u %u %u %u %u %u %u %u %u %u %u %u %u %u %u %u %u", &k,
		            &b[0], &b[1], &b[2], &b[3], &b[4], &b[5], &b[6], &b[7], &b[8],
		            &m[0], &m[1], &m[2], &m[3], &m[4], &m[5], &m[6], &m[7], &m[8] ) == 19 )
		{
			Car3 &c = s_car[k];
			for( int i = 0; i < NB_NIV; ++i ) { c.buts[i] = (uint16)b[i]; c.medaille[i] = (uint8)( m[i] > 3 ? 3 : m[i] ); }
		}
	}
	VLOG( "PS3", "career file read: %d skaters", (int)s_car.size());
}

static void ecrit( void )
{
	std::string t;
	for( std::map<uint32, Car3>::const_iterator i = s_car.begin(); i != s_car.end(); ++i )
	{
		char l[256];
		const Car3 &c = i->second;
		snprintf( l, sizeof( l ), "%08x %u %u %u %u %u %u %u %u %u %u %u %u %u %u %u %u %u %u\n", (unsigned)i->first,
		          c.buts[0], c.buts[1], c.buts[2], c.buts[3], c.buts[4], c.buts[5], c.buts[6], c.buts[7], c.buts[8],
		          c.medaille[0], c.medaille[1], c.medaille[2], c.medaille[3], c.medaille[4], c.medaille[5], c.medaille[6], c.medaille[7], c.medaille[8] );
		t += l;
	}
	extras_file_write( s_fichier, t.data(), (unsigned)t.size());
}

static Car3 &car( void )
{
	lit();
	const uint32 k = cle();
	std::map<uint32, Car3>::iterator i = s_car.find( k );
	if( i == s_car.end())
	{
		Car3 c;
		memset( &c, 0, sizeof( c ));
		i = s_car.insert( std::make_pair( k, c )).first;
	}
	return i->second;
}

static int nb_buts( const Car3 &c )
{
	int n = 0;
	for( int i = 0; i < NB_NIV; ++i ) for( int g = 0; g < NB_G; ++g ) if( c.buts[i] & ( 1 << g )) ++n;
	return n;
}

static int nb_medailles( const Car3 &c )
{
	int n = 0;
	for( int i = 0; i < NB_NIV; ++i ) if( c.medaille[i] ) ++n;
	return n;
}

// THPS3's EndRun_CheckForLevelsOpen (nested: each needs the one before) and
// its Cruise Ship rule (3 medals).
static int ouverts( const Car3 &c )
{
	const int g = nb_buts( c ), m = nb_medailles( c );
	if( s_jeu == 1 )
	{
		// Pro Skater 1: each level by its tapes / medals (thps1_career.txt)
		th1_data();
		int o = 1;
		for( int i = 1; i < NB_NIV; ++i )
			if( s_tab1[i].dossier && g >= s_th1[i].tapes && m >= s_th1[i].medals ) o |= 1 << i;
		return o;
	}
	int o = 1;							// Foundry
	if( g >= 3 ) { o |= 1 << 1;					// Canada
	 if( g >= 10 ) { o |= 1 << 2;					// Rio
	  if( m >= 1 ) { o |= 1 << 3;					// Suburbia
	   if( g >= 18 ) { o |= 1 << 4;				// Airport
	    if( g >= 26 ) { o |= 1 << 5;				// Skater Island
	     if( m >= 2 ) { o |= 1 << 6;				// Los Angeles
	      if( g >= 35 ) o |= 1 << 7; } } } } } }		// Tokyo
	if( m >= 3 ) o |= 1 << 8;					// Cruise Ship
	return o;
}

// ---- the skater: THPS3's SKATE line and trick style ----

// goal_scripts.qb StartRunScript: SKATE_LINE1-3 per pro, everyone else
// (the created skater, THUG's own) line 3. Matched on the display name.
static int ligne_skate( void )
{
	static const struct { const char *nom; int l; } t[] = {
		{ "Hawk", 1 }, { "Caballero", 2 }, { "Campbell", 3 }, { "Glifberg", 1 }, { "Koston", 2 },
		{ "Lasek", 3 }, { "Margera", 1 }, { "Mullen", 2 }, { "Muska", 3 }, { "Reynolds", 1 },
		{ "Rowley", 2 }, { "Steamer", 3 }, { "Thomas", 1 }, { "Carrera", 2 }, { "Officer Dick", 1 },
		{ "Demoness", 2 }, { "Wolverine", 3 }, { "Maul", 1 }, { "Slater", 2 }, { "Ollie", 3 } };
	Obj::CSkaterProfile *pr = Mdl::Skate::Instance()->GetCurrentProfile();
	const char *n = pr ? pr->GetDisplayName() : NULL;
	if( n )
		for( size_t i = 0; i < sizeof( t ) / sizeof( t[0] ); ++i )
		{
			const size_t a = strlen( n ), b = strlen( t[i].nom );
			if( a >= b && !strcasecmp( n + a - b, t[i].nom )) return t[i].l;
		}
	return 3;
}

static bool vert( void )
{
	Obj::CSkaterProfile *pr = Mdl::Skate::Instance()->GetCurrentProfile();
	uint32 s = 0;
	return pr && pr->GetInfo()->GetChecksum( crc( "trickstyle" ), &s, Script::NO_ASSERT ) && s == crc( "vert" );
}

// ---- state ----

static bool  s_choix = false;		// PRO SKATER 3 picked (from its Play Career to the main menu)
static bool  s_drap[NB_NIV];		// the global flags as they were before
static bool  s_drap_mis = false;
static int   s_niv = -1;			// THPS3 level loaded
static bool  s_course = false;		// a run is on
static bool  s_fini = false;		// a run is over: the end-of-run menu is up until the next run starts
static int   s_flags[NB_G];		// ReTHAWed goal flags this run (bit per got_N)
static bool  s_pris[6];			// S K A T E, tape: picked up this run
static bool  s_obj[8];			// Pro Skater 1: its 5 objects got this run
static bool  s_place[6];
static bool  s_existe[6];
static Mth::Vector s_pos[6];
static int   s_meilleur = 0;		// best score this run (competitions)
static bool  s_auto = false;		// start the run once the skater gets going (level just loaded)
static int   s_images = 0;			// frames since the level loaded
static bool  s_intro = false;		// the level intro (camera, name, goals) is on: no run yet
static bool  s_intro_vu = false;	// shown since this level loaded

// THPS3's competitions (see the top): its ScoreParams (comp_scripts.qb)
struct Comp3 { const char *params; float bronze, silver, gold, bail; };
static const Comp3 s_comps[NB_NIV] = {
	{ NULL }, { NULL }, { "RioCompParams", 80.0f, 85.0f, 90.0f, 0.25f }, { NULL }, { NULL },
	{ "SICompParams", 85.0f, 90.0f, 93.0f, 0.35f }, { NULL }, { "TokCompParams", 90.0f, 92.5f, 95.0f, 0.5f }, { NULL } };
enum { CP_AUCUN, CP_ATTENTE, CP_MANCHE, CP_JUGES, CP_PLACE, CP_FINI };
static int   s_cphase = CP_AUCUN;	// where the competition is
static int   s_manche = 0;			// heat 1-3
static bool  s_cfin = false;		// End Competition chosen
static int   s_cimages = 0;			// frames in this phase (never stuck)

static bool comp( void ) { return s_niv >= 0 && s_tab[s_niv].comp; }

// ---- THPS1's competitions (PS1 SLUS_008.60, traced 2027-01-02; notes:
// /mnt/project-files/thps1/comp-rules.md). Not THUG's CCompetition: THPS1
// had 10 pros, a points-to-score curve of its own per level and opponents
// that never skate (fixed tiers). Scores in tenths, 99.9 at most.
//   comp start 0x800740b4, player's judges 0x80074350, opponents 0x80074b94,
//   standings 0x80074d10. Level table 0x800a5398 words 6-8 = A/B/C points.

enum { TH1_PROS = 10, TH1_JUGES = 5, TH1_MANCHES = 3 };

// the PS1 skater table (0x800a4528), in its order
static const char *s_th1_pros[TH1_PROS] = { "Tony Hawk", "Bob Burnquist", "Geoff Rowley", "Bucky Lasek", "Chad Muska",
	"Kareem Campbell", "Andrew Reynolds", "Rune Glifberg", "Jamie Thomas", "Elissa Steamer" };

struct Comp1 { int a, b, c; int g0, g1, g2, g3, bas; };		// level words 6-8; gp+0xf40..0xf48
static const Comp1 *c1_params( int niv1 )
{
	// Roswell (PS1 level 8) gets its own judge set at comp start, every other comp the first
	static const Comp1 chi = { 15000, 10000,  5000, 975, 920, 870, 820, 520 };
	static const Comp1 bur = { 25000, 20000, 15000, 975, 920, 870, 820, 520 };
	static const Comp1 ros = { 35000, 30000, 25000, 975, 935, 910, 860, 770 };
	return niv1 == 3 ? &chi : niv1 == 6 ? &bur : niv1 == 8 ? &ros : NULL;
}

struct Cp1
{
	const Comp1 *p;
	int   moi;						// the player's slot (0-9)
	std::string noms[TH1_PROS];
	int   rang[TH1_PROS];			// opponents' tier 0-8 (shuffled), player 0xff
	int   fav[TH1_JUGES], bonus[TH1_JUGES], hai[TH1_JUGES], malus[TH1_JUGES];
	int   manche[TH1_PROS][TH1_MANCHES];	// heat scores, tenths
	int   juges[TH1_JUGES];			// the player's judges this heat
	int   haut, bas;				// judge dropped high / low
	int   faites;					// heats judged
	int   bails;					// bails in the heat on
	int   ordre[TH1_PROS];			// standings, best first
};
static Cp1 s_c1;

static int c1_rnd( int n ) { return n > 0 ? Mth::Rnd( n ) : 0; }	// the exe's rand()%n (0x8004794c)

// the board as it stands: the 2 best heats summed (after heat 1, heat 1)
static int c1_total( int i )
{
	const int *h = s_c1.manche[i];
	if( s_c1.faites <= 1 ) return h[0];
	if( h[0] < h[1] && h[0] < h[2] ) return h[1] + h[2];
	if( h[1] < h[0] && h[1] < h[2] ) return h[0] + h[2];
	return h[0] + h[1];
}

static void c1_classe( void )
{
	for( int i = 0; i < TH1_PROS; ++i ) s_c1.ordre[i] = i;
	for( int i = 1; i < TH1_PROS; ++i )		// insertion sort, ties keep their order (as the exe)
		for( int k = i; k > 0 && c1_total( s_c1.ordre[k] ) > c1_total( s_c1.ordre[k - 1] ); --k )
		{ int t = s_c1.ordre[k]; s_c1.ordre[k] = s_c1.ordre[k - 1]; s_c1.ordre[k - 1] = t; }
}

static int c1_place( void )
{
	for( int i = 0; i < TH1_PROS; ++i ) if( s_c1.ordre[i] == s_c1.moi ) return i + 1;
	return TH1_PROS;
}

// comp start: the field, the judges' likes, the opponents' tiers
static bool c1_debut( int niv1, const char *nom )
{
	memset( s_c1.rang, 0, sizeof( s_c1.rang ));
	s_c1.p = c1_params( niv1 );
	if( !s_c1.p ) return false;
	// the player skates in their own pro's slot; anyone else (Officer Dick in
	// THPS1, here every non-THPS1 skater) takes a random pro's
	s_c1.moi = -1;
	for( int i = 0; i < TH1_PROS; ++i )
	{
		s_c1.noms[i] = s_th1_pros[i];
		if( nom && !strcasecmp( nom, s_th1_pros[i] )) s_c1.moi = i;
	}
	if( s_c1.moi < 0 ) s_c1.moi = c1_rnd( TH1_PROS );
	if( nom && *nom ) s_c1.noms[s_c1.moi] = nom;
	for( int j = 0; j < TH1_JUGES; ++j )
	{
		s_c1.fav[j] = c1_rnd( 10 ); s_c1.hai[j] = c1_rnd( 10 );
		s_c1.bonus[j] = c1_rnd( 30 ); s_c1.malus[j] = c1_rnd( 30 );
	}
	// ranks: a shuffle of 0-9 with the 9 dealt to the player's slot swapped out
	int r[TH1_PROS];
	for( int i = 0; i < TH1_PROS; ++i ) r[i] = -1;
	for( int k = 0; k < TH1_PROS; ++k )
	{
		int n = c1_rnd( TH1_PROS - k ), i = -1;
		while( n >= 0 ) { ++i; if( r[i] < 0 ) --n; }
		r[i] = k;
	}
	for( int i = 0; i < TH1_PROS; ++i ) if( r[i] == 9 ) r[i] = r[s_c1.moi];
	r[s_c1.moi] = 0xff;
	for( int i = 0; i < TH1_PROS; ++i ) s_c1.rang[i] = r[i];
	memset( s_c1.manche, 0, sizeof( s_c1.manche ));
	s_c1.faites = 0;
	s_c1.bails = 0;
	c1_classe();
	return true;
}

// one judge's score for s points (tenths): the curve, then bails, a wobble
// and the judge's likes (0x800743c0..0x80074610)
static int c1_juge( int j, int s )
{
	const Comp1 &p = *s_c1.p;
	int v;
	if( s > 2 * p.a )      v = p.g0 + (int)((int64)( 1000 - p.g0 ) * ( s - 2 * p.a ) / ( 3 * p.a ));
	else if( s > p.a )     v = p.g1 + ( p.g0 - p.g1 ) * (int64)( s - p.a ) / p.a;
	else if( s > p.b )     v = p.g2 + ( p.g1 - p.g2 ) * (int64)( s - p.b ) / ( p.a - p.b );
	else if( s > p.c )     v = p.g3 + ( p.g2 - p.g3 ) * (int64)( s - p.c ) / ( p.b - p.c );
	else                   v = 300 + ( p.g3 - 300 ) * (int64)s / p.c;
	int b = s_c1.bails * ( c1_rnd( 15 ) + 10 );
	if( b > 300 ) b = 300;
	v = v > b ? v - b : 0;
	v -= c1_rnd( 8 );
	if( s_c1.fav[j] == s_c1.moi ) v += s_c1.bonus[j];
	if( s_c1.hai[j] == s_c1.moi && v > s_c1.malus[j] ) v -= s_c1.malus[j];
	if( v < 0 ) v = 0;
	if( v >= 1000 ) v = 999;
	if( s == 0 ) v = 0;
	return v;
}

// a heat judged: the player's 5 judges (high + low dropped, the middle 3
// averaged) and every opponent's heat (0x80074b94)
static void c1_manche( int s )
{
	if( s_c1.faites >= TH1_MANCHES ) return;
	const Comp1 &p = *s_c1.p;
	const int h = s_c1.faites;
	for( int j = 0; j < TH1_JUGES; ++j ) s_c1.juges[j] = c1_juge( j, s );
	s_c1.haut = 0;
	for( int j = 0; j < TH1_JUGES; ++j ) if( s_c1.juges[j] > s_c1.juges[s_c1.haut] ) s_c1.haut = j;
	s_c1.bas = s_c1.haut ? 0 : 1;
	for( int j = 0; j < TH1_JUGES; ++j ) if( j != s_c1.haut && s_c1.juges[j] < s_c1.juges[s_c1.bas] ) s_c1.bas = j;
	int t = 0;
	for( int j = 0; j < TH1_JUGES; ++j ) if( j != s_c1.haut && j != s_c1.bas ) t += s_c1.juges[j];
	s_c1.manche[s_c1.moi][h] = t / 3;
	for( int i = 0; i < TH1_PROS; ++i )
	{
		if( i == s_c1.moi ) continue;
		const int r = s_c1.rang[i];
		int v = r == 0 ? p.g1 : r == 1 ? p.g2 : r == 2 ? p.g3 : p.bas + c1_rnd( p.g3 - p.bas );
		v -= c1_rnd( 18 );
		for( int j = 0; j < TH1_JUGES; ++j )
		{
			if( s_c1.fav[j] == i ) v += s_c1.bonus[j];
			if( s_c1.hai[j] == i ) v -= s_c1.malus[j];
		}
		s_c1.manche[i][h] = v < 0 ? 0 : v;
	}
	s_c1.faites = h + 1;
	s_c1.bails = 0;
	c1_classe();
}

// a Pro Skater 1 competition is on (its own scorer, not CCompetition)
static bool comp1( void ) { return s_jeu == 1 && comp(); }

static void drapeaux( bool on )
{
	Obj::CSkaterCareer *c = Mdl::Skate::Instance()->GetCareer();
	if( on && !s_drap_mis )
	{
		for( int i = 0; i < NB_NIV; ++i ) s_drap[i] = c->GetGlobalFlag( DRAPEAU3 + i );
		s_drap_mis = true;
	}
	if( !s_drap_mis ) return;
	const int o = on ? ouverts( car()) : 0;
	for( int i = 0; i < NB_NIV; ++i )
	{
		const bool v = on ? ( o & ( 1 << i )) != 0 : s_drap[i];
		if( v ) c->SetGlobalFlag( DRAPEAU3 + i ); else c->UnSetGlobalFlag( DRAPEAU3 + i );
	}
	if( !on ) s_drap_mis = false;
}

static int niveau( uint32 load_script )
{
	char t[48];
	for( int i = 0; i < NB_NIV; ++i )
	{
		if( !s_tab[i].dossier ) continue;
		// ReTHAWed's levels load as load_TH4_rt_*, THUG's own as load_<folder>
		snprintf( t, sizeof( t ), strncmp( s_tab[i].dossier, "rt_", 3 ) ? "load_%s" : "load_TH4_%s", s_tab[i].dossier );
		if( crc( t ) == load_script ) return i;
	}
	return -1;
}

// Notices go one at a time (Marcus 2026-12-02): queued, each shown for its
// frames, the next once it's gone. kind 0 = notice, 1 = the goals list.
struct Notice { std::string t; int images; int genre; };
static std::deque<Notice> s_file;
static int s_reste_msg = 0;		// frames left for the one on screen

static void message( const char *t, int delai = 0, int images = 150, int genre = 0 )
{
	(void)delai;
	Notice n = { t, images, genre };
	s_file.push_back( n );
}

static void notices( void )
{
	if( s_reste_msg > 0 ) { --s_reste_msg; return; }
	if( s_file.empty()) return;
	const Notice n = s_file.front();
	s_file.pop_front();
	Script::CStruct p;
	p.AddString( "text", n.t.c_str());
	p.AddInteger( "frames", n.images );
	Script::SpawnScript( n.genre ? "desktop_th3_goals" : "desktop_th3_msg", &p );
	s_reste_msg = n.images + 24;	// its time plus the fade
	VLOG( "PS3", "notice: %.40s (%d queued)", n.t.c_str(), (int)s_file.size());
}

static void nom_obj( char *o, int n, int i ) { snprintf( o, n, "desktop_th3_obj%d", i ); }

static void obj_cree( int i )
{
	if( s_place[i] || !s_existe[i] ) return;
	char nom[32];
	nom_obj( nom, sizeof( nom ), i );
	Script::CStruct p;
	p.AddChecksum( "name", crc( nom ));
	p.AddString( "model", s_modeles[i] );
	p.AddVector( "pos", s_pos[i][X], s_pos[i][Y], s_pos[i][Z] );
	Script::RunScript( "desktop_th3_obj", &p );
	s_place[i] = true;
}

static void obj_tue( int i )
{
	if( !s_place[i] ) return;
	char nom[32];
	nom_obj( nom, sizeof( nom ), i );
	Script::CStruct p;
	p.AddChecksum( "name", crc( nom ));
	Script::RunScript( "desktop_th3_obj_kill", &p );
	s_place[i] = false;
}

// Pro Skater 1's objects that have a model (the boxes...): up while the
// objects goal is still to get, one by one gone as the skater hits them
static void th1_objet( int i, bool on )
{
	char nom[32];
	snprintf( nom, sizeof( nom ), "desktop_th1_obj%d", i );
	Script::CStruct p;
	p.AddChecksum( "name", crc( nom ));
	if( on )
	{
		const Th1 &e = s_th1[s_niv];
		p.AddString( "model", e.modele[i] );
		p.AddVector( "pos", e.obj[i][0], e.obj[i][1], e.obj[i][2] );
		Script::RunScript( "desktop_th1_obj", &p );	// static: no hover/spin like the letters
	}
	else Script::RunScript( "desktop_th3_obj_kill", &p );
}

static bool gagne_deja( int g );

static void th1_objets( bool on )
{
	if( s_niv < 0 ) return;
	const Th1 &e = s_th1[s_niv];
	for( int i = 0; i < e.nobj; ++i )
		if( e.modele[i][0] ) th1_objet( i, on && !gagne_deja( G_S1 ));
}

static const char *texte_but( int niv, int g, char *o, int n )
{
	const Niveau3 &l = s_tab[niv];
	if( s_jeu == 1 )
	{
		// Pro Skater 1's own tape names (its exe: HI SCORE TAPE!, 5 %s TAPE!...)
		switch( g )
		{
		case G_HIGH: case G_PRO:
		{
			const int v = l.s[g];
			snprintf( o, n, "%s: %d,%03d", g == G_HIGH ? "HI SCORE TAPE" : "PRO SCORE TAPE", v / 1000, v % 1000 );
			return o;
		}
		case G_SKATE: return "S-K-A-T-E TAPE";
		case G_TAPE: return "HIDDEN TAPE";
		case G_S1:
		{
			if( !l.sc[0] ) return NULL;
			char u[40];
			snprintf( u, sizeof( u ), "%s", l.sc[0] );
			for( char *c = u; *c; ++c ) *c = (char)toupper( *c );
			snprintf( o, n, "5 %s TAPE", u );
			return o;
		}
		default: return NULL;	// no Sick score, trickspot or scripted goals
		}
	}
	switch( g )
	{
	case G_HIGH: case G_PRO: case G_SICK:
	{
		static const char *t[3] = { "HIGH SCORE", "PRO SCORE", "SICK SCORE" };
		const int v = l.s[g];
		snprintf( o, n, "%s: %d,%03d", t[g], v / 1000, v % 1000 );
		return o;
	}
	case G_SKATE: return "Collect S-K-A-T-E";
	case G_TAPE: return "Get the Secret Tape";
	case G_TS: return vert() ? l.ts_vert : l.ts_rue;
	default: return l.sc[g - G_S1];
	}
}

static void nouveaux( int avant )
{
	const int apres = ouverts( car());
	if( apres == avant ) return;
	int d = 120;
	for( int i = 0; i < NB_NIV; ++i )
		if(( apres & ~avant ) & ( 1 << i ))
		{
			char t[64];
			snprintf( t, sizeof( t ), "%s UNLOCKED!", s_tab[i].nom );
			message( t, d );
			d += 120;
			VLOG( "PS3", "%s unlocked", s_tab[i].nom );
		}
	drapeaux( true );
}

static void gagne( int g )
{
	if( s_niv < 0 || comp() || !s_course ) return;
	Car3 &c = car();
	if( c.buts[s_niv] & ( 1 << g )) return;
	const int avant = ouverts( c );
	c.buts[s_niv] |= 1 << g;
	ecrit();
	char t[160], b[96];
	const char *x = texte_but( s_niv, g, b, sizeof( b ));
	snprintf( t, sizeof( t ), "%s\\nGOAL COMPLETE!", x ? x : "" );
	message( t );
	VLOG( "PS3", "%s: goal %d won (%s), %d goals in all", s_tab[s_niv].nom, g, x ? x : "?", nb_buts( c ));
	nouveaux( avant );
}

static bool gagne_deja( int g ) { return s_niv >= 0 && ( car().buts[s_niv] & ( 1 << g )); }

// a ReTHAWed goal id of this level -> THPS3 goal (and the flags it needs)
static int but_de( uint32 id, int *req )
{
	if( s_niv < 0 || comp()) return -1;
	if( id == crc( "desktop_th3_ts_street" ) || id == crc( "desktop_th3_ts_vert" )) { if( req ) *req = 1; return G_TS; }
	char t[80];
	for( int k = 0; k < 3; ++k )
	{
		const Id3 &d = s_tab[s_niv].ids[k];
		snprintf( t, sizeof( t ), "z_%s_classic_goal_%s", s_tab[s_niv].zone, d.nom );
		if( crc( t ) == id ) { if( req ) *req = d.drapeaux; return d.but; }
	}
	return -1;
}

// Pro Skater 1: a run or comp heat starts where THPS1 started it (its .trg's
// Re_Start_Skate, thps1_career.txt "start"), not at ReTHAWed's restart.
// False when the level has no start line.
static bool th1_depart( void )
{
	if( s_jeu != 1 || s_niv < 0 ) return false;
	th1_data();
	if( !s_th1[s_niv].depart ) return false;
	Obj::CSkater *sk = Mdl::Skate::Instance()->GetLocalSkater();
	if( !sk ) return false;
	const float *d = s_th1[s_niv].dep;
	sk->VitaTeleport( Mth::Vector( d[0], d[1], d[2] ), d[3] );
	VLOG( "PS1", "%s: run starts at %.0f %.0f %.0f heading %.0f", s_tab[s_niv].nom, d[0], d[1], d[2], d[3] );
	return true;
}

static int nb_bits( int v ) { int n = 0; for( ; v; v &= v - 1 ) ++n; return n; }

static void debut_course( void )
{
	s_course = true;
	s_fini = false;
	s_meilleur = 0;
	memset( s_flags, 0, sizeof( s_flags ));
	memset( s_pris, 0, sizeof( s_pris ));
	memset( s_obj, 0, sizeof( s_obj ));
	// THPS3's run lengths: 2:00, a competition heat 1:00
	{
		Game::CGoalManager *gm = Game::GetGoalManager();
		Game::CGoal *g = gm ? gm->GetGoal( crc( "trickattack" ), false ) : NULL;
		int t = comp() ? TEMPS_COMP : 120;
		// the headless test rig runs far slower than real time: THUG_PS3_HEAT = a short heat
		if( comp() && getenv( "THUG_PS3_TEST" ) && getenv( "THUG_PS3_HEAT" )) t = atoi( getenv( "THUG_PS3_HEAT" ));
		if( g ) g->SetTimer( t );
	}
	if( comp())
	{
		VLOG( "PS3", "%s competition heat %d starts", s_tab[s_niv].nom, s_manche );
		if( getenv( "THUG_PS3_TEST" ) && s_manche == 1 ) Script::SpawnScript( "desktop_th3_selftest" );	// headless test runs only
		return;
	}
	// S-K-A-T-E at THPS3's line for this skater, the tape; only what's still to get
	const int l = ligne_skate();
	static const char *ls = "SKATE";
	if( s_jeu == 1 )
	{
		// Pro Skater 1: one set of letters a level, where its .trg had them
		th1_data();
		const Th1 &e = s_th1[s_niv];
		for( int i = 0; i < 6; ++i )
		{
			s_existe[i] = e.a[i];
			if( e.a[i] ) s_pos[i].Set( e.p[i][0], e.p[i][1], e.p[i][2] );
			else VLOG( "PS1", "%s: no position for pickup %d", s_tab[s_niv].nom, i );
		}
	}
	else
	for( int i = 0; i < 6; ++i )
	{
		char n[40];
		if( i < 5 ) snprintf( n, sizeof( n ), "TRG_Goal_Letter%c_%c", 'A' + l - 1, ls[i] );
		else snprintf( n, sizeof( n ), "TRG_Goal_Secret_Tape" );
		const int nd = SkateScript::FindNamedNode( crc( n ), false );
		s_existe[i] = nd >= 0;
		if( nd >= 0 ) SkateScript::GetPosition( nd, &s_pos[i] );
		if( !s_existe[i] && i == 5 )
		{
			s_pos[i].Set( s_cassettes[s_niv][0], s_cassettes[s_niv][1], s_cassettes[s_niv][2] );
			s_existe[i] = true;
		}
		if( !s_existe[i] ) VLOG( "PS3", "node %s not found", n );
	}
	for( int i = 0; i < 6; ++i )
		if( !gagne_deja( i < 5 ? G_SKATE : G_TAPE )) obj_cree( i );
	if( s_jeu == 1 ) th1_objets( true );
	th1_depart();	// Pro Skater 1: every run from THPS1's own start
	// the goals still to get, for a few seconds (THPS3 listed them in its pause menu)
	std::string liste;
	int reste = 0;
	for( int g = 0; g < NB_G; ++g )
	{
		if( gagne_deja( g )) continue;
		char b[96];
		const char *x = texte_but( s_niv, g, b, sizeof( b ));
		if( !x ) continue;
		if( !liste.empty()) liste += "\\n";
		liste += x;
		++reste;
	}
	if( reste && !s_intro_vu )
	{
		message( liste.c_str(), 0, 240, 1 );
	}
	VLOG( "PS3", "%s run starts (SKATE line %d)", s_tab[s_niv].nom, l );
	if( getenv( "THUG_PS3_TEST" )) Script::SpawnScript( "desktop_th3_selftest" );	// headless test runs only
	if( getenv( "THUG_PS3_TEST" )) desktop_rules_selftest();
}

// ---- THPS3's competitions (gameflow.qb StandardGameFlow) ----

static Mdl::CCompetition *cpt( void ) { return Mdl::Skate::Instance()->GetCompetition(); }

static Script::CStruct *comp_params( void )
{
	if( s_niv < 0 || !s_comps[s_niv].params ) return NULL;
	return Script::GetStructure( crc( s_comps[s_niv].params ), Script::NO_ASSERT );
}

static void comp_phase( int ph ) { s_cphase = ph; s_cimages = 0; }

// the lines of the competition screen up now (ligne)
static std::vector<uint32> s_lignes;

static void efface( void )
{
	for( size_t i = 0; i < s_lignes.size(); ++i )
	{
		Script::CStruct p;
		p.AddChecksum( "id", s_lignes[i] );
		Script::RunScript( "desktop_th3_comp_kill", &p );
	}
	s_lignes.clear();
}

static void comp_oublie( void )
{
	Script::KillSpawnedScriptsThatReferTo( crc( "desktop_th3_comp_wait" ));
	Script::KillSpawnedScriptsThatReferTo( crc( "desktop_th3_comp_judged" ));
	Script::KillSpawnedScriptsThatReferTo( crc( "desktop_th3_comp_place" ));
	efface();
	Script::RunScript( "desktop_th3_comp_msgs_off" );
	comp_phase( CP_AUCUN );
	s_manche = 0;
	s_cfin = false;
}

// Comp_Wait_RunStart: the skater at the start, "First Run", X starts the heat
static void comp_attente( void )
{
	comp_phase( CP_ATTENTE );
	static const char *t[3] = { "First Run", "Second Run", "Final Run" };
	Script::CStruct p;
	if( comp1())
	{
		// THPS1: "%s %s - HEAT %d" with the level table's name and city (0x80076858)
		static const char *ville[NB_NIV] = { NULL, NULL, NULL, "Chicago", NULL, NULL, "Portland", NULL, "New Mexico" };
		char b[64];
		snprintf( b, sizeof( b ), "%s %s - HEAT %d", s_tab[s_niv].nom, ville[s_niv] ? ville[s_niv] : "", s_manche );
		p.AddString( "text", b );
	}
	else p.AddString( "text", t[( s_manche - 1 ) % 3] );
	th1_depart();	// Pro Skater 1: each heat waits at THPS1's own start
	Script::SpawnScript( "desktop_th3_comp_wait", &p );
	VLOG( "PS3", "%s: heat %d, waiting for X", s_tab[s_niv].nom, s_manche );
}

// GameFlow_Startup: StartCompetition <Level>CompParams <Level>ScoreParams
static void comp_debut( void )
{
	if( comp1())
	{
		Obj::CSkaterProfile *pr = Mdl::Skate::Instance()->GetPlayerProfileManager()->GetCurrentProfile();
		if( !c1_debut( s_niv, pr ? pr->GetDisplayName() : NULL ))
		{
			VLOG( "PS1", "%s: no THPS1 competition numbers", s_tab[s_niv].nom );
			return;
		}
		s_manche = 1;
		s_cfin = false;
		VLOG( "PS1", "%s competition starts (A/B/C %d/%d/%d, judges %d/%d/%d/%d, %s in slot %d)", s_tab[s_niv].nom,
		      s_c1.p->a, s_c1.p->b, s_c1.p->c, s_c1.p->g0, s_c1.p->g1, s_c1.p->g2, s_c1.p->g3, s_c1.noms[s_c1.moi].c_str(), s_c1.moi );
		comp_attente();
		return;
	}
	const Comp3 &k = s_comps[s_niv];
	const Niveau3 &l = s_tab[s_niv];
	Mdl::CCompetition *c = cpt();
	Mem::Manager::sHandle().PushContext( Mem::Manager::sHandle().SkaterInfoHeap());
	c->DesktopClearParams();	// a THPS4 comp goal's names must not carry over
	c->DesktopTenths( true );
	c->StartCompetition( k.bronze, k.silver, k.gold, (float)l.s[0], (float)l.s[1], (float)l.s[2], k.bail );
	Mem::Manager::sHandle().PopContext();
	s_manche = 1;
	s_cfin = false;
	VLOG( "PS3", "%s competition starts (points %.1f/%.1f/%.1f at %d/%d/%d, bail %.2f)", l.nom,
	      k.bronze, k.silver, k.gold, l.s[0], l.s[1], l.s[2], k.bail );
	comp_attente();
}

// do_end_comp (End Competition): EndCompetition; the heat on (if any) isn't
// judged, then the standings and the placing (StandardGameFlow)
static void comp_manche_finie( void );

static bool comp_fin_demandee( Game::CGoal *g )
{
	s_auto = false;
	if( s_cphase == CP_AUCUN || s_cphase == CP_FINI || s_cfin ) return false;
	s_cfin = true;
	if( !comp1()) cpt()->EndCompetition();
	VLOG( "PS3", "End Competition (heat %d, phase %d)", s_manche, s_cphase );
	if( g && g->IsActive()) { g->SetTimer( 0 ); return true; }
	if( s_cphase == CP_ATTENTE )
	{
		Script::KillSpawnedScriptsThatReferTo( crc( "desktop_th3_comp_wait" ));
		efface();
		Script::RunScript( "desktop_th3_comp_msgs_off" );
		comp_manche_finie();
	}
	return true;
}

// tenths as THPS3 printed them ("%2.1f")
static void dixiemes( char *o, int n, int v ) { snprintf( o, n, "%d.%d", v / 10, v % 10 ); }

// A heat is over (time up and landed, or End Competition): the judges,
// then the standings (New_Judge_screen_gameflow, leader_screen_gameflow)
static void comp_manche_finie( void )
{
	if( s_cphase != CP_MANCHE && s_cphase != CP_ATTENTE ) return;
	{
		Game::CGoalManager *gm = Game::GetGoalManager();
		Game::CGoal *g = gm ? gm->GetGoal( crc( "trickattack" ), false ) : NULL;
		if( g ) g->UnsetQuickStartFlag();
	}
	Mdl::CCompetition *c = cpt();
	if( getenv( "THUG_PS3_TEST" ) && getenv( "THUG_PS3_SCORE" )) s_meilleur = atoi( getenv( "THUG_PS3_SCORE" ));	// rig: a heat's score
	if( comp1())
	{
		if( !s_cfin )
		{
			c1_manche( s_meilleur );
			const int me = s_c1.manche[s_c1.moi][s_c1.faites - 1];
			VLOG( "PS1", "%s heat %d: %d points -> judges %d %d %d %d %d (dropped %d, %d), score %d.%d, place %d", s_tab[s_niv].nom, s_manche, s_meilleur,
			      s_c1.juges[0], s_c1.juges[1], s_c1.juges[2], s_c1.juges[3], s_c1.juges[4], s_c1.haut + 1, s_c1.bas + 1, me / 10, me % 10, c1_place());
		}
		else VLOG( "PS1", "%s: competition ended in heat %d", s_tab[s_niv].nom, s_manche );
		comp_phase( CP_JUGES );
		Script::CStruct p;
		if( s_cfin ) p.AddChecksum( NONAME, crc( "leaders_only" ));
		char t[32];
		snprintf( t, sizeof( t ), "HEAT %d OVER!", s_manche );
		p.AddString( "title", t );
		Script::SpawnScript( "desktop_th3_comp_judged", &p );
		return;
	}
	if( !s_cfin )
	{
		Mem::Manager::sHandle().PushContext( Mem::Manager::sHandle().SkaterInfoHeap());
		c->EndRun( s_meilleur );
		Mem::Manager::sHandle().PopContext();
		VLOG( "PS3", "%s heat %d: %d points -> judges %.1f %.1f %.1f %.1f %.1f, score %d, place %d", s_tab[s_niv].nom, s_manche, s_meilleur,
		      c->GetJudgeScore( 0 ), c->GetJudgeScore( 1 ), c->GetJudgeScore( 2 ), c->GetJudgeScore( 3 ), c->GetJudgeScore( 4 ),
		      c->DesktopRunScore(), c->DesktopPlace());
	}
	else VLOG( "PS3", "%s: competition ended in heat %d", s_tab[s_niv].nom, s_manche );
	comp_phase( CP_JUGES );
	Script::CStruct p;
	if( s_cfin ) p.AddChecksum( NONAME, crc( "leaders_only" ));
	char t[32];
	snprintf( t, sizeof( t ), "Heat %d Over", s_manche );
	p.AddString( "title", t );
	Script::SpawnScript( "desktop_th3_comp_judged", &p );
}

// GameFlow_End: placing_screen
static void comp_placement( void )
{
	if( comp1())
	{
		// THPS1: "%s: 1st place" .. and "You win the Gold!" .., or "You lose!"
		c1_classe();
		const int pl = c1_place();
		comp_phase( CP_PLACE );
		Script::CStruct p;
		if( pl >= 1 && pl <= 3 )
		{
			static const char *pt[3] = { "%s: 1st place", "%s: 2nd place", "%s: 3rd place" };
			static const char *ct[3] = { "You win the Gold!", "You win the Silver!", "You win the Bronze!" };
			char b[64];
			snprintf( b, sizeof( b ), pt[pl - 1], s_c1.noms[s_c1.moi].c_str());
			p.AddString( "place_text", b );
			p.AddString( "congrats", ct[pl - 1] );
		}
		else
		{
			p.AddChecksum( NONAME, crc( "lose" ));
			p.AddString( "lose_text", "You lose!" );
		}
		Script::SpawnScript( "desktop_th3_comp_place", &p );
		VLOG( "PS1", "%s competition over: place %d", s_tab[s_niv].nom, pl );
		return;
	}
	Mdl::CCompetition *c = cpt();
	c->EndCompetition();		// the standings now total every heat
	c->DesktopPlacing();
	const int pl = c->DesktopPlace();
	comp_phase( CP_PLACE );
	Script::CStruct p;
	if( pl >= 1 && pl <= 3 )
	{
		static const char *pt[3] = { "1st Place", "2nd Place", "3rd Place" };
		static const char *ct[3] = { "Congratulations!\\nYou Won The GOLD Medal!", "Congratulations!\\nYou Won The SILVER Medal!",
		                             "Congratulations!\\nYou Won The BRONZE Medal!" };
		p.AddString( "place_text", pt[pl - 1] );
		p.AddString( "congrats", ct[pl - 1] );
		p.AddChecksum( "podium", crc( pl == 1 ? "Waypoint_Skater_1st" : pl == 2 ? "Waypoint_Skater_2nd" : "Waypoint_Skater_3rd" ));
	}
	else
	{
		p.AddChecksum( NONAME, crc( "lose" ));
		p.AddString( "lose_text", "You Did Not Place.\\nMaybe next time." );
	}
	Script::SpawnScript( "desktop_th3_comp_place", &p );
	VLOG( "PS3", "%s competition over: place %d", s_tab[s_niv].nom, pl );
}

// the placing seen: the medal goes on the career (CompEndSequence_1st..3rd
// SetGoal GOAL_GOLD.., EndRun_CheckForLevelsOpen), then the end-of-run menu
static void comp_medaille( void )
{
	const int pl = comp1() ? c1_place() : cpt()->DesktopPlace();
	const int m = ( pl >= 1 && pl <= 3 ) ? 4 - pl : 0;
	Car3 &c = car();
	if( m > c.medaille[s_niv] )
	{
		const int avant = ouverts( c );
		c.medaille[s_niv] = (uint8)m;
		ecrit();
		nouveaux( avant );
	}
	VLOG( "PS3", "%s competition: place %d, medal %d (best %d)", s_tab[s_niv].nom, pl, m, c.medaille[s_niv] );
	comp_phase( CP_FINI );
	s_fini = true;
}

// one line of a competition screen (desktop_th3_comp_line)
static void ligne( const char *id, const char *t, float x, float y, int just, bool jaune, bool gris, float sc = 0.9f )
{
	Script::CStruct p;
	p.AddChecksum( "id", crc( id ));
	p.AddString( "text", t );
	p.AddPair( "pos", x, y );
	p.AddChecksum( "just_x", crc( just < 0 ? "left" : just > 0 ? "right" : "center" ));
	p.AddFloat( "scale", sc );
	Script::CArray *a = new Script::CArray;
	a->SetSizeAndType( 4, ESYMBOLTYPE_INTEGER );
	const int col[3][4] = { { 128, 128, 128, 128 }, { 127, 102, 0, 128 }, { 80, 80, 80, 100 } };
	const int *k = col[jaune ? 1 : gris ? 2 : 0];
	for( int i = 0; i < 4; ++i ) a->SetInteger( i, k[i] );
	p.AddArray( "rgba", a );
	Script::CleanUpArray( a );
	delete a;
	Script::RunScript( "desktop_th3_comp_line", &p );
	s_lignes.push_back( crc( id ));
}

// judges.qb new_judge_screen_gameflow_task: five judges, the top three lit
static void ecran_juges1( const char *titre );
static void ecran_juges( const char *titre )
{
	if( comp1()) { ecran_juges1( titre ); return; }
	Mdl::CCompetition *c = cpt();
	char b[32], id[24];
	ligne( "desktop_th3_cj_t", titre, 320, 80, 0, false, false, 1.4f );
	ligne( "desktop_th3_cj_h1", "Judge", 300, 125, 1, false, true );
	ligne( "desktop_th3_cj_h2", "Score", 340, 125, -1, false, true );
	for( int j = 0; j < Mdl::vNUM_JUDGES; ++j )
	{
		const bool top = c->IsTopJudge( j );
		snprintf( id, sizeof( id ), "desktop_th3_cj_n%d", j );
		ligne( id, c->GetJudgeName( j ), 300, 160 + 25 * j, 1, false, !top );
		snprintf( id, sizeof( id ), "desktop_th3_cj_s%d", j );
		dixiemes( b, sizeof( b ), (int)( c->GetJudgeScore( j ) * 10.0f ));
		ligne( id, b, 340, 160 + 25 * j, -1, false, !top );
	}
	ligne( "desktop_th3_cj_st", "Score", 300, 300, 1, true, false, 1.0f );
	dixiemes( b, sizeof( b ), c->DesktopRunScore());
	ligne( "desktop_th3_cj_ss", b, 340, 300, -1, true, false, 1.0f );
}

// the standings (SetupJudgeText's leader board as THPS3 drew it): name,
// the three heats ("-" for one not skated yet; after the last one the
// heat that doesn't count is dimmed) and the total of the best two
static void ecran_classement1( void );
static void ecran_classement( void )
{
	if( comp1()) { ecran_classement1(); return; }
	Mdl::CCompetition *c = cpt();
	const int r = c->CompetitionEnded() ? 2 : c->DesktopRound();
	char b[32], id[28];
	ligne( "desktop_th3_cl_t", "Standings", 320, 70, 0, false, false, 1.4f );
	static const char *h[4] = { "Run 1", "Run 2", "Run 3", "Total" };
	for( int k = 0; k < 4; ++k )
	{
		snprintf( id, sizeof( id ), "desktop_th3_cl_h%d", k );
		ligne( id, h[k], 330 + 70 * k, 105, 1, false, true, 0.8f );
	}
	for( int i = 0; i < Mdl::vMAX_PLAYERS; ++i )
	{
		const Mdl::CLeaderBoardEntry &e = c->DesktopEntry( i );
		const bool moi = e.m_player_number == 0;
		const float y = 135 + 24 * i;
		snprintf( b, sizeof( b ), "%d. %.20s", i + 1, e.m_name.getString());
		snprintf( id, sizeof( id ), "desktop_th3_cl_n%d", i );
		ligne( id, b, 60, y, -1, moi, false, 0.8f );
		int petit = 0;
		for( int k = 1; k < 3; ++k ) if( e.m_score[k] < e.m_score[petit] ) petit = k;
		for( int k = 0; k < 3; ++k )
		{
			if( k <= r ) dixiemes( b, sizeof( b ), e.m_score[k] ); else snprintf( b, sizeof( b ), "-" );
			snprintf( id, sizeof( id ), "desktop_th3_cl_%d_%d", i, k );
			ligne( id, b, 330 + 70 * k, y, 1, moi, r == 2 && k == petit, 0.8f );
		}
		dixiemes( b, sizeof( b ), const_cast<Mdl::CLeaderBoardEntry &>( e ).GetTotalScore( r ));
		snprintf( id, sizeof( id ), "desktop_th3_cl_%d_t", i );
		ligne( id, b, 540, y, 1, moi, false, 0.8f );
	}
}

// THPS1's judges screen (0x800747b0): "HEAT %d OVER!", "JUDGES SCORES",
// "JUDGE %d     %d.%d" for the five, the two that don't count dimmed, then
// "HEAT %d SCORE - " and the heat's score
static void ecran_juges1( const char *titre )
{
	char b[48], id[24];
	ligne( "desktop_th3_cj_t", titre, 320, 80, 0, false, false, 1.4f );
	ligne( "desktop_th3_cj_h1", "JUDGES SCORES", 320, 125, 0, false, false );
	for( int j = 0; j < TH1_JUGES; ++j )
	{
		const bool hors = j == s_c1.haut || j == s_c1.bas;
		const int v = s_c1.juges[j];
		snprintf( b, sizeof( b ), "JUDGE %d     %d.%d", j + 1, v / 10, v % 10 );
		snprintf( id, sizeof( id ), "desktop_th3_cj_n%d", j );
		ligne( id, b, 320, 160 + 25 * j, 0, false, hors );
	}
	const int h = s_c1.faites > 0 ? s_c1.manche[s_c1.moi][s_c1.faites - 1] : 0;
	snprintf( b, sizeof( b ), "HEAT %d SCORE - %d.%d", s_c1.faites, h / 10, h % 10 );
	ligne( "desktop_th3_cj_st", b, 320, 300, 0, true, false, 1.0f );
}

// THPS1's standings (0x80074d10): "COMPETITION STANDINGS", the heats
// 1 2 3 and the total of the best two, all ten skaters, the player lit
static void ecran_classement1( void )
{
	char b[48], id[28];
	ligne( "desktop_th3_cl_t", "COMPETITION STANDINGS", 320, 60, 0, false, false, 1.2f );
	static const char *h[4] = { "1", "2", "3", "Total" };
	ligne( "desktop_th3_cl_hh", "Heat", 400, 88, 0, false, true, 0.8f );
	for( int k = 0; k < 4; ++k )
	{
		snprintf( id, sizeof( id ), "desktop_th3_cl_h%d", k );
		ligne( id, h[k], 330 + 70 * k, 108, 1, false, true, 0.8f );
	}
	for( int i = 0; i < TH1_PROS; ++i )
	{
		const int e = s_c1.ordre[i];
		const bool moi = e == s_c1.moi;
		const float y = 132 + 22 * i;
		snprintf( b, sizeof( b ), "%d. %.20s", i + 1, s_c1.noms[e].c_str());
		snprintf( id, sizeof( id ), "desktop_th3_cl_n%d", i );
		ligne( id, b, 60, y, -1, moi, false, 0.8f );
		for( int k = 0; k < TH1_MANCHES; ++k )
		{
			if( k < s_c1.faites ) dixiemes( b, sizeof( b ), s_c1.manche[e][k] ); else snprintf( b, sizeof( b ), "-" );
			snprintf( id, sizeof( id ), "desktop_th3_cl_%d_%d", i, k );
			ligne( id, b, 330 + 70 * k, y, 1, moi, false, 0.8f );
		}
		dixiemes( b, sizeof( b ), c1_total( e ));
		snprintf( id, sizeof( id ), "desktop_th3_cl_%d_t", i );
		ligne( id, b, 540, y, 1, moi, false, 0.8f );
	}
}

static void fin_course( void )
{
	if( !s_course ) return;
	s_course = false;
	s_fini = true;		// THPS3: a run ends in its end-of-run menu, never in free skating
	VLOG( "PS3", "run over (best score %d)", s_meilleur );
	for( int i = 0; i < 6; ++i ) obj_tue( i );
	if( comp()) comp_manche_finie();
}

// A run dropped for a fresh one (Retry, Restart Comp): no medal, its
// letters and tape taken away (debut_course puts back what is still to get).
static void abandon_course( void )
{
	if( s_course ) VLOG( "PS3", "run dropped for a new one (best score %d)", s_meilleur );
	s_course = false;
	s_fini = false;
	for( int i = 0; i < 6; ++i ) obj_tue( i );
}

// View Goals List: this level's goals, those already won marked, or a
// competition's medal scores and the medal won so far.
static std::string liste_buts( void )
{
	std::string t;
	char b[160];
	const Niveau3 &l = s_tab[s_niv];
	if( comp())
	{
		// THPS3's competition rules (CompIntroSequence2's list)
		if( s_jeu == 1 ) t = "3 Heats Of 1 Minute\\nBails Hurt Scores\\nTop 2 Heats Are Your Total\\nFinish Top 3 For A Medal";
		else t = "Each Run Is 1 Minute\\nSkaters Get 3 Runs\\nBails Hurt Scores\\nAverage Of Top 2 Runs Is Your Final Score\\nFinish Top 3 For A Medal";
		const int md = car().medaille[s_niv];
		snprintf( b, sizeof( b ), "\\n\\nMEDAL WON: %s", md ? s_medailles[md] : "NONE YET" );
		t += b;
		return t;
	}
	for( int g = 0; g < NB_G; ++g )
	{
		char x[96];
		const char *n = texte_but( s_niv, g, x, sizeof( x ));
		if( !n ) continue;
		snprintf( b, sizeof( b ), "%s%s%s", t.empty() ? "" : "\\n", n, gagne_deja( g ) ? "  - DONE" : "" );
		t += b;
	}
	return t;
}

static void quitte( void )
{
	if( s_niv >= 0 ) comp_oublie();
	fin_course();
	s_fini = false;
	if( s_choix ) VLOG( "PS3", "Pro Skater 3 career left" );
	s_choix = false;
	s_niv = -1;
	drapeaux( false );
}

} // namespace

// cfuncs.cpp GameModeEquals: ReTHAWed's level scripts ask for THAW's classic
// mode (is_classic) before running THPS3's career events (Foundry's valve
// booths flash red until their valve is un-jammed); that's this career.
extern "C" bool desktop_th3_classic( void )
{
	return s_choix && s_niv >= 0;
}

// desktop_rules.cpp: whose rules the career level in progress plays by (1 or 3)
extern "C" int desktop_th3_game( void )
{
	return s_jeu;
}

// GoalManager.cpp CGoalManager::Bail: THPS3's competitions take points
// off a heat for each bail (CCompetition::Bail, <Level>ScoreParams Bail)
void desktop_th3_bail( void )
{
	if( !s_choix || s_niv < 0 || !comp() || s_cphase != CP_MANCHE || !s_course ) return;
	if( comp1()) ++s_c1.bails;
	else cpt()->Bail();
	VLOG( "PS3", "bail in heat %d", s_manche );
}

// GoalManager.cpp: the GoalManager_ script functions on ReTHAWed's goal names.
// -1 = not ours (THUG's own goal manager answers), else false/true.
int desktop_th3_goal_hook( int kind, Script::CStruct *p, Script::CScript *s )
{
	if( !s_choix || s_niv < 0 ) return -1;
	uint32 id = 0;
	if( kind == 7 )	// GetGoal Goal = GOAL_xxx (THPS3's own scripts)
	{
		if( !p->GetChecksum( crc( "Goal" ), &id, Script::NO_ASSERT )) return -1;
		static const struct { const char *n; int g; } t[] = {
			{ "GOAL_TRICKSPOT", G_TS }, { "GOAL_SCRIPTED1", G_S1 }, { "GOAL_SCRIPTED2", G_S2 }, { "GOAL_SCRIPTED3", G_S3 },
			{ "GOAL_SKATE", G_SKATE }, { "GOAL_TAPE", G_TAPE } };
		for( size_t i = 0; i < sizeof( t ) / sizeof( t[0] ); ++i )
			if( crc( t[i].n ) == id ) return gagne_deja( t[i].g ) ? 1 : 0;
		return -1;
	}
	if( !p->GetChecksum( crc( "name" ), &id, Script::NO_ASSERT )) return -1;
	int req = 1;
	const int g = but_de( id, &req );
	if( g < 0 ) return -1;
	switch( kind )
	{
	case 0:	// GoalIsActive
		if( g == G_TS && ( id == crc( "desktop_th3_ts_vert" )) != vert()) return 0;
		return s_course && !gagne_deja( g ) ? 1 : 0;
	case 1:	// GoalExists
		return 1;
	case 2:	// SetGoalFlag name got_N 1
	{
		uint32 f = 0;
		int v = 1;
		p->GetChecksum( NONAME, &f, Script::NO_ASSERT );
		p->GetInteger( NONAME, &v, Script::NO_ASSERT );
		if( !s_course ) return 1;
		char n[16];
		for( int k = 1; k <= 16; ++k )
		{
			snprintf( n, sizeof( n ), "got_%d", k );
			if( crc( n ) != f ) continue;
			if( v ) s_flags[g] |= 1 << ( k - 1 ); else s_flags[g] &= ~( 1 << ( k - 1 ));
			VLOG( "PS3", "goal %d: flag %d (%d of %d)", g, k, nb_bits( s_flags[g] ), req );
			if( nb_bits( s_flags[g] ) >= req ) gagne( g );
			break;
		}
		return 1;
	}
	case 3:	// GoalFlagSet name flag
	{
		uint32 f = 0;
		p->GetChecksum( crc( "flag" ), &f, Script::NO_ASSERT );
		char n[16];
		for( int k = 1; k <= 16; ++k )
		{
			snprintf( n, sizeof( n ), "got_%d", k );
			if( crc( n ) == f ) return ( s_flags[g] & ( 1 << ( k - 1 ))) ? 1 : 0;
		}
		return 0;
	}
	case 4:	// HasWonGoal
		return gagne_deja( g ) ? 1 : 0;
	case 5:	// GetGoalParams: what THUG's goal_collect_got_object reads
		s->GetParams()->AddInteger( "num_flags_set", nb_bits( s_flags[g] ));
		s->GetParams()->AddInteger( "num_flags", req );
		s->GetParams()->AddString( "collect_type", "" );
		s->GetParams()->AddChecksum( "goal_name", id );
		return 1;
	case 6:	// AllFlagsSet
		return ( gagne_deja( g ) || nb_bits( s_flags[g] ) >= req ) ? 1 : 0;
	}
	return -1;
}

namespace Mdl
{
// Each frame, from DesktopGlueUpdate.
void DesktopTH3Update( Skate &mdl )
{
	if( !s_choix ) { s_file.clear(); return; }
	notices();
	const uint32 l = mdl.m_cur_level;
	const int n = niveau( l );
	if( n != s_niv )
	{
		if( s_niv >= 0 ) comp_oublie();
		fin_course();
		s_fini = false;
		if( n < 0 && l != crc( "load_skateshop" ) && l != 0 )
		{
			quitte();	// some other level: the career is over
			return;
		}
		if( n < 0 && s_niv >= 0 )
		{
			quitte();	// back to the main menu from a THPS3 level
			return;
		}
		s_niv = n;
		s_auto = n >= 0;
		s_images = 0;
		s_intro_vu = false;
		s_intro = false;
		if( n >= 0 ) VLOG( "PS3", "%s loaded (mode %08x, single session %d)", s_tab[n].nom,
		                   (unsigned)mdl.GetGameMode()->GetNameChecksum(), (int)mdl.GetGameMode()->IsTrue( "is_singlesession" ));
	}
	if( s_niv < 0 ) return;
	Game::CGoalManager *gm = Game::GetGoalManager();
	Game::CGoal *g = gm ? gm->GetGoal( crc( "trickattack" ), false ) : NULL;
	const bool actif = g && g->IsActive();
	// THUG's Single Session only starts its 2:00 run from the pause menu
	// (TrickAttack_MenuStartRun); THPS3 ran it from the start: here as soon
	// as the skater moves after the level loads (not during the intro camera)
	++s_images;
	// THPS3's level intro before the first run (Marcus 2027-01-01): a
	// camera over the level with its name and goals, X skips. THPS3's own
	// pre-run camera isn't in its PC data or ReTHAWed; the competitions'
	// rules cameras are (CompIntroSequence2), the other levels use
	// ReTHAWed's overview camera (the one its score goals open on)
	if( s_auto && !s_intro_vu && s_images == 20 && !actif && !getenv( "THUG_PS3_TEST" ))
	{
		s_intro_vu = true;
		s_intro = true;
		Script::CStruct p;
		p.AddString( "title", s_tab[s_niv].nom );
		p.AddString( "text", liste_buts().c_str());
		// THUG's own levels (Pro Skater 1's School, Downhill Jam) have no ReTHAWed camera
		if( !strncmp( s_tab[s_niv].dossier, "rt_", 3 ))
			p.AddChecksum( "cam", crc( s_tab[s_niv].dossier ) == crc( "rt_crushp" ) ? 0x4c76b88b : 0x76e68820 );
		Script::SpawnScript( comp() && s_jeu != 1 ? "desktop_th3_intro_comp" : "desktop_th3_intro", &p );	// THPS1 had no comp rules intro
		VLOG( "PS3", "%s intro", s_tab[s_niv].nom );
	}
	if( s_intro )
	{
		// never held longer than this, whatever the scripts do
		if( s_images > 20 + 60 * 40 )
		{
			VLOG( "PS3", "intro timed out" );
			Script::RunScript( "desktop_th3_intro_end" );
			s_intro = false;
		}
		return;
	}
	if( comp())
	{
		// THPS3's competitions go straight to the first heat's "First Run"
		if( s_auto && g && !actif && s_images > 90 && s_cphase == CP_AUCUN )
		{
			s_auto = false;
			comp_debut();
		}
		++s_cimages;
	}
	else if( s_auto && g && !actif && s_images > 90 )
	{
		Obj::CSkater *sk = mdl.GetLocalSkater();
		if( sk && ( sk->GetVel().Length() > 30.0f || getenv( "THUG_PS3_TEST" )))
		{
			s_auto = false;
			gm->ActivateGoal( crc( "trickattack" ), true );
			VLOG( "PS3", "run started" );
			return;
		}
	}
	else if( actif ) s_auto = false;
	if( getenv( "THUG_PS3_TEST" ))
	{
		static Tmr::Time dt = 0;
		if( Tmr::GetTime() - dt > 1000 ) { dt = Tmr::GetTime(); Obj::CSkater *k = mdl.GetLocalSkater(); Mth::Vector q = k ? k->GetPos() : Mth::Vector( 0, 0, 0 );
		  VLOG( "PS3", "test: trickattack %p active %d time %d, skater at %.0f %.0f %.0f, S at %.0f %.0f %.0f placed %d", (void*)g, (int)actif, g ? g->GetTimeLeft() : -1, q[X], q[Y], q[Z], s_pos[0][X], s_pos[0][Y], s_pos[0][Z], (int)s_place[0] );
		  static const char *peds[] = { "TRG_Ped_Soaker", "TRG_Ped_Welder01", "TRG_Ped_PressOp_A", "TRG_Ped_Valve_A", "TRG_Ped_Soaker_Dive" };
		  for( const char *n : peds )
		  {
			Obj::CCompositeObject *o = (Obj::CCompositeObject *)Obj::CCompositeObjectManager::Instance()->GetObjectByID( crc( n ));
			Obj::CAnimationComponent *a = o ? GetAnimationComponentFromObject( o ) : NULL;
			if( o ) VLOG( "PS3", "test: %s at %.0f %.0f %.0f anim %s", n, o->GetPos()[X], o->GetPos()[Y], o->GetPos()[Z],
			              a ? Script::FindChecksumName( a->GetCurrentSequence()) : "-" );
		  } }
		{	// Foundry booth operator: how many live objects per name (2 = the crash)
			static Tmr::Time ct = 0;
			if( Tmr::GetTime() - ct > 1000 )
			{
				ct = Tmr::GetTime();
				struct N { uint32 id; int n, dead; } ns[] = { { crc( "TRG_Ped_BucketOp_Norm" ), 0, 0 }, { crc( "TRG_Ped_BucketOp_Rant" ), 0, 0 } };
				Mdl::Skate::Instance()->GetObjectManager()->ProcessAllObjects( []( Obj::CObject *o, void *d )
				{
					N *a = (N *)d;
					for( int i = 0; i < 2; ++i ) if( o->GetID() == a[i].id ) { a[i].n++; if( o->IsDead()) a[i].dead++; }
				}, ns );
				VLOG( "PS3", "test: BucketOp_Norm %d (%d dead), BucketOp_Rant %d (%d dead)", ns[0].n, ns[0].dead, ns[1].n, ns[1].dead );
			}
		}
		// THUG_PS3_WATCH="a,b": log each named object's state every second;
		// THUG_PS3_SCRIPTS="a,b": spawn those scripts, one every 3 s once the run is on;
		// THUG_PS3_GOTO="x y z;x y z;score N": teleport there (or set the total score), one every 4 s once the run is on (instead of the walk)
		static Tmr::Time xt = 0, st = 0, gt = 0; static int si = 0, gi = 0;
		if( const char *w = getenv( "THUG_PS3_WATCH" )) if( Tmr::GetTime() - xt > 1000 )
		{
			xt = Tmr::GetTime();
			std::string l = w, r;
			for( size_t a = 0; a <= l.size(); )
			{
				size_t b = l.find( ',', a ); if( b == std::string::npos ) b = l.size();
				const std::string n = l.substr( a, b - a ); a = b + 1;
				if( n.empty()) continue;
				Obj::CObject *o = Obj::CCompositeObjectManager::Instance()->GetObjectByID( crc( n.c_str()));
				char t[128];
				if( o && !o->IsDead())
				{
					const Mth::Vector q = static_cast< Obj::CCompositeObject* >( o )->GetPos();
					snprintf( t, sizeof( t ), " %s=alive@%.0f,%.0f,%.0f", n.c_str(), q[X], q[Y], q[Z] );
				}
				else
					snprintf( t, sizeof( t ), " %s=%s", n.c_str(), !o ? "none" : "dead" );
				r += t;
			}
			VLOG( "PS3", "test: watch%s", r.c_str());
		}
		if( const char *sl = getenv( "THUG_PS3_SCRIPTS" )) if( actif && Tmr::GetTime() - st > 3000 )
		{
			st = Tmr::GetTime();
			std::string l = sl; int k = 0;
			for( size_t a = 0; a <= l.size(); ++k )
			{
				size_t b = l.find( ',', a ); if( b == std::string::npos ) b = l.size();
				const std::string n = l.substr( a, b - a ); a = b + 1;
				if( k != si ) continue;
				VLOG( "PS3", "test: spawn %s", n.c_str());
				Script::SpawnScript( crc( n.c_str()));
			}
			++si;
		}
		if( const char *gl = getenv( "THUG_PS3_GOTO" ))
		{
			if( actif && Tmr::GetTime() - gt > 4000 && mdl.GetLocalSkater())
			{
				gt = Tmr::GetTime();
				std::string l = gl; int k = 0;
				for( size_t a = 0; a <= l.size(); ++k )
				{
					size_t b = l.find( ';', a ); if( b == std::string::npos ) b = l.size();
					const std::string n = l.substr( a, b - a ); a = b + 1;
					float x, y, z;
					int v;
					// "score N": set the skater's total score (score goals)
					if( k == gi && sscanf( n.c_str(), "score %d", &v ) == 1 && mdl.GetLocalSkater()->GetScoreObject())
					{
						VLOG( "PS3", "test: score %d", v );
						mdl.GetLocalSkater()->GetScoreObject()->SetTotalScore( v );
						continue;
					}
					if( k != gi || sscanf( n.c_str(), "%f %f %f", &x, &y, &z ) != 3 ) continue;
					VLOG( "PS3", "test: goto %.0f %.0f %.0f", x, y, z );
					mdl.GetLocalSkater()->VitaTeleport( Mth::Vector( x, y, z ), 0.0f );
				}
				++gi;
			}
		}
		else {
		// THUG_PS3_WALK: visit each object that watches the skater's distance (peds), one every 2 s
		static Tmr::Time wt = 0; static int wi = 0;
		if( getenv( "THUG_PS3_WALK" ) && Tmr::GetTime() - wt > 2000 && mdl.GetLocalSkater())
		{
			wt = Tmr::GetTime();
			Obj::CBaseComponent *c = Obj::CCompositeObjectManager::Instance()->GetFirstComponentByType( CRCD( 0x27457739, "SkaterProximity" ));
			int n = 0;
			while( c && n < wi ) { c = c->GetNextSameType(); ++n; }
			if( !c ) { wi = 0; VLOG( "PS3", "walk: wrapped" ); }
			else
			{
				++wi;
				Obj::CCompositeObject *o = c->GetObject();
				Mth::Vector q = o->GetPos(); q[X] += 40.0f;
				VLOG( "PS3", "walk %d: %s at %.0f %.0f %.0f", wi, Script::FindChecksumName( o->GetID()), q[X], q[Y], q[Z] );
				mdl.GetLocalSkater()->VitaTeleport( q, 0.0f );
			}
		}
		}
	}
	if( actif && !s_course ) debut_course();
	else if( !actif && s_course ) fin_course();
	if( !s_course || g->IsPaused()) return;
	Obj::CSkater *sk = mdl.GetLocalSkater();
	if( !sk ) return;
	Mdl::Score *sc = sk->GetScoreObject();
	const int pts = sc ? sc->GetTotalScore() : 0;
	if( pts > s_meilleur ) s_meilleur = pts;
	if( comp()) return;
	for( int i = 0; i < 3; ++i ) if( s_tab[s_niv].s[i] > 0 && pts >= s_tab[s_niv].s[i] ) gagne( G_HIGH + i );
	const Mth::Vector &p = sk->GetPos();
	for( int i = 0; i < 6; ++i )
	{
		if( !s_place[i] ) continue;
		Mth::Vector d = p - s_pos[i];
		if( d.Length() > 72.0f ) continue;
		obj_tue( i );
		s_pris[i] = true;
		VLOG( "PS3", "picked up %s", i < 5 ? "a SKATE letter" : "the secret tape" );
		Script::CStruct q;
		Script::SpawnScript( "desktop_th3_pickup", &q );
		if( i == 5 ) gagne( G_TAPE );
		else
		{
			int k = 0;
			for( int j = 0; j < 5; ++j ) if( s_pris[j] ) ++k;
			if( k == 5 ) gagne( G_SKATE );
			else
			{
				static const char *ls = "SKATE";
				char t[48];
				snprintf( t, sizeof( t ), "%c  (%d of 5)", ls[i], k );
				message( t, 0, 60 );
			}
		}
	}
	// Pro Skater 1's 5 objects (boxes, lunch tables...): each counts once a run
	// when the skater goes through it
	if( s_jeu == 1 && !gagne_deja( G_S1 ))
	{
		const Th1 &e = s_th1[s_niv];
		for( int i = 0; i < e.nobj; ++i )
		{
			if( s_obj[i] ) continue;
			Mth::Vector d = p - Mth::Vector( e.obj[i][0], e.obj[i][1], e.obj[i][2] );
			if( d.Length() > e.rayon[i] ) continue;
			s_obj[i] = true;
			if( e.modele[i][0] ) th1_objet( i, false );
			int k = 0;
			for( int j = 0; j < e.nobj; ++j ) if( s_obj[j] ) ++k;
			VLOG( "PS1", "%s: object %d (%d of %d)", s_tab[s_niv].nom, i, k, e.nobj );
			if( k >= 5 || k == e.nobj ) gagne( G_S1 );
			else
			{
				// its exe: "%d OF 5 VALVES"
				char t[64], u[40];
				snprintf( u, sizeof( u ), "%s", s_tab[s_niv].sc[0] ? s_tab[s_niv].sc[0] : "" );
				for( char *c = u; *c; ++c ) *c = (char)toupper( *c );
				snprintf( t, sizeof( t ), "%d OF 5 %s", k, u );
				message( t, 0, 60 );
			}
		}
	}
}
} // namespace Mdl

namespace CFuncs
{

// @script | DesktopTH3Career | desktop: pick = the Pro Skater 3 career is
// chosen (skater select next); unpick; picking = true while it is
static bool th3_career( Script::CStruct *pParams, Script::CScript *pScript )
{
	if( pParams->ContainsFlag( crc( "pick" )))
	{
		int jeu = 3;
		pParams->GetInteger( crc( "game" ), &jeu, Script::NO_ASSERT );
		if( s_choix && jeu != s_jeu ) quitte();
		s_jeu = jeu == 1 ? 1 : 3;
		s_choix = true;
		s_niv = -1;
		s_lu = false;
		drapeaux( true );
		VLOG( "PS3", "Pro Skater %d career picked", s_jeu );
	}
	else if( pParams->ContainsFlag( crc( "unpick" ))) quitte();
	else if( pParams->ContainsFlag( crc( "picking" ))) return s_choix;
	else if( pParams->ContainsFlag( crc( "refresh" ))) { if( s_choix ) drapeaux( true ); }
	return true;
}
bool ScriptDesktopTH3Career( Script::CStruct *pParams, Script::CScript *pScript ) { return th3_career( pParams, pScript ); }

// @script | DesktopTH3Run | desktop: the Pro Skater 3 career's runs, as
// THPS3 ran them (desktop_th3_* pause menu scripts, custom_music.cpp).
// over: true once a run has ended (its end-of-run menu is up, no skating
// until the next run). comp: true in a competition level. end: End Run /
// End Competition: the clock goes to 0:00, so the run ends once the skater
// lands, as at time-up (true); with no run on, the run is just over (false).
// retry: a fresh run from the level's start (the one on is dropped).
// unload: a level is about to load. clock_pause / clock_resume: THPS3's
// PauseClock / UnPauseClock. goals: adds title and text, the View Goals List text.
bool ScriptDesktopTH3Run( Script::CStruct *pParams, Script::CScript *pScript )
{
	if( !s_choix || s_niv < 0 ) return false;
	const uint32 ta = crc( "trickattack" );
	Game::CGoalManager *gm = Game::GetGoalManager();
	Game::CGoal *g = gm ? gm->GetGoal( ta, false ) : NULL;
	// a run that has just ended (the goal went off this frame, or while
	// paused): closed as DesktopTH3Update would, medal and all
	if( s_course && !( g && g->IsActive())) fin_course();
	if( pParams->ContainsFlag( crc( "over" ))) return s_fini;
	if( pParams->ContainsFlag( crc( "unload" )))
	{
		// a level load (cleanup_before_loading_level): Change Level from the
		// end-of-run menu may load this same level again, which the level
		// check in DesktopTH3Update doesn't see: start afresh
		abandon_course();
		comp_oublie();
		s_auto = true;
		s_images = 0;
		return true;
	}
	if( pParams->ContainsFlag( crc( "comp" ))) return comp();
	// THPS3's PauseClock / UnPauseClock (Canada's snow-dump camera, the log
	// loader): the run's clock stops while a goal's camera plays
	if( pParams->ContainsFlag( crc( "clock_pause" )) || pParams->ContainsFlag( crc( "clock_resume" )))
	{
		if( !g || !g->IsActive()) return false;
		if( pParams->ContainsFlag( crc( "clock_pause" ))) g->PauseGoal(); else g->UnPauseGoal();
		VLOG( "PS3", "clock %s", g->IsPaused() ? "paused" : "running" );
		return true;
	}
	if( pParams->ContainsFlag( crc( "intro_on" ))) return s_intro;
	if( pParams->ContainsFlag( crc( "intro_done" )))
	{
		s_intro = false;
		s_images = 30;	// the run starts once the skater moves
		VLOG( "PS3", "intro over" );
		return true;
	}
	if( pParams->ContainsFlag( crc( "end" )) && comp()) return comp_fin_demandee( g );
	if( pParams->ContainsFlag( crc( "end" )))
	{
		s_auto = false;
		if( g && g->IsActive())
		{
			g->SetTimer( 0 );
			VLOG( "PS3", "End Run: the run ends when the skater lands" );
			return true;
		}
		fin_course();
		s_fini = true;
		VLOG( "PS3", "End Run with no run on: end-of-run menu" );
		return false;
	}
	if( pParams->ContainsFlag( crc( "retry" )) && comp())
	{
		// Retry / Restart Comp: the whole competition again, from "First Run"
		// (do_backend_retry restarts THPS3's game flow)
		abandon_course();
		comp_oublie();
		s_auto = false;
		if( g )
		{
			g->SetQuickStartFlag();
			if( g->IsActive()) gm->DeactivateGoal( ta );
			g->UnsetQuickStartFlag();
		}
		comp_debut();
		VLOG( "PS3", "competition restarted" );
		return true;
	}
	if( pParams->ContainsFlag( crc( "retry" )))
	{
		abandon_course();
		s_auto = false;
		if( !g ) return false;
		// as GoalManager_RestartLastGoal does
		Script::KillSpawnedScriptsThatReferTo( crc( "SK3_KillSkater" ));
		Script::KillSpawnedScriptsThatReferTo( crc( "SK3_Killskater_Finish" ));
		g->SetQuickStartFlag();
		// quick_start: the deactivate script puts the skater back at the
		// start instead of showing the high scores
		if( g->IsActive()) gm->DeactivateGoal( ta );
		else Mdl::Skate::Instance()->ResetSkaters();
		const bool ok = gm->ActivateGoal( ta, true );
		g->UnsetQuickStartFlag();
		if( ok ) debut_course();
		VLOG( "PS3", "new run (%s)", ok ? "started" : "could not start" );
		return ok;
	}
	if( pParams->ContainsFlag( crc( "goals" )))
	{
		pScript->GetParams()->AddString( "title", comp() ? "COMPETITION" : "GOALS" );
		pScript->GetParams()->AddString( "text", liste_buts().c_str());
		return true;
	}
	return false;
}

// @script | DesktopTH3Comp | desktop: THPS3's competitions (desktop_th3_comp_*
// scripts, custom_music.cpp). params: the level's <Level>CompParams as the
// script's own (camera structs as their names). run = <script>: runs one of
// the level's comp scripts if the level has it. go: the heat starts (X on
// its "First Run" screen). judged_done / place_done: the judges and standings
// / the placing seen. screen = judges (title) / leaders / off. skater = <node>:
// the skater there, false if the level has no such node. auto: true in the
// headless test rig (no X to press)
bool ScriptDesktopTH3Comp( Script::CStruct *pParams, Script::CScript *pScript )
{
	if( pParams->ContainsFlag( crc( "auto" )))
	{
		// the rig presses X for you every 10th ask (a press loop asks once a frame)
		static int n = 0;
		if( !getenv( "THUG_PS3_TEST" ) || ++n % 10 ) return false;
		VLOG( "PS3", "test: X pressed" );
		return true;
	}
	if( !s_choix || s_niv < 0 || !comp()) return false;
	uint32 v = 0;
	if( pParams->ContainsFlag( crc( "params" )))
	{
		if( comp1()) return false;	// THPS1's levels have no CompParams (no comp cameras / waypoints)
		Script::CStruct *cp = comp_params();
		if( !cp ) { VLOG( "PS3", "%s has no %s", s_tab[s_niv].nom, s_comps[s_niv].params ); return false; }
		Script::CStruct *o = pScript->GetParams();
		o->AppendStructure( cp );
		// ReTHAWed's CompParams give the cameras as { name = cam }
		for( Script::CComponent *k = cp->GetNextComponent( NULL ); k; k = cp->GetNextComponent( k ))
		{
			if( k->mType == ESYMBOLTYPE_STRUCTURE && k->mpStructure )
			{
				uint32 n = 0;
				if( k->mpStructure->GetChecksum( crc( "name" ), &n, Script::NO_ASSERT )) o->AddChecksum( k->mNameChecksum, n );
			}
			else if( k->mType == ESYMBOLTYPE_STRING && k->mpString )
				o->AddChecksum( k->mNameChecksum, crc( k->mpString ));
		}
		return true;
	}
	if( pParams->GetChecksum( crc( "run" ), &v, Script::NO_ASSERT ))
	{
		if( v && v != crc( "NullScript" ) && Script::ScriptExists( v ))
		{
			VLOG( "PS3", "comp script %s", Script::FindChecksumName( v ));
			Script::RunScript( v );
		}
		return true;
	}
	// Pro Skater 1 heats: THPS1's own start (its comps have no CompWaypointStart)
	if( s_jeu == 1 && pParams->ContainsComponentNamed( crc( "skater" )) && th1_depart()) return true;
	if( pParams->GetChecksum( crc( "skater" ), &v, Script::NO_ASSERT ))
	{
		const int nd = SkateScript::FindNamedNode( v, false );
		if( nd < 0 ) return false;
		Mdl::Skate::Instance()->ResetSkaters( nd );
		return true;
	}
	if( pParams->GetChecksum( crc( "screen" ), &v, Script::NO_ASSERT ))
	{
		efface();
		const char *t = "";
		pParams->GetString( crc( "title" ), &t, Script::NO_ASSERT );
		if( v == crc( "judges" )) ecran_juges( t );
		else if( v == crc( "leaders" )) ecran_classement();
		return true;
	}
	if( pParams->ContainsFlag( crc( "go" )))
	{
		if( s_cphase != CP_ATTENTE ) return false;
		Game::CGoalManager *gm = Game::GetGoalManager();
		Game::CGoal *g = gm ? gm->GetGoal( crc( "trickattack" ), false ) : NULL;
		if( !g ) return false;
		comp_phase( CP_MANCHE );
		// THPS1 holds the skater at the start until the heat begins: he may
		// have rolled away while the heat's text waited for X
		th1_depart();
		if( comp1()) s_c1.bails = 0;
		else cpt()->StartRun();
		// quick_start: the heat's end puts the skater back at the start
		// instead of THUG's high scores (THPS3 judges it instead)
		g->SetQuickStartFlag();
		if( !g->IsActive()) gm->ActivateGoal( crc( "trickattack" ), true );
		VLOG( "PS3", "%s heat %d go", s_tab[s_niv].nom, s_manche );
		// rig: THUG_PS3_ENDCOMP = the heat in which End Competition is picked
		if( getenv( "THUG_PS3_TEST" ) && getenv( "THUG_PS3_ENDCOMP" ) && atoi( getenv( "THUG_PS3_ENDCOMP" )) == s_manche ) comp_fin_demandee( g );
		return true;
	}
	if( pParams->ContainsFlag( crc( "judged_done" )))
	{
		if( s_cphase != CP_JUGES ) return false;
		if( s_cfin || s_manche >= 3 ) comp_placement();
		else { ++s_manche; comp_attente(); }
		return true;
	}
	if( pParams->ContainsFlag( crc( "place_done" )))
	{
		if( s_cphase != CP_PLACE ) return false;
		comp_medaille();
		return true;
	}
	return false;
}

// @script | DesktopTH3Level | desktop: true when level (a load script) is a
// Pro Skater 3 career level; adds th3_flag (set while it is open) and
// th3_text, its name with this skater's goals or medal
bool ScriptDesktopTH3Level( Script::CStruct *pParams, Script::CScript *pScript )
{
	uint32 l = 0;
	pParams->GetChecksum( crc( "level" ), &l, Script::NO_ASSERT );
	const int i = niveau( l );
	if( i < 0 ) return false;
	if( s_choix ) drapeaux( true );	// this skater's open levels
	pScript->GetParams()->AddInteger( "th3_flag", DRAPEAU3 + i );
	const Car3 &c = car();
	char t[96];
	if( s_tab[i].comp )
		snprintf( t, sizeof( t ), c.medaille[i] ? "%s (%s)" : "%s", s_tab[i].nom, s_medailles[c.medaille[i]] );
	else
	{
		int n = 0;
		for( int g = 0; g < NB_G; ++g ) if( c.buts[i] & ( 1 << g )) ++n;
		snprintf( t, sizeof( t ), "%s (%d/%d)", s_tab[i].nom, n, s_jeu == 1 ? 5 : 9 );
	}
	pScript->GetParams()->AddString( "th3_text", t );
	return true;
}

// @script | LaunchPanelMessage | desktop: THPS3's own panel lines in the Pro
// Skater 3 career ("3 of 5 Valves Un-Jammed"), as its notices; lines built
// from %s parameters (THPS3's score panel) and every other mode: nothing
bool ScriptDesktopTH3Panel( Script::CStruct *pParams, Script::CScript *pScript )
{
	const char *t = NULL;
	if( !s_choix || s_niv < 0 || !pParams->GetString( NONAME, &t, Script::NO_ASSERT ) || !t || !t[0] || strchr( t, '%' ))
		return true;
	message( t );
	return true;
}

// @script | DesktopTH3Got | desktop: THPS3's Got_TrickSpot / Got_ScriptedN
// (goal = 5 trickspot, 6-8 scripted 1-3)
bool ScriptDesktopTH3Got( Script::CStruct *pParams, Script::CScript *pScript )
{
	int g = -1;
	pParams->GetInteger( crc( "goal" ), &g, Script::NO_ASSERT );
	if( s_choix && g >= G_TS && g <= G_S3 ) gagne( g );
	return true;
}

// @script | #ae79efc9 | desktop: ReTHAWed's trickspot scripts ask THAW's
// goal_utilities for the level's street and vert trickspot goal ids
bool ScriptDesktopTH3TrickspotIds( Script::CStruct *pParams, Script::CScript *pScript )
{
	pScript->GetParams()->AddChecksum( (uint32)0xc65dcf1a, crc( "desktop_th3_ts_street" ));
	pScript->GetParams()->AddChecksum( (uint32)0x2c248804, crc( "desktop_th3_ts_vert" ));
	return true;
}

// @script | #20da0c81 | desktop: ... and which style a trickspot goal is for
bool ScriptDesktopTH3TrickspotStyle( Script::CStruct *pParams, Script::CScript *pScript )
{
	uint32 id = 0;
	pParams->GetChecksum( crc( "name" ), &id, Script::NO_ASSERT );
	if( id == crc( "desktop_th3_ts_street" )) pScript->GetParams()->AddChecksum( (uint32)0x36aa90ed, crc( "street" ));
	else if( id == crc( "desktop_th3_ts_vert" )) pScript->GetParams()->AddChecksum( (uint32)0x36aa90ed, crc( "vert" ));
	else return false;
	return true;
}

// THPS3's own ped scripts (th3_import.py) ask IsCareerMode and GetGoal
// (Foundry's photographers stand by their trickspot only in career mode, and
// leave once it is won); the converter points those calls here.
// @script | DesktopTH3InCareer | desktop: true while a Pro Skater 3 career level is on
bool ScriptDesktopTH3InCareer( Script::CStruct *pParams, Script::CScript *pScript )
{
	return s_choix && s_niv >= 0;
}

// THPS3's level flags (SetFlag flag = n, 0-31 per level: Tokyo's
// TOK_SECRET_AREA_OPEN, Canada's LEVEL_FLAG_PED_n_IMPRESSED): THPS3 keeps them
// in the career, per level. THUG's SetFlag is its own story's, so the
// converter points THPS3's scripts here. In a Pro Skater 3 career they are kept
// per skater in thug_ps3_flags.dat; anywhere else only until the level changes.
static std::map<uint32, std::vector<uint32> > s_dr3;
static bool s_dr3_lu = false;
static uint32 s_dr3_libre = 0, s_dr3_libre_niv = 0;
static const char *s_dr3_fichier = "thug_ps3_flags.dat";

static uint32 *drapeaux3( void )
{
	if( !s_choix || s_niv < 0 )
	{
		const uint32 l = Mdl::Skate::Instance()->m_cur_level;
		if( l != s_dr3_libre_niv ) { s_dr3_libre_niv = l; s_dr3_libre = 0; }
		return &s_dr3_libre;
	}
	if( !s_dr3_lu )
	{
		s_dr3_lu = true;
		unsigned n = 0;
		char *t = (char *)extras_file_read( s_dr3_fichier, &n );
		if( t )
		{
			std::string tout( t, n );
			free( t );
			size_t d = 0;
			while( d < tout.size())
			{
				size_t f = tout.find( '\n', d );
				if( f == std::string::npos ) f = tout.size();
				const std::string ligne = tout.substr( d, f - d );
				d = f + 1;
				unsigned k = 0, v[NB_NIV];
				if( sscanf( ligne.c_str(), "%x %x %x %x %x %x %x %x %x %x", &k,
				            &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6], &v[7], &v[8] ) == 1 + NB_NIV )
					s_dr3[k].assign( v, v + NB_NIV );
			}
		}
	}
	std::vector<uint32> &v = s_dr3[cle()];
	if( v.size() != NB_NIV ) v.assign( NB_NIV, 0u );
	return &v[s_niv];
}

static void drapeaux3_ecrit( void )
{
	if( !s_choix || s_niv < 0 ) return;
	std::string t;
	for( std::map<uint32, std::vector<uint32> >::const_iterator i = s_dr3.begin(); i != s_dr3.end(); ++i )
	{
		if( i->second.size() != NB_NIV ) continue;
		char l[160];
		const uint32 *v = &i->second[0];
		snprintf( l, sizeof( l ), "%08x %x %x %x %x %x %x %x %x %x\n", (unsigned)i->first,
		          v[0], v[1], v[2], v[3], v[4], v[5], v[6], v[7], v[8] );
		t += l;
	}
	extras_file_write( s_dr3_fichier, t.data(), (unsigned)t.size());
}

static int drapeau3_num( Script::CStruct *pParams )
{
	int f = -1;
	pParams->GetInteger( crc( "flag" ), &f, Script::NO_ASSERT );
	return ( f >= 0 && f < 32 ) ? f : -1;
}

// @script | DesktopTH3SetFlag | desktop: THPS3's SetFlag flag = n (a THPS3 level flag)
bool ScriptDesktopTH3SetFlag( Script::CStruct *pParams, Script::CScript *pScript )
{
	const int f = drapeau3_num( pParams );
	if( f < 0 ) return true;
	uint32 *d = drapeaux3();
	if( !( *d & ( 1u << f )))
	{
		*d |= 1u << f;
		VLOG( "PS3", "THPS3 level flag %d set", f );
		drapeaux3_ecrit();
	}
	return true;
}

// @script | DesktopTH3UnSetFlag | desktop: THPS3's UnSetFlag flag = n
bool ScriptDesktopTH3UnSetFlag( Script::CStruct *pParams, Script::CScript *pScript )
{
	const int f = drapeau3_num( pParams );
	if( f < 0 ) return true;
	uint32 *d = drapeaux3();
	if( *d & ( 1u << f ))
	{
		*d &= ~( 1u << f );
		drapeaux3_ecrit();
	}
	return true;
}

// @script | DesktopTH3GetFlag | desktop: THPS3's GetFlag flag = n: true when set
bool ScriptDesktopTH3GetFlag( Script::CStruct *pParams, Script::CScript *pScript )
{
	const int f = drapeau3_num( pParams );
	return f >= 0 && ( *drapeaux3() & ( 1u << f ));
}

// @script | DesktopTH3GetGoal | desktop: THPS3's GetGoal goal = n (THPS3's
// numbering: 3 SKATE, 4 trickspot, 5 tape) for this skater's career
bool ScriptDesktopTH3GetGoal( Script::CStruct *pParams, Script::CScript *pScript )
{
	int g = -1;
	pParams->GetInteger( crc( "goal" ), &g, Script::NO_ASSERT );
	static const int de_th3[NB_G] = { G_HIGH, G_PRO, G_SICK, G_SKATE, G_TS, G_TAPE, G_S1, G_S2, G_S3 };
	if( !s_choix || g < 0 || g >= NB_G ) return false;
	return gagne_deja( de_th3[g] );
}

} // namespace CFuncs

#endif
