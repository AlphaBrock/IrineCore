#include "stdafx.h"
#include "DnAIBotController.h"
#include "DnAIBotPartyDirector.h"
#include "PlayerBotsModule.h"
#include "DnPlayerActor.h"
#include "DnMonsterActor.h"
#include "DNGameRoom.h"
#include "DNUserSession.h"

#include <cmath>

#ifdef _DEBUG
#define new new(_NORMAL_BLOCK,__FILE__,__LINE__)
#endif

// Dungeon and Nest party tactics of CDnAIBotController: pull discipline, target split, rescue of the
// human player, perception delay, self preservation and callouts. The rules themselves are pure
// functions in BotPartyTactics.cpp.

using namespace Irine::Modules;

namespace
{
	float FlatDist( const EtVector3& a, const EtVector3& b )
	{
		const float dx = a.x - b.x;
		const float dz = a.z - b.z;
		return sqrtf( dx * dx + dz * dz );
	}

	bool IsHealerJob( CDnActor* pActor )
	{
		return pActor && pActor->IsPlayerActor() &&
			AIBot::GetJobRole( (BYTE)static_cast<CDnPlayerActor*>( pActor )->GetJobClassID() ) == AIBot::RoleType::Healer;
	}
}

// ---------------------------------------------------------------------------------------------
// Setup
// ---------------------------------------------------------------------------------------------

unsigned int CDnAIBotController::GetTacticsRoomID() const
{
	return ( m_pActor && m_pActor->GetGameRoom() ) ? (unsigned int)m_pActor->GetGameRoom()->GetRoomID() : 0;
}

float CDnAIBotController::TacticsRand01()
{
	m_uTacticsSeed = m_uTacticsSeed * 1664525u + 1013904223u;
	return (float)( ( m_uTacticsSeed >> 8 ) & 0xFFFF ) / 65535.f;
}

void CDnAIBotController::InitializeTactics()
{
	// Temperaments belong to dungeon parties; PvP pacing comes from [PvP] only
	if( m_pActor->GetGameRoom() && m_pActor->GetGameRoom()->bIsPvPRoom() )
	{
		m_Personality = BotPersonalityTuning();
		return;
	}
	const unsigned int uiRoomID = GetTacticsRoomID();
	m_uTacticsSeed = (unsigned int)timeGetTime() ^ ( uiRoomID * 7919u ) ^ ( (unsigned int)( m_nBotSlotIndex + 1 ) * 104729u );
	const BotPersonality ePersonality = BotStrategyUtil::PickPersonality( uiRoomID, m_nBotSlotIndex );
	m_Personality = BotStrategyUtil::GetPersonalityTuning( ePersonality, PlayerBotsModule::GetActiveConfig().personalities );
	g_Log.Log( LogType::_NORMAL, L"[AIBot] Personality Bot=%s Type=%d (0=steady 1=aggressive 2=protective)\n", m_pActor->GetName(), (int)ePersonality );
}

void CDnAIBotController::BeginTacticsStage()
{
	m_mapFoeReads.clear();
	m_bRetreating = false;
	m_fRecoverTimer = 0.f;
	if( m_pActor && m_pActor->GetGameRoom() )
	{
		m_uiTacticsRoomID = GetTacticsRoomID();
		m_uTacticsToken = CDnAIBotPartyDirector::Get().BeginStage( m_uiTacticsRoomID, timeGetTime() );
	}
}

void CDnAIBotController::EndTacticsStage()
{
	if( m_uTacticsToken != 0 )
		CDnAIBotPartyDirector::Get().EndStage( m_uiTacticsRoomID, m_uTacticsToken );
	m_uTacticsToken = 0;
}

// ---------------------------------------------------------------------------------------------
// Damage and ultimates
// ---------------------------------------------------------------------------------------------

