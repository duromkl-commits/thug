/*****************************************************************************
**  THUG desktop -- ped reactions and a livelier city                       **
**  Code/Sk/Modules/Skate/desktop_peds.cpp                                  **
**                                                                          **
**  Marcus 2026-11-26 (sandbox picks 3 and 6), built 2026-11-28:            **
**  - big tricks landed near peds: they turn and cheer (their own impressed **
**    anims), claps and crowd cheers on the bigger ones                     **
**  - a bail near peds: they wince (their disgust anims)                    **
**  - skating past a ped fast and close: it flinches and glares             **
**  - traffic: a car about to drive into the skater honks; peds a speeding  **
**    car passes close to flinch at it                                      **
**  Only peds walking or standing about on their own react (logic state     **
**  generic / generic_standing): goal givers, goal peds, ped skaters and    **
**  anyone busy dodging, falling or talking keep their own behaviour. Each  **
**  ped waits a while between reactions. The ped goes back to what it was   **
**  doing the way the game's own avoid state does (desktop_ped_react in     **
**  custom_music.cpp: stop, play, ped_initialize_movement, then             **
**  ped_return_to_precollision_state), without being moved off its path.   **
**  Sounds: the game's own clap/cheer/horn sounds; THUG has no generic ped  **
**  voice lines to use for this.                                            **
**  ini [gameplay] ped_reactions (1 on, 0 off). Not in net games.           **
*****************************************************************************/

#ifdef THUG_DESKTOP

#include <core/defines.h>
#include <stdio.h>
#include <math.h>

#include <gel/scripting/script.h>
#include <gel/scripting/struct.h>
#include <gel/scripting/checksum.h>
#include <gel/scripting/symboltable.h>
#include <gel/object/compositeobjectmanager.h>
#include <gel/components/pedlogiccomponent.h>
#include <gel/components/motioncomponent.h>
#include <gel/components/carphysicscomponent.h>
#include <gel/components/vehiclecomponent.h>
#include <sk/modules/skate/skate.h>
#include <sk/modules/skate/gamemode.h>
#include <sk/modules/skate/goalmanager.h>
#include <sk/modules/frontend/frontend.h>
#include <sk/gamenet/gamenet.h>
#include <sk/objects/skater.h>
#include <sk/objects/moviecam.h>
#include <sk/components/skaterstatecomponent.h>
#include <sys/timer.h>
#include "vita_log.h"

extern "C" int desktop_ped_reactions( void );	// desktop_runtime.cpp: ini ped_reactions
uint32 desktop_rush_ped( void );			// desktop_demented.cpp: Chaos Ped Rush

