#include "stdafx.h"
#include "DnDeliveryHPBlow.h"
#include "DnBlowParamUtil.h"
#ifdef _GAMESERVER
#include "DnMonsterActor.h"
#endif

#if !defined( USE_BOOST_MEMPOOL )
#ifdef _DEBUG
#define new new(_NORMAL_BLOCK,__FILE__,__LINE__)
#endif
#endif

CDnDeliveryHPBlow::CDnDeliveryHPBlow( DnActorHandle hActor, const char* szValue )
	: CDnBlow( hActor )
	, m_fIntervalSec( 1.0f )
	, m_nTargetAreaID( 0 )
	, m_nDeliveryHP( 0 )
	, m_fAccumTime( 0.0f )
{
	m_StateBlow.emBlowIndex = STATE_BLOW::BLOW_302;
	SetValue( szValue );

	int64_t nParsedHP = 0;
	DnBlowParamUtil::ParseDeliveryHPParam( szValue, m_fIntervalSec, m_nTargetAreaID, nParsedHP );
	m_nDeliveryHP = static_cast<INT64>( nParsedHP );
	m_fValue = static_cast<float>( m_nDeliveryHP );
}

CDnDeliveryHPBlow::~CDnDeliveryHPBlow( void )
{
}

void CDnDeliveryHPBlow::OnBegin( LOCAL_TIME LocalTime, float fDelta )
{
	m_fAccumTime = 0.0f;
}

void CDnDeliveryHPBlow::Process( LOCAL_TIME LocalTime, float fDelta )
{
	CDnBlow::Process( LocalTime, fDelta );
#ifdef _GAMESERVER
	if( !m_hActor || m_hActor->IsDie() || m_nTargetAreaID <= 0 || m_nDeliveryHP <= 0 )
		return;

	m_fAccumTime += fDelta;
	while( m_fAccumTime + 1e-4f >= m_fIntervalSec )
	{
		m_fAccumTime -= m_fIntervalSec;
		if( m_fAccumTime < 0.0f )
			m_fAccumTime = 0.0f;
		DeliverHPOnce();
	}
#endif
}

void CDnDeliveryHPBlow::OnEnd( LOCAL_TIME LocalTime, float fDelta )
{
}

#ifdef _GAMESERVER
void CDnDeliveryHPBlow::DeliverHPOnce()
{
	if( !m_hActor || m_nTargetAreaID <= 0 || m_nDeliveryHP <= 0 )
		return;

	CMultiRoom* pRoom = m_hActor->GetRoom();
	if( !pRoom )
		return;

	DNVector(DnActorHandle) vlActors;
	CDnActor::ScanActor( pRoom, *m_hActor->GetPosition(), 100000.0f, vlActors );
	for( DWORD i = 0; i < vlActors.size(); ++i )
	{
		DnActorHandle hCand = vlActors[i];
		if( !hCand || hCand->IsDie() || !hCand->IsMonsterActor() )
			continue;

		CDnMonsterActor* pMon = static_cast<CDnMonsterActor*>( hCand.GetPointer() );
		if( !pMon )
			continue;

		bool bMatchedArea = ( pMon->GetBirthAreaHandle() == m_nTargetAreaID );
#ifdef PRE_MOD_DARKLAIR_RECONNECT
		if( !bMatchedArea )
			bMatchedArea = ( pMon->GetEventAreaUniqueID() == m_nTargetAreaID );
#endif
		if( !bMatchedArea )
			continue;

		const INT64 nCurHP = pMon->GetHP();
		const INT64 nMaxHP = pMon->GetMaxHP();
		if( nMaxHP <= 0 || nCurHP >= nMaxHP )
			continue;

		const INT64 nNewHP = ( m_nDeliveryHP >= nMaxHP - nCurHP ) ? nMaxHP : ( nCurHP + m_nDeliveryHP );
		if( nNewHP != nCurHP )
		{
			pMon->SetHP( nNewHP );
			pMon->CmdRefreshHPSP( nNewHP, pMon->GetSP() );
		}
	}
}
#endif