float CDnAIBotController::GetSharedDamagePercent( CDNGameRoom* pRoom, int nPerBotPercent )
{
	const PlayerBotsConfig& cfg = PlayerBotsModule::GetActiveConfig();
	if( !pRoom || cfg.botPartyDamageLimit <= 0 )
		return (float)nPerBotPercent;

	int nBots = 0;
	for( DWORD i = 0; i < pRoom->GetUserCount(); ++i )
	{
		CDNUserSession* pSess = pRoom->GetUserData( i );
		if( pSess && pSess->bIsAIBot() )
			++nBots;
	}
	const bool bRescue = CDnAIBotPartyDirector::Get().IsRescueActive( (unsigned int)pRoom->GetRoomID(), timeGetTime() );
	return BotStrategyUtil::ComputeSharedBotDamagePercent( nPerBotPercent, cfg.botPartyDamageLimit, nBots, bRescue );
}

void CDnAIBotController::RecordDamageDealt( CDnActor* pHitter, CDnActor* pTarget, INT64 nDamage )
{
	if( !pHitter || !pTarget || nDamage <= 0 || !pTarget->IsMonsterActor() || pHitter->GetTeam() == pTarget->GetTeam() )
		return;

	DnActorHandle hSummoner;
	CDnActor* pOwner = pHitter;
	if( pHitter->IsMonsterActor() )
	{
		hSummoner = static_cast<CDnMonsterActor*>( pHitter )->GetSummonerPlayerActor();
		pOwner = hSummoner ? hSummoner.GetPointer() : NULL;
	}
	if( !pOwner || !pOwner->IsPlayerActor() )
		return;

	CDnPlayerActor* pPlayer = static_cast<CDnPlayerActor*>( pOwner );
	CDNGameRoom* pRoom = pPlayer->GetGameRoom();
	if( !pRoom || pRoom->bIsPvPRoom() || !pRoom->HasAIBots() )
		return;
	CDnAIBotPartyDirector::Get().RecordDamage( (unsigned int)pRoom->GetRoomID(), pPlayer->GetUniqueID(),
		pPlayer->GetName(), pPlayer->IsAIBotActor(), pOwner != pHitter, nDamage, timeGetTime() );
}

bool CDnAIBotController::IsUltimateReady() const
{
	const PlayerBotsConfig& cfg = PlayerBotsModule::GetActiveConfig();
	return CDnAIBotPartyDirector::Get().IsUltimateAllowed( GetTacticsRoomID(), timeGetTime(),
		(DWORD)cfg.ultimateIntervalSec * 1000, (DWORD)cfg.fightOpenerSec * 1000 );
}

bool CDnAIBotController::IsFightOpener() const
{
	return CDnAIBotPartyDirector::Get().IsFightOpener( GetTacticsRoomID(), timeGetTime(),
		(DWORD)PlayerBotsModule::GetActiveConfig().fightOpenerSec * 1000 );
}

void CDnAIBotController::NoteUltimateCast()
{
	CDnAIBotPartyDirector::Get().NoteUltimate( GetTacticsRoomID(), m_pActor->GetUniqueID(), m_pActor->GetName(), timeGetTime() );
}

void CDnAIBotController::NoteTumble()
{
	CDnAIBotPartyDirector::Get().NoteTumble( GetTacticsRoomID(), m_pActor->GetUniqueID(), m_pActor->GetName() );
}

void CDnAIBotController::NoteHumanAttack( CDNGameRoom* pRoom )
{
	CDnAIBotPartyDirector::Get().OpenFight( (unsigned int)pRoom->GetRoomID(), timeGetTime(), CDnAIBotPartyDirector::Pull_Human );
}

void CDnAIBotController::NoteAttackCommand()
{
	CDnAIBotPartyDirector::Get().OpenFight( GetTacticsRoomID(), timeGetTime(), CDnAIBotPartyDirector::Pull_Command );
}

// ---------------------------------------------------------------------------------------------
// Pull discipline, target split and rescue. All of it runs inside ScanArenaAndParty.
// ---------------------------------------------------------------------------------------------

