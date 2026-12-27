#include "stdafx.h"
#include "DnDuplicateExplosionAndPassByDisconnectBlow.h"
#include "DnBlowParamUtil.h"
#include "DnTableDB.h"
#ifdef _GAMESERVER
#include "DNGameRoom.h"
#include "DNUserSession.h"
#endif

#if !defined( USE_BOOST_MEMPOOL )
#ifdef _DEBUG
#define new new(_NORMAL_BLOCK,__FILE__,__LINE__)
#endif
#endif

CDnDuplicateExplosionAndPassByDisconnectBlow::CDnDuplicateExplosionAndPassByDisconnectBlow( DnActorHandle hActor, const char* szValue )
	: CDnBlow( hActor )
	, m_nExplosionDamage( 0 )
	, m_nExplodeCount( 2 )
	, m_bExploded( false )
{
	m_StateBlow.emBlowIndex = STATE_BLOW::BLOW_319;
	SetValue( szValue );
	m_nExplosionDamage = static_cast<INT64>( DnBlowParamUtil::ParseDuplicateExplosionDamage( szValue ) );
	m_fValue = static_cast<float>( m_nExplosionDamage );
}

CDnDuplicateExplosionAndPassByDisconnectBlow::~CDnDuplicateExplosionAndPassByDisconnectBlow( void )
{
}

void CDnDuplicateExplosionAndPassByDisconnectBlow::OnSetParentSkillInfo()
{
	DNTableFileFormat* pSkillTable = GetDNTable( CDnTableDB::TSKILL );
	if( pSkillTable && m_ParentSkillInfo.iSkillID > 0 )
	{
		int nAmass = pSkillTable->GetFieldFromLablePtr( m_ParentSkillInfo.iSkillID, "_EffectAmassCount" )->GetInteger();
		if( nAmass >= 2 )
			m_nExplodeCount = nAmass;
	}
}

void CDnDuplicateExplosionAndPassByDisconnectBlow::OnBegin( LOCAL_TIME LocalTime, float fDelta )
{
	m_bExploded = false;
}

void CDnDuplicateExplosionAndPassByDisconnectBlow::Process( LOCAL_TIME LocalTime, float fDelta )
{
	CDnBlow::Process( LocalTime, fDelta );
}

void CDnDuplicateExplosionAndPassByDisconnectBlow::OnDuplicate( const STATE_BLOW& StateBlowInfo )
{
	m_StateBlow.fDurationTime = StateBlowInfo.fDurationTime;
	if( !StateBlowInfo.szValue.empty() )
	{
		SetValue( StateBlowInfo.szValue.c_str() );
		m_nExplosionDamage = static_cast<INT64>( DnBlowParamUtil::ParseDuplicateExplosionDamage( StateBlowInfo.szValue.c_str() ) );
		m_fValue = static_cast<float>( m_nExplosionDamage );
	}

#ifdef _GAMESERVER
	if( m_bExploded || !m_hActor || m_hActor->IsDie() )
		return;

	if( m_iDuplicateCount >= m_nExplodeCount )
	{
		m_bExploded = true;
		const int nDmg = DnBlowParamUtil::ClampBlowDamageToInt32( static_cast<int64_t>( m_nExplosionDamage ) );
		if( nDmg > 0 )
		{
			DnActorHandle hAttacker = m_ParentSkillInfo.hSkillUser ? m_ParentSkillInfo.hSkillUser : m_hActor;
			m_hActor->RequestDamageFromStateBlow( GetMySmartPtr(), nDmg );
			if( m_hActor->IsDie() )
				m_hActor->Die( hAttacker );
		}
		SetState( STATE_BLOW::STATE_END );
		m_hActor->CmdRemoveStateEffectFromID( GetBlowID() );
	}
#endif
}

void CDnDuplicateExplosionAndPassByDisconnectBlow::OnEnd( LOCAL_TIME LocalTime, float fDelta )
{
}

#ifdef _GAMESERVER
void CDnDuplicateExplosionAndPassByDisconnectBlow::PassToAnotherPlayerOnDisconnect()
{
	if( m_bExploded || !m_hActor || GetDurationTime() <= 0.1f )
		return;

	CDNGameRoom* pRoom = static_cast<CDNGameRoom*>( m_hActor->GetRoom() );
	if( !pRoom )
		return;

	std::vector<DnActorHandle> vecCleanCandidates;
	std::vector<DnActorHandle> vecAllCandidates;

	for( DWORD i = 0; i < pRoom->GetUserCount(); ++i )
	{
		CDNUserSession* pSession = pRoom->GetUserData( i );
		if( !pSession || pSession->GetState() != SESSION_STATE_GAME_PLAY )
			continue;

		DnActorHandle hOther = pSession->GetActorHandle();
		if( !hOther || hOther == m_hActor || hOther->IsDie() )
			continue;

		vecAllCandidates.push_back( hOther );
		if( !hOther->IsAppliedThisStateBlow( STATE_BLOW::BLOW_319 ) )
			vecCleanCandidates.push_back( hOther );
	}

	const std::vector<DnActorHandle>& pool = !vecCleanCandidates.empty() ? vecCleanCandidates : vecAllCandidates;
	if( pool.empty() )
		return;

	DnActorHandle hTarget = pool[ _rand( pRoom ) % pool.size() ];
	const int nRemainMs = static_cast<int>( GetDurationTime() * 1000.0f );
	m_bExploded = true;
	hTarget->CmdAddStateEffect( &m_ParentSkillInfo, STATE_BLOW::BLOW_319, nRemainMs, GetValue(), false, false );
}
#endif
