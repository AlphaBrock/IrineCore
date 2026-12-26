#include "stdafx.h"
#include "DnAIBotController.h"
#include "PlayerBotsModule.h"
#include "DnPlayerActor.h"
#include "DnMonsterActor.h"
#include "DnSkill.h"
#include "DnBlow.h"
#include "DnBlowDef.h"
#include "DnStateBlow.h"
#include "DnBubbleSystem.h"
#include "DNGameRoom.h"
#include "DNUserSession.h"

#include <cmath>
#include <cstdlib>
#include <string>

#ifdef _DEBUG
#define new new(_NORMAL_BLOCK,__FILE__,__LINE__)
#endif

// Reads the state for the class rules in BotClassRotation.cpp.

using namespace Irine::Modules;

namespace
{
	const int kGuardianBubble = 100;	// SkillBubbleTable type gained by blocking
	const float kRelicBurstRange = 480.f;	// The relics burst within 5 m

	// Seconds left of the longest effect of this kind, 0 = not there. fMinValue filters by the first number of the value.
	float BlowSecondsLeft( CDnActor* pActor, STATE_BLOW::emBLOW_INDEX eBlow, float fMinValue )
	{
		if( !pActor || !pActor->GetStateBlow() )
			return 0.f;
		DNVector(DnBlowHandle) vBlows;
		pActor->GetStateBlow()->GetStateBlowFromBlowIndex( eBlow, vBlows );
		float fLeft = 0.f;
		for( size_t i = 0; i < vBlows.size(); ++i )
		{
			if( !vBlows[i] || vBlows[i]->IsEnd() || (float)atof( vBlows[i]->GetValue() ) <= fMinValue )
				continue;
			const float fTime = vBlows[i]->IsPermanent() ? 999.f : vBlows[i]->GetDurationTime();
			if( fTime > fLeft )
				fLeft = fTime;
		}
		return fLeft;
	}

	float FlatDist( const EtVector3& vA, const EtVector3& vB )
	{
		return sqrtf( ( vA.x - vB.x ) * ( vA.x - vB.x ) + ( vA.z - vB.z ) * ( vA.z - vB.z ) );
	}
}

bool CDnAIBotController::UsesClassRules() const
{
	if( !m_pActor || !PlayerBotsModule::GetActiveConfig().classRules || !BotStrategyUtil::HasClassRules( m_pActor->GetJobClassID() ) )
		return false;
	return m_pActor->GetGameRoom() && !m_pActor->GetGameRoom()->bIsPvPRoom();
}

BotRotationState CDnAIBotController::GetRotationState()
{
	BotRotationState State;
	State.inFight = m_LastScan.bHasAnyEnemy;
	State.myHp = m_LastScan.fMyHpRatio;
	State.allyHp = m_LastScan.fLowestMortalHpRatio;
	State.healHp = m_LastScan.fLowestHpRatio;
	State.healThreshold = GetHealThreshold();
	State.bossHp = m_LastScan.hPriorityBoss ? m_LastScan.fBossHpRatio : 1.f;
	State.burst = m_LastScan.bPartyBurstBuff ||
		( m_LastScan.hPriorityBoss && m_LastScan.hPriorityBoss->IsAppliedThisStateBlow( STATE_BLOW::BLOW_041 ) );

	if( m_pActor->GetBubbleSystem() )
		State.guardianBubbles = m_pActor->GetBubbleSystem()->GetBubbleCountByTypeID( kGuardianBubble );

	for( DWORD i = 0; i < m_pActor->GetSkillCount(); ++i )
	{
		DnSkillHandle hSkill = m_pActor->GetSkillFromIndex( i );
		if( !hSkill )
			continue;
		switch( hSkill->GetClassID() )
		{
			case 3208: State.tauntReady = ( hSkill->CanExecute() == CDnSkill::UsingResult::Success ); break;
			case 3407: State.shockReady = ( hSkill->CanExecute() == CDnSkill::UsingResult::Success ); break;
			case 3210: State.knowsAvatar = true; break;
			case 3412: State.knowsMiracle = true; break;
			default: break;
		}
	}

	if( !m_hTargetActor || m_hTargetActor->IsDie() )
		return State;

	CDnActor* pFoe = m_hTargetActor.GetPointer();
	State.foeShockLeft = BlowSecondsLeft( pFoe, STATE_BLOW::BLOW_043, -1.f );
	State.foeArmorBreakLeft = BlowSecondsLeft( pFoe, STATE_BLOW::BLOW_134, 1.f );
	State.foeHitsAlly = ( m_hTargetActor == m_LastScan.hEnemyAttackingHuman || m_hTargetActor == m_LastScan.hEnemyAttackingHealer );
	if( pFoe->IsMonsterActor() )
	{
		CDnMonsterActor* pMonster = static_cast<CDnMonsterActor*>( pFoe );
		DnActorHandle hAggro = pMonster->GetAggroTarget();
		State.foeIsBig = ( pMonster->GetGrade() >= CDnMonsterState::Elite );
		State.foeHitsMe = ( hAggro && hAggro.GetPointer() == m_pActor );
	}

	if( m_pActor->GetJobClassID() == 43 )
	{
		DNVector(DnActorHandle) vecActors;
		CDnActor::ScanActor( m_pActor->GetRoom(), *m_pActor->GetPosition(), kRelicBurstRange, vecActors );
		for( size_t i = 0; i < vecActors.size(); ++i )
		{
			if( !vecActors[i] || vecActors[i]->IsDie() || !vecActors[i]->IsMonsterActor() )
				continue;
			CDnMonsterActor* pRelic = static_cast<CDnMonsterActor*>( vecActors[i].GetPointer() );
			if( pRelic->GetSummonerPlayerActor() == m_pActor->GetActorHandle() &&
				FlatDist( *pRelic->GetPosition(), *pFoe->GetPosition() ) <= kRelicBurstRange )
				++State.relicsAtFoe;
		}
	}
	if( State.inFight && State.foeIsBig )
		LogRuleSkills( State );
	return State;
}