void CDnAIBotController::BeginTeamScan( TeamScan& Team, CDnPlayerActor* pLeader, DnActorHandle hHumanTarget )
{
	const PlayerBotsConfig& cfg = PlayerBotsModule::GetActiveConfig();
	Team.dwNow = timeGetTime();
	Team.uiRoomID = GetTacticsRoomID();
	Team.pLeader = pLeader;

	CDnAIBotPartyDirector& Director = CDnAIBotPartyDirector::Get();
	Team.bFightRunning = Director.IsFightRunning( Team.uiRoomID, Team.dwNow );
	Team.bRescue = cfg.rescueHuman && Director.IsRescueActive( Team.uiRoomID, Team.dwNow );

	// Without a living player to wait for, or after the "attack" command, bots pick fights on their own
	Team.bHoldFire = cfg.waitForHumanPull && cfg.assistHumanLeader && HasCombatStrategy( CS_ASSIST ) &&
		pLeader && !pLeader->IsDie() && !m_hForcedAssistTarget;

	bool bHumanFightsTrash = true;
	if( hHumanTarget && hHumanTarget->IsMonsterActor() )
	{
		Team.dwHumanTargetUID = hHumanTarget->GetUniqueID();
		Team.vHumanTargetPos = *hHumanTarget->GetPosition();
		bHumanFightsTrash = static_cast<CDnMonsterActor*>( hHumanTarget.GetPointer() )->GetGrade() < CDnMonsterState::Elite;
	}
	const bool bBossAlive = m_LastScan.hPriorityBoss && !m_LastScan.hPriorityBoss->IsDie();
	Team.bSplitTrash = cfg.splitTrashTargets && bHumanFightsTrash && !bBossAlive && !m_hForcedAssistTarget;

	CDNGameRoom* pRoom = m_pActor->GetGameRoom();
	if( !pRoom )
		return;

	// Damage dealers take turns at assisting; tanks and healers only when there is nobody else
	int nDealers = 0, nMyDealerIndex = -1;
	int nBots = 0, nMyBotIndex = -1;
	for( DWORD i = 0; i < pRoom->GetUserCount(); ++i )
	{
		CDNUserSession* pSess = pRoom->GetUserData( i );
		if( !pSess || !pSess->GetActorHandle() )
			continue;
		CDnPlayerActor* pMate = static_cast<CDnPlayerActor*>( pSess->GetActorHandle().GetPointer() );
		if( !pMate || pMate->IsDie() )
			continue;

		const AIBot::RoleType eRole = AIBot::GetJobRole( (BYTE)pMate->GetJobClassID() );
		if( pMate != m_pActor && eRole == AIBot::RoleType::Healer && !Team.hHealer )
			Team.hHealer = pMate->GetActorHandle();
		if( !pSess->bIsAIBot() )
		{
			if( !pSess->bIsGMTrace() )
				Team.vecHumans.push_back( pMate );
			continue;
		}

		if( pMate == m_pActor )
			nMyBotIndex = nBots;
		++nBots;
		if( eRole != AIBot::RoleType::Tank && eRole != AIBot::RoleType::Healer )
		{
			if( pMate == m_pActor )
				nMyDealerIndex = nDealers;
			++nDealers;
		}
		if( pMate != m_pActor && pMate->GetAIBotController() )
		{
			DnActorHandle hMateTarget = pMate->GetAIBotController()->GetTargetActor();
			if( hMateTarget )
				Team.vecMateTargets.push_back( hMateTarget->GetUniqueID() );
		}
	}
	Team.vecFoesAtHuman.assign( Team.vecHumans.size(), 0 );
	if( Team.dwHumanTargetUID != 0 )
	{
		const int nCandidates = ( nDealers > 0 ) ? nDealers : nBots;
		const int nMyIndex = ( nDealers > 0 ) ? nMyDealerIndex : nMyBotIndex;
		Team.bAssistBot = ( nMyIndex >= 0 && nMyIndex == BotStrategyUtil::PickAssistIndex( Team.dwHumanTargetUID, nCandidates ) );
	}
}

