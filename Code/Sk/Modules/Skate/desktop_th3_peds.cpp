/*****************************************************************************
**  THUG desktop -- THPS3 ped commands THUG doesn't have                    **
**  Code/Sk/Modules/Skate/desktop_th3_peds.cpp                              **
**                                                                          **
**  THPS3's ped scripts (th3_import.py) call C functions of THPS3's engine  **
**  that THUG dropped. Without them a THPS3 ped the skater rides at froze   **
**  in its idle and never got out of the way (Marcus 2026-12-31: "they just **
**  end up standing still then sliding around"):                            **
**  - Ped_AvoidSkater: the ped dives out of the skater's way (its JumpLeft, **
**    JumpForward or JumpBack animation and a short hop) and gets           **
**    LandedEscapeJump when it lands, which THPS3's scripts wait for;       **
**  - Obj_StopMovingAndRotating;                                            **
**  - Obj_VarSet / Obj_VarInc / Obj_VarGE: a ped's own counters (THPS3      **
**    counts dodges: on the third the ped knocks the skater down).          **
**  The rest is THPS3's own scripts: a fast skater (over 700) knocks the    **
**  ped down instead (Ped_FallForSkater).                                   **
*****************************************************************************/

#ifdef THUG_DESKTOP

#include <core/defines.h>
#include <math.h>

#include <gel/scripting/script.h>
#include <gel/scripting/struct.h>
#include <gel/scripting/checksum.h>
#include <gel/object/compositeobject.h>
#include <gel/components/motioncomponent.h>
#include <sk/modules/skate/skate.h>
#include <sk/objects/skater.h>

namespace
{

const int NB_VAR = 256;
struct Var { uint32 id; int n; int val; };
Var s_vars[NB_VAR];
int s_nb_vars = 0;

Var *var( Script::CScript *pScript, Script::CStruct *pParams, bool creer )
{
	if( !pScript || !pScript->mpObject ) return NULL;
	const uint32 id = pScript->mpObject->GetID();
	int n = 0;
	pParams->GetInteger( Script::GenerateCRC("var"), &n, Script::NO_ASSERT );
	for( int i = 0; i < s_nb_vars; ++i )
		if( s_vars[i].id == id && s_vars[i].n == n ) return &s_vars[i];
	if( !creer ) return NULL;
	if( s_nb_vars == NB_VAR )
	{
		// full (many levels' worth of peds): start over, they reset to 0
		s_nb_vars = 0;
	}
	Var &v = s_vars[s_nb_vars++];
	v.id = id; v.n = n; v.val = 0;
	return &v;
}

}