namespace
{
inline uint32 crc( const char *s ) { return Script::GenerateCRC( s ); }

const int NB_MEM = 96;
struct Memo { uint32 id; float t; };	// when a ped or car may react again
Memo  s_memo[NB_MEM];
int   s_nb_memo = 0;
float s_t = 0.0f;			// seconds of play
Mth::Vector s_sk_avant;			// skater position last frame
bool  s_sk_ok = false;
float s_sk_vit = 0.0f;			// skater speed, inches per second (smoothed)
float s_frole = 0.0f;			// next near-miss allowed
uint32 s_niv = 0;

struct Voiture { uint32 id; Mth::Vector pos; float vit; Mth::Vector dir; };
const int NB_VOIT = 24;
Voiture s_voit[NB_VOIT];
int s_nb_voit = 0;

bool attend( uint32 id )
{
	for( int i = 0; i < s_nb_memo; ++i ) if( s_memo[i].id == id ) return s_t < s_memo[i].t;
	return false;
}
void retenir( uint32 id, float delai )
{
	int k = -1, vieux = 0;
	for( int i = 0; i < s_nb_memo; ++i )
	{
		if( s_memo[i].id == id ) { k = i; break; }
		if( s_memo[i].t < s_memo[vieux].t ) vieux = i;
	}
	if( k < 0 ) k = s_nb_memo < NB_MEM ? s_nb_memo++ : vieux;
	s_memo[k].id = id; s_memo[k].t = s_t + delai;
}

bool en_jeu( void )
{
	if( !desktop_ped_reactions()) return false;
	Mdl::Skate *mdl = Mdl::Skate::Instance();
	if( !mdl || !mdl->GetLocalSkater()) return false;
	Game::CGameMode *mode = mdl->GetGameMode();
	if( !mode || mode->IsFrontEnd()) return false;
	GameNet::Manager *gn = GameNet::Manager::Instance();
	if( gn && gn->InNetGame()) return false;
	if( Mdl::FrontEnd::Instance()->GamePaused()) return false;
	if(( mdl->GetMovieManager() && mdl->GetMovieManager()->IsRolling())
	 || ( mdl->GetObjectAnimManager() && mdl->GetObjectAnimManager()->IsRolling())) return false;
	return true;
}

bool est_donneur( uint32 id )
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

// A ped that's just walking or standing about.
bool libre( Obj::CCompositeObject *o )
{
	Obj::CPedLogicComponent *pl = GetPedLogicComponentFromObject( o );
	if( !pl || pl->DesktopIsSkater()) return false;
	const uint32 st = pl->DesktopState();
	if( st != crc( "generic" ) && st != crc( "generic_standing" )) return false;
	int v = 0;
	if( o->GetIntegerTag( crc( "is_goal_ped" ), &v ) && v ) return false;
	if( attend( o->GetID()) || o->GetID() == desktop_rush_ped()) return false;
	if( est_donneur( o->GetID())) return false;
	return true;
}

// o reacts: kind = cheer, wince, flinch (at the skater) or car (at a car)
void reagir( Obj::CCompositeObject *o, const char *genre, int bruit )
{
	Script::CStruct p;
	p.AddChecksum( (uint32)0, crc( genre ));
	if( bruit == 1 ) p.AddChecksum( "clap", crc( ( o->GetID() & 1 ) ? "SmallPositiveClap01" : "SmallPositiveClap02" ));
	if( bruit == 2 ) p.AddChecksum( "clap", crc( "BigCrowdCheer01" ));
	retenir( o->GetID(), 12.0f );
	o->SwitchScript( crc( "desktop_ped_react" ), &p );
}

// Peds within 'portee' inches of the skater, nearest first (up to n).
int proches( const Mth::Vector &ici, float portee, Obj::CCompositeObject **out, int n )
{
	int k = 0;
	float d2[16];
	Lst::Search<Obj::CObject> sh;
	Obj::CCompositeObject *o = (Obj::CCompositeObject *)sh.FirstItem( Obj::CCompositeObjectManager::Instance()->GetRefObjectList());
	for( ; o; o = (Obj::CCompositeObject *)sh.NextItem())
	{
		if( !GetPedLogicComponentFromObject( o )) continue;
		Mth::Vector d = o->m_pos - ici;
		if( d[Y] > 120.0f || d[Y] < -120.0f ) continue;	// other floors
		d[Y] = 0.0f;
		const float l = d.LengthSqr();
		if( l > portee * portee || !libre( o )) continue;
		int i = k < n ? k++ : n;
		if( i == n ) { if( l >= d2[n - 1] ) continue; i = n - 1; }
		while( i > 0 && d2[i - 1] > l ) { d2[i] = d2[i - 1]; out[i] = out[i - 1]; --i; }
		d2[i] = l; out[i] = o;
	}
	return k;
}
} // namespace

// score.cpp: a combo landed (its points)
void desktop_peds_land( int score )
{
	if( score < 7500 || !en_jeu()) return;
	Obj::CSkater *sk = Mdl::Skate::Instance()->GetLocalSkater();
	Obj::CCompositeObject *o[6];
	// bigger combos reach further and more people
	const float portee = score >= 100000 ? 900.0f : ( score >= 30000 ? 720.0f : 540.0f );
	const int n = proches( sk->GetPos(), portee, o, score >= 100000 ? 6 : ( score >= 30000 ? 4 : 2 ));
	for( int i = 0; i < n; ++i )
	{
		// the nearest one makes the noise: claps, a crowd cheer for a huge one
		const int bruit = i ? 0 : ( score >= 150000 ? 2 : ( score >= 20000 ? 1 : 0 ));
		reagir( o[i], "cheer", bruit );
	}
	if( n ) VLOG( "DSK", "peds: %d cheer a %d combo", n, score );
}

// trickcomponent.cpp: the skater bailed
void desktop_peds_bail( void )
{
	if( !en_jeu()) return;
	Obj::CSkater *sk = Mdl::Skate::Instance()->GetLocalSkater();
	Obj::CCompositeObject *o[3];
	const int n = proches( sk->GetPos(), 480.0f, o, 3 );
	for( int i = 0; i < n; ++i ) reagir( o[i], "wince", 0 );
}