bool CDnAIBotController::MayEngageFoe( TeamScan& Team, CDnMonsterActor* pMon )
{
	DnActorHandle hAggro = pMon->GetAggroTarget();
	const char* szAction = pMon->GetCurrentAction();

	BotPullContext ctx;
	ctx.isHumanTarget = ( Team.dwHumanTargetUID != 0 && pMon->GetUniqueID() == Team.dwHumanTargetUID );
	ctx.isAggroOnParty = ( hAggro && hAggro->IsPlayerActor() && !hAggro->IsDie() && hAggro->GetTeam() == m_pActor->GetTeam() );
	ctx.isWounded = ( pMon->GetHP() < pMon->GetMaxHP() );
	ctx.isNearHumanTarget = ( Team.dwHumanTargetUID != 0 && FlatDist( Team.vHumanTargetPos, *pMon->GetPosition() ) <= 400.f );

	// A swing counts even when it misses, or when the bots take no damage at all
	if( ctx.isAggroOnParty && ( pMon->IsAttack() || pMon->IsProcessSkill() ||
		( szAction && ( strstr( szAction, "Attack" ) || strstr( szAction, "Skill" ) ) ) ) )
	{
		CDnAIBotPartyDirector::Get().OpenFight( Team.uiRoomID, Team.dwNow, CDnAIBotPartyDirector::Pull_Monster );
		Team.bFightRunning = true;
	}
	ctx.isFightRunning = Team.bFightRunning;

	if( Team.bFightRunning && ( ctx.isAggroOnParty || ctx.isWounded ) )
		CDnAIBotPartyDirector::Get().KeepFightOpen( Team.uiRoomID, Team.dwNow );

	return !Team.bHoldFire || BotStrategyUtil::MayEngageFoe( ctx );
}

int CDnAIBotController::ScoreTeamwork( TeamScan& Team, CDnMonsterActor* pMon )
{
	DnActorHandle hAggro = pMon->GetAggroTarget();
	const bool bAggroAlive = ( hAggro && !hAggro->IsDie() );
	const bool bAggroOnHealer = ( bAggroAlive && hAggro.GetPointer() != m_pActor && IsHealerJob( hAggro.GetPointer() ) );
	bool bAggroOnHuman = false;
	float fHumanDist = FLT_MAX; // To the closest player
	for( size_t h = 0; h < Team.vecHumans.size(); ++h )
	{
		const float fDist = FlatDist( *Team.vecHumans[h]->GetPosition(), *pMon->GetPosition() );
		if( fDist < fHumanDist )
			fHumanDist = fDist;
		if( !bAggroAlive || hAggro.GetPointer() != Team.vecHumans[h] )
			continue;
		bAggroOnHuman = true;
		if( fDist <= 340.f )
			++Team.vecFoesAtHuman[h];
	}
	const bool bTank = HasCombatStrategy( CS_TANK ) || m_Role == AIBot::RoleType::Tank;

	int nScore = 0;
	if( bAggroOnHuman && Team.bRescue && !HasCombatStrategy( CS_HEALER ) )
		nScore += 700;
	if( bAggroOnHuman || bAggroOnHealer )
		nScore += m_Personality.peelBonus;

	if( Team.bSplitTrash && pMon->GetGrade() < CDnMonsterState::Elite )
	{
		BotSplitContext ctx;
		ctx.isHumanTarget = ( Team.dwHumanTargetUID != 0 && pMon->GetUniqueID() == Team.dwHumanTargetUID && HasCombatStrategy( CS_ASSIST ) );
		ctx.isAssistBot = Team.bAssistBot;
		ctx.isAggroOnHuman = bAggroOnHuman;
		ctx.isAggroOnHealer = bAggroOnHealer;
		// ScoreEnemyPriority gives the proximity bonus only to damage dealers, healers and supports
		ctx.isNearHuman = ( fHumanDist < 360.f && m_Role != AIBot::RoleType::IceStacker && !HasCombatStrategy( CS_ICESTACK ) );
		ctx.isTank = bTank;
		for( size_t i = 0; i < Team.vecMateTargets.size(); ++i )
		{
			if( Team.vecMateTargets[i] == pMon->GetUniqueID() )
				++ctx.otherBotsOnFoe;
		}
		nScore += BotStrategyUtil::ComputeTrashSplitScore( ctx );
	}
	return nScore;
}