namespace CFuncs
{

bool ScriptDesktopTH3VarSet( Script::CStruct *pParams, Script::CScript *pScript )
{
	Var *v = var( pScript, pParams, true );
	if( !v ) return false;
	v->val = 0;
	pParams->GetInteger( Script::GenerateCRC("value"), &v->val, Script::NO_ASSERT );
	return true;
}

bool ScriptDesktopTH3VarInc( Script::CStruct *pParams, Script::CScript *pScript )
{
	Var *v = var( pScript, pParams, true );
	if( !v ) return false;
	++v->val;
	return true;
}

bool ScriptDesktopTH3VarGE( Script::CStruct *pParams, Script::CScript *pScript )
{
	Var *v = var( pScript, pParams, false );
	int val = 0;
	pParams->GetInteger( Script::GenerateCRC("value"), &val, Script::NO_ASSERT );
	return ( v ? v->val : 0 ) >= val;
}

// Obj_VarEQ / GT / LT Var = n Value = v, Obj_VarDec Var = n (Foundry's
// valve counter: "n of 5 Valves Un-Jammed", then the goal at 5)
static int var_val( Script::CScript *pScript, Script::CStruct *pParams, int *val )
{
	Var *v = var( pScript, pParams, false );
	*val = 0;
	pParams->GetInteger( Script::GenerateCRC("value"), val, Script::NO_ASSERT );
	return v ? v->val : 0;
}

bool ScriptDesktopTH3VarEQ( Script::CStruct *pParams, Script::CScript *pScript )
{
	int val; return var_val( pScript, pParams, &val ) == val;
}

bool ScriptDesktopTH3VarGT( Script::CStruct *pParams, Script::CScript *pScript )
{
	int val; return var_val( pScript, pParams, &val ) > val;
}

bool ScriptDesktopTH3VarLT( Script::CStruct *pParams, Script::CScript *pScript )
{
	int val; return var_val( pScript, pParams, &val ) < val;
}

bool ScriptDesktopTH3VarDec( Script::CStruct *pParams, Script::CScript *pScript )
{
	Var *v = var( pScript, pParams, true );
	if( !v ) return false;
	--v->val;
	return true;
}

// Ped_AvoidSkater's direction (script Ped_AvoidSkater in custom_music.cpp):
// away from the skater's line, sideways. Turns the ped so the chosen jump
// animation goes that way and gives the script <desktop_anim> (one of its
// JumpLeft / JumpForward / JumpBack) and <desktop_dir> (Obj_Jump heading).
bool ScriptDesktopTH3AvoidDir( Script::CStruct *pParams, Script::CScript *pScript )
{
	if( !pScript || !pScript->mpObject ) return false;
	Obj::CCompositeObject *o = (Obj::CCompositeObject *)( pScript->mpObject.Convert());
	Obj::CSkater *sk = Mdl::Skate::Instance()->GetLocalSkater();
	if( !sk ) return false;

	Mth::Vector d = o->m_pos - sk->GetPos();
	d[Y] = 0.0f;
	Mth::Vector v = sk->GetVel();
	v[Y] = 0.0f;
	Mth::Vector fuite;
	if( v.Length() > 30.0f )
	{
		v.Normalize();
		// the side of the skater's line the ped is on, straight out from it
		fuite.Set( -v[Z], 0.0f, v[X] );
		if( Mth::DotProduct( fuite, d ) < 0.0f ) fuite = -fuite;
	}
	else
	{
		fuite = d;
	}
	if( fuite.Length() < 0.01f ) fuite.Set( 1.0f, 0.0f, 0.0f );
	fuite.Normalize();

	// The jump that needs the least turning: forward, back, or to its left
	Mth::Vector face = o->GetDisplayMatrix()[Z];
	face[Y] = 0.0f;
	if( face.Length() < 0.01f ) face.Set( 0.0f, 0.0f, 1.0f );
	face.Normalize();
	Mth::Vector gauche = -Mth::CrossProduct( Mth::Vector( 0.0f, 1.0f, 0.0f ), face );	// -X
	const float av = Mth::DotProduct( face, fuite );
	const float ga = Mth::DotProduct( gauche, fuite );
	uint32 anim = 0;
	Mth::Vector z;
	if( av > 0.7f && pParams->GetChecksum( Script::GenerateCRC("JumpForward"), &anim, Script::NO_ASSERT ))
		z = fuite;
	else if( av < -0.7f && pParams->GetChecksum( Script::GenerateCRC("JumpBack"), &anim, Script::NO_ASSERT ))
		z = -fuite;
	else if( pParams->GetChecksum( Script::GenerateCRC("JumpLeft"), &anim, Script::NO_ASSERT ))
	{
		// face so that its left is the way out: X = Y x Z = (Zz, 0, -Zx),
		// left = -X, so left = fuite for Z = (fuite z, 0, -fuite x)
		z.Set( fuite[Z], 0.0f, -fuite[X] );
		(void)ga;
	}
	else if( pParams->GetChecksum( Script::GenerateCRC("JumpForward"), &anim, Script::NO_ASSERT ))
		z = fuite;
	else
		return false;

	Mth::Matrix m;
	m.Ident();
	m[Z] = z; m[Z][W] = 0.0f;
	m[Z].Normalize();
	m[X] = Mth::CrossProduct( m[Y], m[Z] );
	m[X].Normalize();
	m[Y] = Mth::CrossProduct( m[Z], m[X] );
	m[Y].Normalize();
	o->SetMatrix( m );
	o->SetDisplayMatrix( m );

	Script::CStruct *p = pScript->GetParams();
	p->AddChecksum( Script::GenerateCRC("desktop_anim"), anim );
	p->AddVector( Script::GenerateCRC("desktop_dir"), fuite[X], 0.5f, fuite[Z] );
	p->AddFloat( Script::GenerateCRC("desktop_y"), o->m_pos[Y] );
	return true;
}

}

#endif