namespace Mdl
{
// Each frame, from DesktopGlueUpdate: near misses and traffic.
void DesktopPedsUpdate( Skate &mdl )
{
	if( mdl.m_cur_level != s_niv ) { s_niv = mdl.m_cur_level; s_nb_memo = 0; s_nb_voit = 0; s_sk_ok = false; s_t = 0.0f; }
	if( !en_jeu()) { s_sk_ok = false; return; }
	float dt = Tmr::FrameLength();
	if( dt <= 0.0f ) return;
	if( dt > 0.1f ) dt = 0.1f;
	s_t += dt;
	Obj::CSkater *sk = mdl.GetLocalSkater();
	const Mth::Vector ici = sk->GetPos();
	if( s_sk_ok )
	{
		Mth::Vector d = ici - s_sk_avant;
		float v = d.Length() / dt;
		if( v > 3000.0f ) v = 0.0f;	// a teleport or restart
		s_sk_vit += ( v - s_sk_vit ) * 0.2f;
	}
	s_sk_avant = ici; s_sk_ok = true;
	Obj::CSkaterStateComponent *st = GetSkaterStateComponentFromObject( sk );
	const bool bail = st && st->GetFlag( Obj::IS_BAILING );
	const bool conduit = st && st->GetDriving();

	// Near miss: past a ped at speed, within a few feet, still riding
	if( !bail && !conduit && s_sk_vit > 330.0f && s_t >= s_frole )	// about 19 mph
	{
		Obj::CCompositeObject *o[1];
		if( proches( ici, 54.0f, o, 1 ))
		{
			reagir( o[0], "flinch", 0 );
			s_frole = s_t + 2.0f;
		}
	}

	// Traffic: speeds from how far each car moved; cars that drive at the
	// skater honk, peds they pass fast and close flinch
	int nb = 0;
	Voiture neuf[NB_VOIT];
	Lst::Search<Obj::CObject> sh;
	Obj::CCompositeObject *o = (Obj::CCompositeObject *)sh.FirstItem( Obj::CCompositeObjectManager::Instance()->GetRefObjectList());
	for( ; o && nb < NB_VOIT; o = (Obj::CCompositeObject *)sh.NextItem())
	{
		if( !o->GetComponent( CRC_CARPHYSICS ) || o->GetComponent( CRC_VEHICLE )) continue;	// traffic, not a car being driven
		Voiture &c = neuf[nb++];
		c.id = o->GetID(); c.pos = o->m_pos; c.vit = 0.0f; c.dir.Set( 0.0f, 0.0f, 0.0f );
		for( int i = 0; i < s_nb_voit; ++i )
			if( s_voit[i].id == c.id )
			{
				Mth::Vector d = c.pos - s_voit[i].pos;
				d[Y] = 0.0f;
				const float l = d.Length();
				const float v = l / dt;
				c.vit = v > 3000.0f ? 0.0f : s_voit[i].vit + ( v - s_voit[i].vit ) * 0.2f;
				c.dir = l > 0.01f ? d * ( 1.0f / l ) : s_voit[i].dir;
				break;
			}
		if( c.vit < 150.0f ) continue;	// about 8 mph
		// the skater ahead of it, within about 2 s of driving and a lane wide
		Mth::Vector a = ici - c.pos;
		const float h = a[Y];
		a[Y] = 0.0f;
		const float devant = Mth::DotProduct( a, c.dir );
		Mth::Vector cote = a - c.dir * devant;
		if( !conduit && h > -80.0f && h < 160.0f && devant > 60.0f && devant < c.vit * 2.0f && devant < 1400.0f
		 && cote.Length() < 70.0f && !attend( c.id ))
		{
			retenir( c.id, 5.0f );
			o->SpawnAndRunScript( "desktop_car_honk" );
		}
		// peds it brushes past
		if( c.vit > 300.0f )
		{
			Obj::CCompositeObject *p[2];
			const int n = proches( c.pos, 100.0f, p, 2 );
			for( int i = 0; i < n; ++i ) reagir( p[i], "car", 0 );
		}
	}
	for( int i = 0; i < nb; ++i ) s_voit[i] = neuf[i];
	s_nb_voit = nb;
}
} // namespace Mdl

#endif // THUG_DESKTOP