void CDnAIBotController::EndTeamScan( TeamScan& Team, ArenaScanResult& res )
{
	const PlayerBotsConfig& cfg = PlayerBotsModule::GetActiveConfig();
	res.hHealerAlly = Team.hHealer;

	if( res.hPriorityBoss )
		CDnAIBotPartyDirector::Get().NoteBoss( Team.uiRoomID, res.hPriorityBoss->GetUniqueID(), Team.dwNow );

	if( !cfg.rescueHuman )
		return;
	for( size_t h = 0; h < Team.vecHumans.size(); ++h )
	{
		CDnPlayerActor* pHuman = Team.vecHumans[h];
		const int nFoes = Team.vecFoesAtHuman[h];
		const INT64 nMaxHP = pHuman->GetMaxHP();
		const float fHpRatio = ( nMaxHP > 0 ) ? (float)pHuman->GetHP() / (float)nMaxHP : 1.f;
		if( !BotStrategyUtil::IsHumanInTrouble( fHpRatio, pHuman->IsDown(), nFoes, cfg.rescueHpPercent, cfg.rescueSurroundCount ) )
			continue;

		CDnAIBotPartyDirector::Get().NoteRescue( Team.uiRoomID, Team.dwNow );
		if( fHpRatio * 100.f <= (float)cfg.rescueHpPercent )
			WarnHuman( pHuman, CDnAIBotPartyDirector::Channel_LowHp, "LowHp", L"You are low, step back!" );
		else if( cfg.rescueSurroundCount > 0 && nFoes >= cfg.rescueSurroundCount )
			WarnHuman( pHuman, CDnAIBotPartyDirector::Channel_Surrounded, "Surrounded", L"You are surrounded, I'm coming!" );
	}
}

// ---------------------------------------------------------------------------------------------
// Perception: a bot needs a moment to notice an attack and sometimes misses one
// ---------------------------------------------------------------------------------------------

void CDnAIBotController::ObserveFoeAction( CDnMonsterActor* pMon )
{
	const int nActionIndex = pMon->GetCurrentActionIndex();
	CDnActionBase::ActionElementStruct* pElem = ( nActionIndex >= 0 ) ? pMon->GetElement( nActionIndex ) : NULL;
	const DWORD dwUID = pMon->GetUniqueID();
	if( !pElem || !BotStrategyUtil::IsFoeCombatAction( pElem->szName.c_str() ) )
	{
		m_mapFoeReads.erase( dwUID );
		return;
	}

	const DWORD dwNow = timeGetTime();
	std::map<DWORD, FoeActionRead>::iterator it = m_mapFoeReads.find( dwUID );
	const bool bAlert = ( it != m_mapFoeReads.end() && ( dwNow - it->second.dwLastSeen ) <= 500 );
	if( bAlert && it->second.nActionIndex == nActionIndex )
	{
		it->second.dwLastSeen = dwNow;
		return;
	}

	if( m_mapFoeReads.size() > 64 )
		m_mapFoeReads.clear();
	const PlayerBotsConfig& cfg = PlayerBotsModule::GetActiveConfig();
	FoeActionRead Read;
	Read.nActionIndex = nActionIndex;
	Read.dwFirstSeen = dwNow;
	Read.dwLastSeen = dwNow;
	Read.nReactMs = BotStrategyUtil::ComputeReactionMs( cfg.reactionDelayMinMs, cfg.reactionDelayMaxMs, TacticsRand01(), bAlert );
	Read.bOverlooked = ( TacticsRand01() * 100.f < (float)cfg.dodgeMistakePercent );
	m_mapFoeReads[dwUID] = Read;
}