// Tells why a key skill stays unused: ID=cast check (CDnSkill::UsingResult)/seconds of cooldown left/held by the rules
void CDnAIBotController::LogRuleSkills( const BotRotationState& State )
{
	const DWORD kInterval = 15000;
	static const int s_nKeySkills[] = { 3208, 3209, 3210, 3214, 3302, 3303, 3403, 3411, 3412, 3501, 3503 };

	const DWORD dwNow = timeGetTime();
	CDNUserSession* pSess = m_pActor->GetUserSession();
	if( !pSess || ( m_dwRuleSkillLogTime != 0 && dwNow - m_dwRuleSkillLogTime < kInterval ) )
		return;
	m_dwRuleSkillLogTime = dwNow;

	std::string strSkills;
	for( size_t i = 0; i < _countof( s_nKeySkills ); ++i )
	{
		DnSkillHandle hSkill = m_pActor->FindSkill( s_nKeySkills[i] );
		if( !hSkill )
			continue;
		const bool bHold = BotStrategyUtil::AdviseSkill( m_pActor->GetJobClassID(), s_nKeySkills[i], State ).hold;
		strSkills += " " + std::to_string( s_nKeySkills[i] ) + "=" + std::to_string( (int)hSkill->CanExecute() ) +
			"/" + std::to_string( (int)hSkill->GetElapsedDelayTime() ) + "/" + ( bHold ? "1" : "0" );
	}
	g_Log.Log( LogType::_NORMAL, pSess->GetWorldSetID(), pSess->GetAccountDBID(), pSess->GetCharacterDBID(), pSess->GetSessionID(),
		L"[AIBot] RuleSkills Bot=%s MyHp=%.0f%% AllyHp=%.0f%% FoeHitsMe=%d%S\n",
		m_pActor->GetName(), State.myHp * 100.f, State.allyHp * 100.f, State.foeHitsMe ? 1 : 0, strSkills.c_str() );
}

void CDnAIBotController::LogClassRule( CDnSkill* pSkill, const BotRotationState& State )
{
	CDNUserSession* pSess = m_pActor->GetUserSession();
	if( !pSess || !pSkill )
		return;
	g_Log.Log( LogType::_NORMAL, pSess->GetWorldSetID(), pSess->GetAccountDBID(), pSess->GetCharacterDBID(), pSess->GetSessionID(),
		L"[AIBot] ClassRule Bot=%s SkillID=%d MyHp=%.0f%% AllyHp=%.0f%% FoeHitsAlly=%d FoeHitsMe=%d Shock=%.1f ArmorBreak=%.1f Bubbles=%d Relics=%d Burst=%d\n",
		m_pActor->GetName(), pSkill->GetClassID(), State.myHp * 100.f, State.allyHp * 100.f, State.foeHitsAlly ? 1 : 0,
		State.foeHitsMe ? 1 : 0, State.foeShockLeft, State.foeArmorBreakLeft, State.guardianBubbles, State.relicsAtFoe, State.burst ? 1 : 0 );
}