bool CDnAIBotController::HasNoticedThreat( CDnMonsterActor* pMon, const BossThreatInfo& Threat ) const
{
	std::map<DWORD, FoeActionRead>::const_iterator it = m_mapFoeReads.find( pMon->GetUniqueID() );
	if( it == m_mapFoeReads.end() )
		return false;
	if( it->second.bOverlooked && Threat.eKind != Threat_RoomWipe && Threat.eKind != Threat_StompJump )
		return false;
	return (int)( timeGetTime() - it->second.dwFirstSeen ) >= it->second.nReactMs;
}

bool CDnAIBotController::ShouldTumbleAgainst( const BossThreatInfo& Threat ) const
{
	bool bEliteOrBoss = false;
	DnActorHandle hFoe = Threat.hBoss;
	if( hFoe && hFoe->IsMonsterActor() )
		bEliteOrBoss = static_cast<CDnMonsterActor*>( hFoe.GetPointer() )->GetGrade() >= CDnMonsterState::Elite;
	return BotStrategyUtil::ShouldTumble( bEliteOrBoss, Threat.eKind == Threat_RoomWipe || Threat.eKind == Threat_StompJump,
		Threat.fThreatDamageRatio, m_LastScan.bSelfInCriticalHp, PlayerBotsModule::GetActiveConfig().trashFootworkOnly );
}

// ---------------------------------------------------------------------------------------------
// Self preservation
// ---------------------------------------------------------------------------------------------

void CDnAIBotController::UpdateSelfPreservation( float fDelta )
{
	const PlayerBotsConfig& cfg = PlayerBotsModule::GetActiveConfig();
	const INT64 nMaxHP = m_pActor->GetMaxHP();
	const float fHpRatio = ( nMaxHP > 0 ) ? (float)m_pActor->GetHP() / (float)nMaxHP : 1.f;
	m_bRetreating = !cfg.botUnlimitedHP && m_LastScan.bHasAnyEnemy &&
		BotStrategyUtil::UpdateRetreat( m_bRetreating, fHpRatio, cfg.botRetreatHpPercent, HasCombatStrategy( CS_TANK ) );

	const bool bResting = ( !m_LastScan.bHasAnyEnemy && m_fOutOfCombatTimer > 2.f );
	if( cfg.botRecoverPercent <= 0 || m_pActor->IsDie() || ( !bResting && !m_bRetreating ) )
	{
		m_fRecoverTimer = 0.f;
		return;
	}
	m_fRecoverTimer += fDelta;
	if( m_fRecoverTimer < 1.f )
		return;
	m_fRecoverTimer = 0.f;

	// Immortal bots stop at 1 HP and nothing else restores them in a party without a healer
	float fShare = (float)cfg.botRecoverPercent / 100.f;
	if( m_bRetreating && m_LastScan.hHealerAlly )
		fShare *= 0.5f;
	INT64 nHP = m_pActor->GetHP();
	int nSP = m_pActor->GetSP();
	const int nMaxSP = m_pActor->GetMaxSP();
	if( nHP < nMaxHP )
		nHP += (INT64)( (double)nMaxHP * fShare ) + 1;
	if( bResting && nSP < nMaxSP )
		nSP += (int)( (float)nMaxSP * fShare ) + 1;
	if( nHP != m_pActor->GetHP() || nSP != m_pActor->GetSP() )
		m_pActor->CmdRefreshHPSP( nHP, nSP );
}

bool CDnAIBotController::GetRetreatPosition( EtVector3& vOut ) const
{
	DnActorHandle hTarget = m_hTargetActor;
	if( !m_bRetreating || HasNonCombatStrategy( NCS_STAY ) || !hTarget || hTarget->IsDie() )
		return false;
	DnActorHandle hAnchor = m_LastScan.hHealerAlly;
	if( !hAnchor || hAnchor->IsDie() )
		hAnchor = m_LastScan.hHumanLeader;
	if( !hAnchor || hAnchor->IsDie() )
		return false;

	const EtVector3 vAnchor = *hAnchor->GetPosition();
	EtVector3 vDir = vAnchor - *hTarget->GetPosition();
	vDir.y = 0.f;
	if( EtVec3LengthSq( &vDir ) < 1.f )
		vDir = EtVector3( 0.f, 0.f, 1.f );
	EtVec3Normalize( &vDir, &vDir );
	vOut = vAnchor + vDir * 160.f;
	return true;
}

// ---------------------------------------------------------------------------------------------
// Callouts
// ---------------------------------------------------------------------------------------------

void CDnAIBotController::SayCallout( const char* szKey, const WCHAR* wszFallback, float fRoomCooldownSec )
{
	const std::wstring strText = PlayerBotsModule::GetCalloutText( szKey, wszFallback );
	MaybeSendTacticalCallout( strText.c_str(), fRoomCooldownSec );
}

// Tells one player, or everybody when pHuman is NULL
void CDnAIBotController::WarnHuman( CDnPlayerActor* pHuman, int nChannel, const char* szKey, const WCHAR* wszFallback )
{
	CDNGameRoom* pRoom = m_pActor->GetGameRoom();
	if( !pRoom || !PlayerBotsModule::GetActiveConfig().enableTacticalCallouts )
		return;
	const std::wstring strText = PlayerBotsModule::GetCalloutText( szKey, wszFallback );
	if( strText.empty() || !CDnAIBotPartyDirector::Get().TryClaimCallout( (unsigned int)pRoom->GetRoomID(),
		(CDnAIBotPartyDirector::CalloutChannel)nChannel, timeGetTime() ) )
		return;

	for( DWORD i = 0; i < pRoom->GetUserCount(); ++i )
	{
		CDNUserSession* pSess = pRoom->GetUserData( i );
		if( pSess && !pSess->bIsAIBot() && ( !pHuman || pSess == pHuman->GetUserSession() ) )
			pSess->SendChat( CHATTYPE_PARTY, (int)strText.size(), m_pActor->GetName(), strText.c_str() );
	}
}

// Points out attacks the player may not see: from behind, or covering the whole room
void CDnAIBotController::WarnHumanAboutFoe( CDnMonsterActor* pMon, CDnPlayerActor* pLeader )
{
	if( !pLeader || pLeader->IsDie() || !PlayerBotsModule::GetActiveConfig().enableTacticalCallouts )
		return;

	const EtVector3 vHumanPos = *pLeader->GetPosition();
	BossThreatInfo Threat;
	AnalyzeBossThreat( pMon, vHumanPos, Threat );
	if( Threat.eKind == Threat_None || !Threat.bBotCurrentlyInDanger || !HasNoticedThreat( pMon, Threat ) )
		return;

	if( Threat.eKind == Threat_RoomWipe )
	{
		WarnHuman( NULL, CDnAIBotPartyDirector::Channel_BigAttack, "BigAttack", L"Big attack coming, watch out!" );
		return;
	}
	EtVector3 vToFoe = *pMon->GetPosition() - vHumanPos;
	EtVector3 vFacing = pLeader->GetMatEx()->m_vZAxis;
	vToFoe.y = 0.f;
	vFacing.y = 0.f;
	if( EtVec3LengthSq( &vToFoe ) < 1.f || EtVec3LengthSq( &vFacing ) < 0.001f )
		return;
	EtVec3Normalize( &vToFoe, &vToFoe );
	EtVec3Normalize( &vFacing, &vFacing );
	if( EtVec3Dot( &vToFoe, &vFacing ) < -0.35f )
		WarnHuman( pLeader, CDnAIBotPartyDirector::Channel_BehindYou, "BehindYou", L"Behind you!" );
}
