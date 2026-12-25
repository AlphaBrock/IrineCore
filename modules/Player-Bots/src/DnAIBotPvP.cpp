// PvP decision loop of the AI bots: read enemy players, dodge, punish, follow up and hold spacing.
// The dungeon party logic lives in DnAIBotController.cpp; both share the movement and cast primitives.
#include "stdafx.h"
#include "DnAIBotController.h"
#include "PlayerBotsModule.h"
#include "DnPlayerActor.h"
#include "DnMonsterActor.h"
#include "DnProjectile.h"
#include "DnSkill.h"
#include "IDnSkillProcessor.h"
#include "DnBlowDef.h"
#include "DnStateBlow.h"
#include "DnWeapon.h"
#include "DNGameRoom.h"
#include "DNUserSession.h"
#include "EtActionSignal.h"
#include "PvPGameMode.h"
#include "PvPAllKillMode.h"
#include "PvPCaptainMode.h"
#include "PvPOccupationPoint.h"
#include "PvPOccupationSystem.h"

#include <cfloat>
#include <cmath>
#include <cstring>
#include <map>
#include <mutex>
#include <set>
#include <vector>

#ifdef _DEBUG
#define new new(_NORMAL_BLOCK,__FILE__,__LINE__)
#endif

namespace
{
	const float TUMBLE_COOLDOWN = 3.5f;
	const float LONG_COOLDOWN = 30.f;	// Skills at or above this are kept for a real opening
	const int MAX_ATTACKERS_PER_HUMAN = 2;
	const int GHOUL_DANCE_SKILL = 78015;	// Emote skill: infinite loop Social_Dance
	const int GHOUL_GAS_SKILL = 78016;		// Emote skill: Social_Gas
	const char* const CAPTURE_ACTION = "GuildWar_Switch";
	const size_t HABIT_LENGTH = 8;

	// What the bots of one room share: the combo budget of every fighter and who attacks whom.
	// Rooms run on different threads, so every access is locked.
	class CPvPRoomBoard
	{
	public:
		static CPvPRoomBoard& Get()
		{
			static CPvPRoomBoard s_Instance;
			return s_Instance;
		}

		void Observe( UINT uiRoomID, DWORD dwTargetUID, float fHpRatio, bool bHelpless, DWORD dwNow, DWORD dwBackOffMs, const Irine::Modules::PvPBotTuning& tuning )
		{
			std::lock_guard<std::mutex> lock( m_Mutex );
			Irine::Modules::BotStrategyUtil::UpdatePvPCombo( Touch( uiRoomID, dwNow ).mapCombo[dwTargetUID], fHpRatio, bHelpless, dwNow, dwBackOffMs, tuning );
		}

		bool CanAttack( UINT uiRoomID, DWORD dwTargetUID, float fHpRatio, DWORD dwNow, const Irine::Modules::PvPBotTuning& tuning, bool* pbBigSkillUsed )
		{
			std::lock_guard<std::mutex> lock( m_Mutex );
			const Irine::Modules::PvPComboBudget& budget = Touch( uiRoomID, dwNow ).mapCombo[dwTargetUID];
			if( pbBigSkillUsed )
				*pbBigSkillUsed = budget.active && budget.bigSkills > 0;
			return Irine::Modules::BotStrategyUtil::CanContinuePvPCombo( budget, fHpRatio, tuning );
		}

		void NoteSkill( UINT uiRoomID, DWORD dwTargetUID, bool bOnOpening, bool bBigSkill, float fHpRatio, DWORD dwNow )
		{
			std::lock_guard<std::mutex> lock( m_Mutex );
			Irine::Modules::BotStrategyUtil::NotePvPComboSkill( Touch( uiRoomID, dwNow ).mapCombo[dwTargetUID], bOnOpening, bBigSkill, fHpRatio, dwNow );
		}

		// Records the bot's target. Returns how many other bots attacked the same target before it.
		int Claim( UINT uiRoomID, DWORD dwBotUID, DWORD dwTargetUID, DWORD dwNow )
		{
			std::lock_guard<std::mutex> lock( m_Mutex );
			std::map<DWORD, SClaim>& mapClaim = Touch( uiRoomID, dwNow ).mapClaim;
			SClaim& mine = mapClaim[dwBotUID];
			if( mine.dwTargetUID != dwTargetUID || dwNow - mine.dwLastMs > CLAIM_MS )
				mine.dwFirstMs = dwNow;
			mine.dwTargetUID = dwTargetUID;
			mine.dwLastMs = dwNow;
			int nBefore = 0;
			for( std::map<DWORD, SClaim>::const_iterator it = mapClaim.begin(); it != mapClaim.end(); ++it )
			{
				if( it->first == dwBotUID || it->second.dwTargetUID != dwTargetUID || dwNow - it->second.dwLastMs > CLAIM_MS )
					continue;
				const int nDiff = (int)( it->second.dwFirstMs - mine.dwFirstMs );
				if( nDiff < 0 || ( nDiff == 0 && it->first < dwBotUID ) )
					++nBefore;
			}
			return nBefore;
		}

		int CountOtherClaims( UINT uiRoomID, DWORD dwBotUID, DWORD dwTargetUID, DWORD dwNow )
		{
			std::lock_guard<std::mutex> lock( m_Mutex );
			return CountOthers( Touch( uiRoomID, dwNow ).mapClaim, dwBotUID, dwTargetUID, dwNow );
		}

		// Capture points, so that a team spreads over the map. The key holds the team and the point.
		void NoteGoal( UINT uiRoomID, DWORD dwBotUID, DWORD dwGoalKey, DWORD dwNow )
		{
			std::lock_guard<std::mutex> lock( m_Mutex );
			SClaim& mine = Touch( uiRoomID, dwNow ).mapGoal[dwBotUID];
			mine.dwTargetUID = dwGoalKey;
			mine.dwLastMs = dwNow;
		}

		int CountOtherGoals( UINT uiRoomID, DWORD dwBotUID, DWORD dwGoalKey, DWORD dwNow )
		{
			std::lock_guard<std::mutex> lock( m_Mutex );
			return CountOthers( Touch( uiRoomID, dwNow ).mapGoal, dwBotUID, dwGoalKey, dwNow );
		}

		float GetWorstComboLoss( UINT uiRoomID, DWORD dwTargetUID, DWORD dwNow )
		{
			std::lock_guard<std::mutex> lock( m_Mutex );
			return Touch( uiRoomID, dwNow ).mapCombo[dwTargetUID].worstLoss;
		}

	private:
		static const DWORD CLAIM_MS = 1200;
		static const DWORD ROOM_IDLE_MS = 30000;

		struct SClaim
		{
			DWORD dwTargetUID;
			DWORD dwFirstMs;
			DWORD dwLastMs;
			SClaim() : dwTargetUID( 0 ), dwFirstMs( 0 ), dwLastMs( 0 ) {}
		};
		struct SRoom
		{
			DWORD dwLastMs;
			std::map<DWORD, Irine::Modules::PvPComboBudget> mapCombo;
			std::map<DWORD, SClaim> mapClaim;
			std::map<DWORD, SClaim> mapGoal;
			SRoom() : dwLastMs( 0 ) {}
		};

		static int CountOthers( const std::map<DWORD, SClaim>& mapClaim, DWORD dwBotUID, DWORD dwTargetUID, DWORD dwNow )
		{
			int nCount = 0;
			for( std::map<DWORD, SClaim>::const_iterator it = mapClaim.begin(); it != mapClaim.end(); ++it )
			{
				if( it->first != dwBotUID && it->second.dwTargetUID == dwTargetUID && dwNow - it->second.dwLastMs <= CLAIM_MS )
					++nCount;
			}
			return nCount;
		}

		// Room IDs are reused, so an idle entry belongs to an older match
		SRoom& Touch( UINT uiRoomID, DWORD dwNow )
		{
			std::map<UINT, SRoom>::iterator it = m_mapRooms.find( uiRoomID );
			if( it == m_mapRooms.end() || dwNow - it->second.dwLastMs > ROOM_IDLE_MS )
			{
				for( std::map<UINT, SRoom>::iterator itOld = m_mapRooms.begin(); itOld != m_mapRooms.end(); )
				{
					if( dwNow - itOld->second.dwLastMs > ROOM_IDLE_MS ) m_mapRooms.erase( itOld++ );
					else ++itOld;
				}
				it = m_mapRooms.insert( std::make_pair( uiRoomID, SRoom() ) ).first;
			}
			it->second.dwLastMs = dwNow;
			return it->second;
		}

		std::mutex m_Mutex;
		std::map<UINT, SRoom> m_mapRooms;
	};

	inline float XZDist( const EtVector3& a, const EtVector3& b )
	{
		const float dx = a.x - b.x;
		const float dz = a.z - b.z;
		return sqrtf( dx * dx + dz * dz );
	}

	inline float ClampF( float v, float lo, float hi )
	{
		return ( v < lo ) ? lo : ( ( v > hi ) ? hi : v );
	}

	inline EtVector3 FlatDir( const EtVector3& vFrom, const EtVector3& vTo )
	{
		EtVector3 v( vTo.x - vFrom.x, 0.f, vTo.z - vFrom.z );
		const float fLen = sqrtf( v.x * v.x + v.z * v.z );
		if( fLen < 0.01f )
			return EtVector3( 0.f, 0.f, 1.f );
		return EtVector3( v.x / fLen, 0.f, v.z / fLen );
	}

	inline EtVector3 RotateFlatDeg( const EtVector3& v, float fDeg )
	{
		const float fRad = EtToRadian( fDeg );
		const float c = cosf( fRad );
		const float s = sinf( fRad );
		return EtVector3( v.x * c - v.z * s, 0.f, v.x * s + v.z * c );
	}

	inline float AngleDeg( const EtVector3& a, const EtVector3& b )
	{
		return EtToDegree( acosf( ClampF( a.x * b.x + a.z * b.z, -1.f, 1.f ) ) );
	}

	float HpRatio( CDnActor* pActor )
	{
		return ( pActor && pActor->GetMaxHP() > 0 ) ? ClampF( (float)pActor->GetHP() / (float)pActor->GetMaxHP(), 0.f, 1.f ) : 1.f;
	}

	bool IsHelplessState( CDnActor* pActor )
	{
		return pActor->IsHit() || pActor->IsStun() || pActor->IsAir() || pActor->IsDown();
	}

	// Prefixes only: skill actions may contain words such as "Down" or "Hit" further on
	bool IsCombatActionName( const char* szName )
	{
		static const char* s_szIgnored[] = { "Stand", "Move_", "Tumble_", "Hit_", "Down_", "Die" };
		if( !szName || !szName[0] )
			return false;
		for( size_t i = 0; i < _countof( s_szIgnored ); ++i )
		{
			if( strncmp( szName, s_szIgnored[i], strlen( s_szIgnored[i] ) ) == 0 )
				return false;
		}
		return true;
	}

	// Invincible, or still covered by the protection after a revival
	bool IsProtected( CDnActor* pActor )
	{
		return pActor->IsAppliedThisStateBlow( STATE_BLOW::BLOW_099 ) || pActor->IsAppliedThisStateBlow( STATE_BLOW::BLOW_057 );
	}

	bool HasAttackSignal( CDnActionBase::ActionElementStruct* pElem )
	{
		return pElem && ( pElem->MapSearch.find( STE_Hit ) != pElem->MapSearch.end() ||
			pElem->MapSearch.find( STE_Projectile ) != pElem->MapSearch.end() );
	}

	bool HasSignalAhead( CDnActionBase::ActionElementStruct* pElem, int nType, float fFrame )
	{
		std::map<int, std::vector<CEtActionSignal*>>::iterator it = pElem->MapSearch.find( nType );
		if( it == pElem->MapSearch.end() )
			return false;
		for( size_t i = 0; i < it->second.size(); ++i )
		{
			if( it->second[i] && (float)it->second[i]->GetEndFrame() >= fFrame )
				return true;
		}
		return false;
	}

	// All-kill and Tournament: one fighter per side, everybody else watches from the edge
	CPvPAllKillMode* GetDuelMode( CDNGameRoom* pRoom )
	{
		CPvPGameMode* pMode = pRoom->GetPvPGameMode();
		return ( pMode && ( pMode->bIsAllKillMode() || pMode->bIsTournamentMode() ) ) ? static_cast<CPvPAllKillMode*>( pMode ) : NULL;
	}

	bool IsLivingPlayerEnemy( CDnPlayerActor* pEnemy, int nMyTeam, CPvPAllKillMode* pDuel )
	{
		return pEnemy && !pEnemy->IsDie() && !pEnemy->IsGhost() && !pEnemy->bIsObserver() &&
			pEnemy->IsShow() && pEnemy->GetTeam() != nMyTeam && ( !pDuel || pDuel->bIsActiveActor( pEnemy->GetActorHandle() ) );
	}

	CPvPOccupactionSystem* GetCaptureSystem( CDNGameRoom* pRoom )
	{
		CPvPGameMode* pMode = pRoom->GetPvPGameMode();
		return ( pMode && pMode->bIsOccupationMode() ) ? pMode->GetOccupationSystem() : NULL;
	}

	CPvPOccupationPoint* FindCapturePoint( CDNGameRoom* pRoom, int nAreaID )
	{
		CPvPOccupactionSystem* pSystem = GetCaptureSystem( pRoom );
		if( !pSystem || nAreaID <= 0 )
			return NULL;
		const std::list<CPvPOccupationPoint*>& listPoint = pSystem->GetOccupationPointList();
		for( std::list<CPvPOccupationPoint*>::const_iterator it = listPoint.begin(); it != listPoint.end(); ++it )
		{
			if( *it && ( *it )->GetID() == nAreaID )
				return *it;
		}
		return NULL;
	}
}

float CDnAIBotController::PvPRand01()
{
	m_PvP.uSeed = m_PvP.uSeed * 1664525U + 1013904223U;
	return (float)( ( m_PvP.uSeed >> 8 ) & 0xFFFF ) / 65535.f;
}

// Called whenever the bot becomes able to fight: match start, next round and revival.
void CDnAIBotController::ResetPvPState( LOCAL_TIME LocalTime )
{
	m_PvP = PvPState();
	m_PvP.bActive = true;
	m_PvP.uSeed = (unsigned int)LocalTime ^ ( m_pActor->GetUniqueID() * 2654435761U );

	m_LastScan = ArenaScanResult();
	m_eEncounterMode = Mode_Dungeon;
	m_hTargetActor.Identity();
	m_hForcedAssistTarget.Identity();
	m_nPendingCastSkillID = 0;
	m_vecWaypoints.clear();
	m_nCurWaypoint = 0;
	m_fRepathTimer = 0.f;
	m_eMoveState = MoveState_None;
	m_bBlockedByObstacle = false;
	m_fStuckAccumTime = 0.f;
	m_vStuckCheckPos = *m_pActor->GetPosition();
	m_fScanTimer = 0.f;
	m_fDecisionTimer = 0.f;
	m_fDodgeCooldown = 0.f;
	m_fRecoveryCooldown = 0.f;
	m_fBuffCheckTimer = 0.2f + PvPRand01() * 0.8f;
	m_fSkillDelayTimer = 0.15f + PvPRand01() * 0.45f;
	m_nBasicComboStep = 0;

	// Skills are measured with the action set of the current body
	const int nCurSkinID = m_pActor->GetSwapSingleSkinActorID();
	const int nCurMutID = m_pActor->GetMonsterMutationTableID();
	if( m_PvPMemory.nLastTransformSkinID != nCurSkinID || m_PvPMemory.nLastMutationID != nCurMutID )
	{
		m_PvPMemory.nLastTransformSkinID = nCurSkinID;
		m_PvPMemory.nLastMutationID = nCurMutID;
		m_mapSkillProfiles.clear();
	}

	if( !m_PvPMemory.bStyleChosen )
	{
		// Aggressive, balanced or defensive
		static const float s_fPause[3] = { 0.75f, 1.f, 1.3f };
		static const float s_fRange[3] = { 0.f, 15.f, 60.f };
		const int nStyle = (int)( PvPRand01() * 2.99f );
		m_PvPMemory.bStyleChosen = true;
		m_PvPMemory.fPauseScale = s_fPause[nStyle];
		m_PvPMemory.fExtraRange = s_fRange[nStyle];
	}
}

// Pressure and the outcome of the last own skill
void CDnAIBotController::UpdatePvPMemory( float fDelta )
{
	int nClose = 0;
	const EtVector3 vMyPos = *m_pActor->GetPosition();
	CDNGameRoom* pRoom = m_pActor->GetGameRoom();
	CPvPAllKillMode* pDuel = GetDuelMode( pRoom );
	for( UINT i = 0; i < pRoom->GetUserCount(); ++i )
	{
		CDNUserSession* pSession = pRoom->GetUserData( i );
		if( !pSession || !pSession->GetActorHandle() )
			continue;
		CDnPlayerActor* pEnemy = static_cast<CDnPlayerActor*>( pSession->GetActorHandle().GetPointer() );
		if( IsLivingPlayerEnemy( pEnemy, m_pActor->GetTeam(), pDuel ) && XZDist( vMyPos, *pEnemy->GetPosition() ) < 350.f )
			++nClose;
	}
	m_PvPMemory.fPressure = Irine::Modules::BotStrategyUtil::StepPvPPressure(
		m_PvPMemory.fPressure, m_PvPMemory.fPendingLoss, HpRatio( m_pActor ), nClose, fDelta );
	m_PvPMemory.fPendingLoss = 0.f;
	m_PvPMemory.fSinceHitSec += fDelta;

	if( m_PvPMemory.nCastSkillID > 0 )
	{
		m_PvPMemory.fCastTimer -= fDelta;
		if( m_PvPMemory.fCastTimer <= 0.f )
			ResolvePvPCast( false, false );
	}
}

void CDnAIBotController::ResolvePvPCast( bool bHit, bool bCountered )
{
	float& fTrust = m_PvPMemory.mapSkillTrust[m_PvPMemory.nCastSkillID];
	fTrust = ClampF( fTrust + ( bHit ? 0.25f : ( bCountered ? -0.45f : -0.30f ) ), -1.f, 1.f );
	m_PvPMemory.nCastSkillID = 0;
}

// Remembers an attack and returns how often it occurs among the opponent's latest ones
int CDnAIBotController::NotePvPHabit( DWORD dwEnemyUID, int nActionIndex )
{
	std::vector<int>& vecHabit = m_PvPMemory.mapHabits[dwEnemyUID];
	vecHabit.push_back( nActionIndex );
	if( vecHabit.size() > HABIT_LENGTH )
		vecHabit.erase( vecHabit.begin() );
	int nRepeats = 0;
	for( size_t i = 0; i < vecHabit.size(); ++i )
	{
		if( vecHabit[i] == nActionIndex )
			++nRepeats;
	}
	return nRepeats;
}

// Pressure spoils the execution of a decision, never the decision itself
bool CDnAIBotController::PvPExecutionSlips()
{
	return PvPRand01() < m_PvPMemory.fPressure * 0.30f;
}

void CDnAIBotController::LogPvPMatch()
{
	if( m_PvPMemory.bLogged )
		return;
	m_PvPMemory.bLogged = true;
	CDNGameRoom* pRoom = m_pActor->GetGameRoom();
	CDNUserSession* pSession = m_pActor->GetUserSession();
	const float fWorst = CPvPRoomBoard::Get().GetWorstComboLoss( pRoom->GetRoomID(), m_pActor->GetUniqueID(), timeGetTime() );
	g_Log.Log( LogType::_NORMAL, pSession->GetWorldSetID(), pSession->GetAccountDBID(), pSession->GetCharacterDBID(), pSession->GetSessionID(),
		L"[AIBot] PvPResult Bot=%s Team=%d Damage=%d Dodges=%d Punishes=%d Captures=%d WorstComboTaken=%d%% Pause=%.2f\n",
		m_pActor->GetName(), m_pActor->GetTeam(), (int)m_PvPMemory.nDamageDealt, m_PvPMemory.nDodges, m_PvPMemory.nPunishes, m_PvPMemory.nCaptures,
		(int)( fWorst * 100.f + 0.5f ), m_PvPMemory.fPauseScale );

	// The first bot also reports the real players: how much the bots took from them in one combo
	for( UINT i = 0; m_nBotSlotIndex == 0 && i < pRoom->GetUserCount(); ++i )
	{
		CDNUserSession* pOther = pRoom->GetUserData( i );
		if( !pOther || pOther->bIsAIBot() || !pOther->GetActorHandle() )
			continue;
		g_Log.Log( LogType::_NORMAL, pSession->GetWorldSetID(), pSession->GetAccountDBID(), pSession->GetCharacterDBID(), pSession->GetSessionID(),
			L"[AIBot] PvPResult Player=%s WorstComboTaken=%d%%\n", pOther->GetActorHandle()->GetName(),
			(int)( CPvPRoomBoard::Get().GetWorstComboLoss( pRoom->GetRoomID(), pOther->GetActorHandle()->GetUniqueID(), timeGetTime() ) * 100.f + 0.5f ) );
	}
}

void CDnAIBotController::ProcessPvP( LOCAL_TIME LocalTime, float fDelta )
{
	CPvPGameMode* pMode = m_pActor->GetGameRoom()->GetPvPGameMode();
	CPvPAllKillMode* pDuel = GetDuelMode( m_pActor->GetGameRoom() );
	const bool bMyTurn = !pDuel || ( pDuel->bIsActiveActor( m_pActor->GetActorHandle() ) && !m_pActor->IsAppliedThisStateBlow( STATE_BLOW::BLOW_230 ) );
	const bool bCanFight = pMode && pMode->bIsPlaying() && bMyTurn &&
		!m_pActor->IsAppliedThisStateBlow( STATE_BLOW::BLOW_070 ) &&
		!m_pActor->IsAppliedThisStateBlow( STATE_BLOW::BLOW_071 );
	if( !bCanFight )
	{
		// Countdown, end of a round, watching a duel, or locked by a state effect
		EndPvPCapture( true );
		if( m_eMoveState == MoveState_Moving )
			SendStopPacket();
		if( !pMode || !pMode->bIsPlaying() || !bMyTurn )
			m_PvP.bActive = false;
		// The base class flag marks the end of the match, not just of a round
		if( pMode && pMode->CPvPGameMode::bIsFinishFlag() )
			LogPvPMatch();
		return;
	}
	// Wait one tick while a pending RefreshTransformMode() finishes swapping skin, actions and skills
	if( m_pActor->IsTransformMode() != m_pActor->IsSwapSingleSkin() )
	{
		if( m_eMoveState == MoveState_Moving )
			SendStopPacket();
		return;
	}
	if( !m_PvP.bActive ||
		m_PvPMemory.nLastTransformSkinID != m_pActor->GetSwapSingleSkinActorID() ||
		m_PvPMemory.nLastMutationID != m_pActor->GetMonsterMutationTableID() )
	{
		ResetPvPState( LocalTime );
	}

	const float fReaction = (float)Irine::Modules::BotStrategyUtil::ResolvePvPTuning(
		Irine::Modules::PlayerBotsModule::GetActiveConfig() ).reactionMs / 1000.f;

	m_PvP.fFeintTimer = ( m_PvP.fFeintTimer > fDelta ) ? ( m_PvP.fFeintTimer - fDelta ) : 0.f;
	m_PvP.fFeintCooldown = ( m_PvP.fFeintCooldown > fDelta ) ? ( m_PvP.fFeintCooldown - fDelta ) : 0.f;
	m_PvP.fEvadeTimer = ( m_PvP.fEvadeTimer > fDelta ) ? ( m_PvP.fEvadeTimer - fDelta ) : 0.f;
	m_PvP.fNeutralTimer = ( m_PvP.fNeutralTimer > fDelta ) ? ( m_PvP.fNeutralTimer - fDelta ) : 0.f;
	m_PvP.fSupportTimer = ( m_PvP.fSupportTimer > fDelta ) ? ( m_PvP.fSupportTimer - fDelta ) : 0.f;

	UpdatePvPMemory( fDelta );
	UpdatePvPReads( fDelta );

	// 1. Hit reactions. Air and ground recovery needs a moment to react and does not always work out.
	if( IsHelplessState( m_pActor ) )
	{
		CancelSprintPassiveIfActive( false );
		EndPvPCapture( true );
		if( m_eMoveState == MoveState_Moving )
			m_eMoveState = MoveState_Stopped;
		if( m_PvP.fDisabledSec <= 0.f )
		{
			const int nDodge = Irine::Modules::BotStrategyUtil::ResolvePvPTuning(
				Irine::Modules::PlayerBotsModule::GetActiveConfig() ).dodgeChancePercent;
			m_PvP.bWillRecover = PvPRand01() * 100.f < (float)nDodge + 20.f;
		}
		m_PvP.fDisabledSec += fDelta;
		if( ( m_pActor->IsAir() || m_pActor->IsDown() ) && m_fRecoveryCooldown <= 0.f )
		{
			const float fNotice = ClampF( fReaction * 0.6f, (float)Irine::Modules::PVP_MIN_REACTION_MS / 1000.f, 10.f );
			const float fWait = m_PvP.bWillRecover ? fNotice : fNotice + 1.2f;
			if( m_PvP.fDisabledSec >= fWait && TryHandleHitRecovery() )
				m_fRecoveryCooldown = 0.65f;
		}
		return;
	}
	m_PvP.fDisabledSec = 0.f;

	// 2. Look around
	if( m_fScanTimer <= 0.f )
	{
		ScanPvPArena( LocalTime );
		m_fScanTimer = 0.10f + PvPRand01() * 0.05f;
	}
	if( !m_pActor->IsBattleMode() )
		ToggleBattleState( true );
	if( ContinuePvPCapture( fDelta, fReaction ) )
		return;

	// 3. Committed to a skill: only its own follow-ups are possible, exactly as for a player
	if( m_pActor->IsProcessSkill() )
	{
		// Safety net: never stay trapped in a self-looping social emote action (e.g. Ghoul Social_Dance)
		const char* szProcAct = m_pActor->GetCurrentAction();
		if( szProcAct && strncmp( szProcAct, "Social_", 7 ) == 0 )
		{
			m_pActor->CancelUsingSkill();
			m_pActor->CmdAction( "Stand", 0, 3.f );
			SendActionPacket( "Stand", 0, 3.f, false );
			return;
		}
		const bool bMayChain = !m_hTargetActor || CPvPRoomBoard::Get().CanAttack( m_pActor->GetGameRoom()->GetRoomID(),
			m_hTargetActor->GetUniqueID(), HpRatio( m_hTargetActor.GetPointer() ), timeGetTime(),
			Irine::Modules::BotStrategyUtil::ResolvePvPTuning( Irine::Modules::PlayerBotsModule::GetActiveConfig() ), NULL );
		if( bMayChain && m_fComboChainTimer <= 0.f && TrySkillChainFollowUp() )
			m_fComboChainTimer = 0.22f;
		else if( m_hTargetActor && !m_hTargetActor->IsDie() )
		{
			m_vAimPos = ComputeTargetAimPoint( m_hTargetActor.GetPointer(), true );
			DnSkillHandle hProcSkill = m_pActor->GetProcessSkill();
			if( hProcSkill && hProcSkill->GetProcessor( IDnSkillProcessor::PARTIAL_PLAY_ANI ) )
				FacePosition( m_vAimPos );	// Steer moving partial-play skills (e.g. Ghoul self-explosion rush)
		}
		return;
	}

	// Ghoul Stand_1 idle animation tags STE_State=Attack in ghoul_player.act; treat it as idle so the bot never stalls
	const char* szCurAct = m_pActor->GetCurrentAction();
	const bool bGhoulIdleStand = m_pActor->IsTransformMode() && szCurAct && strcmp( szCurAct, "Stand_1" ) == 0;

	// 4. Defence first. Basic attacks may be cancelled into a tumble.
	if( TryPvPEvade( LocalTime ) )
		return;
	if( m_pActor->IsAttack() && !bGhoulIdleStand )
		return;
	if( TryStartPvPCapture( LocalTime ) )
		return;

	// 5. Attack, heal or buff
	if( m_fSkillDelayTimer <= 0.f && m_fDecisionTimer <= 0.f && ( m_pActor->IsStay() || m_pActor->IsMove() || bGhoulIdleStand ) )
	{
		m_fDecisionTimer = 0.06f + PvPRand01() * 0.05f;
		if( UpdatePvPDecision( LocalTime ) )
			return;
	}

	// 6. Footwork
	bool bWantsToMove = false;
	UpdatePvPMovement( LocalTime, fDelta, bWantsToMove );
	UpdateStuckDetection( bWantsToMove, fDelta );
}

// Follows the current action of every enemy player and rolls once per action whether this bot reads it.
void CDnAIBotController::UpdatePvPReads( float fDelta )
{
	const Irine::Modules::PvPBotTuning tuning = Irine::Modules::BotStrategyUtil::ResolvePvPTuning(
		Irine::Modules::PlayerBotsModule::GetActiveConfig() );
	CDNGameRoom* pRoom = m_pActor->GetGameRoom();
	const int nMyTeam = m_pActor->GetTeam();
	CPvPAllKillMode* pDuel = GetDuelMode( pRoom );
	std::set<DWORD> setAlive;

	for( UINT i = 0; i < pRoom->GetUserCount(); ++i )
	{
		CDNUserSession* pSession = pRoom->GetUserData( i );
		if( !pSession || !pSession->GetActorHandle() )
			continue;
		CDnPlayerActor* pEnemy = static_cast<CDnPlayerActor*>( pSession->GetActorHandle().GetPointer() );
		if( !IsLivingPlayerEnemy( pEnemy, nMyTeam, pDuel ) )
			continue;

		setAlive.insert( pEnemy->GetUniqueID() );
		PvPEnemyRead& read = m_PvP.mapReads[pEnemy->GetUniqueID()];
		const int nActionIndex = pEnemy->GetCurrentActionIndex();
		const float fFrame = pEnemy->GetCurFrame();
		const bool bNewAction = nActionIndex != read.nActionIndex || fFrame + 2.f < read.fLastFrame;
		if( bNewAction )
		{
			// The next step of a combo that is already being watched is easier to anticipate
			const bool bContinued = read.bAttacking || read.bRecovering;
			read.nActionIndex = nActionIndex;
			read.fSeenSec = 0.f;
			read.fReactSec = (float)Irine::Modules::BotStrategyUtil::ComputePvPReactionMs( tuning.reactionMs, PvPRand01(), bContinued ? 0.6f : 1.f ) / 1000.f;
			read.bWillDodge = false;
			read.bWillPunish = false;
			read.bSpendTumble = PvPRand01() < 0.55f;
		}
		read.fSeenSec += fDelta;
		read.fLastFrame = fFrame;
		read.fSinceTumbleSec += fDelta;

		read.bAttacking = false;
		read.bRecovering = false;
		read.fRecoverSec = 0.f;
		const bool bWasHelpless = read.bHelpless;
		read.bHelpless = IsHelplessState( pEnemy );
		read.Threat = BossThreatInfo();
		CPvPRoomBoard::Get().Observe( pRoom->GetRoomID(), pEnemy->GetUniqueID(), HpRatio( pEnemy ), read.bHelpless,
			timeGetTime(), 1000 + (DWORD)( PvPRand01() * 500.f ), tuning );
		if( read.bHelpless )
		{
			// The bot expects the result of its own hit; anything else has to be noticed first
			if( !bWasHelpless )
			{
				const bool bOwnHit = m_PvPMemory.fSinceHitSec < 0.3f && m_PvPMemory.dwLastHitUID == pEnemy->GetUniqueID();
				read.fHelplessSec = 0.f;
				read.fHelplessReactSec = bOwnHit ? 0.f :
					(float)Irine::Modules::BotStrategyUtil::ComputePvPReactionMs( tuning.reactionMs, PvPRand01(), 1.f ) / 1000.f;
			}
			read.fHelplessSec += fDelta;
		}
		read.fIdleSec = read.bHelpless ? 0.f : read.fIdleSec + fDelta;
		if( read.bHelpless || nActionIndex < 0 )
			continue;

		CDnActionBase::ActionElementStruct* pElem = pEnemy->GetElement( nActionIndex );
		if( !pElem )
			continue;
		if( bNewAction && strncmp( pElem->szName.c_str(), "Tumble", 6 ) == 0 )
			read.fSinceTumbleSec = 0.f;
		if( !IsCombatActionName( pElem->szName.c_str() ) )
			continue;

		float fFPS = pEnemy->CDnActionBase::GetFPS();
		if( fFPS < 1.f ) fFPS = 60.f;
		read.bAttacking = HasSignalAhead( pElem, STE_Hit, fFrame ) || HasSignalAhead( pElem, STE_Projectile, fFrame );
		if( !read.bAttacking && !pElem->szNextActionName.empty() && pElem->szNextActionName != pElem->szName )
			read.bAttacking = HasAttackSignal( pEnemy->GetElement( pElem->szNextActionName.c_str() ) );
		if( !read.bAttacking && ( HasAttackSignal( pElem ) || pEnemy->IsProcessSkill() ) )
		{
			read.fRecoverSec = ( (float)pElem->dwLength - fFrame ) / fFPS;
			read.bRecovering = read.fRecoverSec > 0.f;
		}
		if( read.bAttacking || read.bRecovering )
			read.fIdleSec = 0.f;
		if( bNewAction && ( read.bAttacking || read.bRecovering ) )
		{
			// An opponent who keeps using the same attack becomes easier to read
			const int nBonus = read.bAttacking ? Irine::Modules::BotStrategyUtil::ComputePvPHabitBonus( NotePvPHabit( pEnemy->GetUniqueID(), nActionIndex ) ) : 0;
			const int nDodge = tuning.dodgeChancePercent > 0 ? tuning.dodgeChancePercent + nBonus : 0;
			const int nPunish = tuning.punishChancePercent > 0 ? tuning.punishChancePercent + nBonus : 0;
			read.bWillDodge = PvPRand01() * 100.f < ClampF( (float)nDodge, 0.f, ( tuning.dodgeChancePercent > 90 ) ? 100.f : 90.f );
			read.bWillPunish = PvPRand01() * 100.f < ClampF( (float)nPunish, 0.f, ( tuning.punishChancePercent > 90 ) ? 100.f : 90.f );
		}
		AnalyzePvPThreat( pEnemy, read );
	}

	for( std::map<DWORD, PvPEnemyRead>::iterator it = m_PvP.mapReads.begin(); it != m_PvP.mapReads.end(); )
	{
		if( setAlive.count( it->first ) ) ++it;
		else m_PvP.mapReads.erase( it++ );
	}
}

// Finds the next hit of the enemy's current action that would land on this bot.
void CDnAIBotController::AnalyzePvPThreat( CDnPlayerActor* pEnemy, PvPEnemyRead& read ) const
{
	CDnActionBase::ActionElementStruct* pElem = pEnemy->GetElement( pEnemy->GetCurrentActionIndex() );
	if( !pElem )
		return;

	const float fFrame = pEnemy->GetCurFrame();
	float fFPS = pEnemy->CDnActionBase::GetFPS();
	if( fFPS < 1.f ) fFPS = 60.f;

	const EtVector3 vMyPos = *m_pActor->GetPosition();
	const EtVector3 vEnemyPos = *pEnemy->GetPosition();
	const float fMyRadius = GetActorEffectiveRadius( m_pActor );
	const EtVector3 vFwd = FlatDir( EtVector3( 0.f, 0.f, 0.f ), pEnemy->GetMatEx()->m_vZAxis );
	const EtVector3 vRight = FlatDir( EtVector3( 0.f, 0.f, 0.f ), pEnemy->GetMatEx()->m_vXAxis );
	const float fWeaponLength = ( pEnemy->GetWeapon( 0 ) && pEnemy->GetWeapon( 0 )->GetWeaponLength() > 0 )
		? (float)pEnemy->GetWeapon( 0 )->GetWeaponLength() : 0.f;

	// Forward travel that is still to come makes a dash attack reach further
	float fDash = 0.f;
	std::map<int, std::vector<CEtActionSignal*>>::iterator itVel = pElem->MapSearch.find( STE_VelocityAccel );
	if( itVel != pElem->MapSearch.end() )
	{
		for( size_t i = 0; i < itVel->second.size(); ++i )
		{
			CEtActionSignal* pSig = itVel->second[i];
			VelocityAccelStruct* pVel = pSig ? static_cast<VelocityAccelStruct*>( pSig->GetData() ) : NULL;
			if( !pVel || !pVel->vVelocity || (float)pSig->GetEndFrame() < fFrame || pVel->vVelocity->z <= 0.f )
				continue;
			const float fDuration = ClampF( ( (float)pSig->GetEndFrame() - (float)pSig->GetStartFrame() ) / fFPS, 0.05f, 0.85f );
			fDash += pVel->vVelocity->z * fDuration * 0.65f;
		}
		fDash = ClampF( fDash, 0.f, 340.f );
	}

	BossThreatInfo& threat = read.Threat;
	std::map<int, std::vector<CEtActionSignal*>>::iterator itHit = pElem->MapSearch.find( STE_Hit );
	if( itHit != pElem->MapSearch.end() )
	{
		for( size_t i = 0; i < itHit->second.size(); ++i )
		{
			CEtActionSignal* pSig = itHit->second[i];
			HitStruct* pHit = pSig ? static_cast<HitStruct*>( pSig->GetData() ) : NULL;
			if( !pHit || pHit->nTargetType == 1 || (float)pSig->GetEndFrame() < fFrame )
				continue;
			const float fTime = ClampF( ( (float)pSig->GetStartFrame() - fFrame ) / fFPS, 0.f, 10.f );
			if( fTime > 1.5f || ( threat.bBotCurrentlyInDanger && fTime >= threat.fTimeToImpact ) )
				continue;

			EtVector3 vOrigin = vEnemyPos;
			if( pHit->vOffset )
				vOrigin += vRight * pHit->vOffset->x + vFwd * pHit->vOffset->z;
			const float fDist = ClampF( XZDist( vOrigin, vMyPos ) - fMyRadius, 0.f, 100000.f );
			const float fReach = pHit->fDistanceMax + ( pHit->bIncludeWeaponLength ? fWeaponLength : 0.f ) + fDash + 25.f;
			const bool bCone = pHit->fAngle > 1.f && pHit->fAngle < 320.f;
			if( fDist > fReach || ( pHit->fDistanceMin > 30.f && fDist < pHit->fDistanceMin - 25.f ) )
				continue;
			if( bCone && fDist > 20.f &&
				AngleDeg( RotateFlatDeg( vFwd, pHit->fCenterAngle ), FlatDir( vOrigin, vMyPos ) ) > pHit->fAngle * 0.5f + 20.f )
				continue;

			if( pHit->fHeightMax > 0.f && pHit->fHeightMax <= 95.f && pHit->fHeightMin <= 40.f && fReach >= 210.f )
				threat.eKind = Threat_StompJump;
			else if( pHit->fDistanceMin >= 145.f )
				threat.eKind = Threat_DonutOuter;
			else
				threat.eKind = ( bCone && pHit->fAngle <= 165.f ) ? Threat_FrontalCleave : Threat_PointBlankAoE;
			threat.hBoss = pEnemy->GetActorHandle();
			threat.vBossPos = vEnemyPos;
			threat.vBossForward = vFwd;
			threat.vHitOrigin = vOrigin;
			threat.fTimeToImpact = fTime;
			threat.fSafeMinDist = pHit->fDistanceMin;
			threat.fSafeMaxDist = fReach + fMyRadius + 30.f;
			threat.bBotCurrentlyInDanger = true;
		}
	}

	std::map<int, std::vector<CEtActionSignal*>>::iterator itProj = pElem->MapSearch.find( STE_Projectile );
	if( itProj != pElem->MapSearch.end() )
	{
		const float fDist = XZDist( vEnemyPos, vMyPos );
		const bool bFacingMe = AngleDeg( vFwd, FlatDir( vEnemyPos, vMyPos ) ) <= ( fDist < 250.f ? 40.f : 20.f );
		for( size_t i = 0; bFacingMe && i < itProj->second.size(); ++i )
		{
			CEtActionSignal* pSig = itProj->second[i];
			ProjectileStruct* pProj = pSig ? static_cast<ProjectileStruct*>( pSig->GetData() ) : NULL;
			if( !pProj )
				continue;
			const bool bFlying = pProj->fSpeed > 15.f;
			if( bFlying && pProj->nValidTime > 0 && fDist > pProj->fSpeed * (float)pProj->nValidTime / 1000.f + 120.f )
				continue;
			if( !bFlying && fDist > 600.f )
				continue;
			// Counts down through the flight, so a shot that has just left is still dodged on arrival
			const float fTime = ( (float)pSig->GetStartFrame() - fFrame ) / fFPS + ( bFlying ? fDist / pProj->fSpeed : 0.25f );
			if( fTime < 0.f || fTime > 1.5f || ( threat.bBotCurrentlyInDanger && fTime >= threat.fTimeToImpact ) )
				continue;
			threat.eKind = Threat_Projectile;
			threat.hBoss = pEnemy->GetActorHandle();
			threat.vBossPos = vEnemyPos;
			threat.vBossForward = FlatDir( vEnemyPos, vMyPos );
			threat.vHitOrigin = vEnemyPos;
			threat.fTimeToImpact = fTime;
			threat.fSafeMinDist = 0.f;
			threat.fSafeMaxDist = 0.f;
			threat.bBotCurrentlyInDanger = true;
		}
	}
}

const CDnAIBotController::PvPEnemyRead* CDnAIBotController::FindPvPRead( DnActorHandle hEnemy ) const
{
	if( !hEnemy )
		return NULL;
	std::map<DWORD, PvPEnemyRead>::const_iterator it = m_PvP.mapReads.find( hEnemy->GetUniqueID() );
	return ( it != m_PvP.mapReads.end() ) ? &it->second : NULL;
}

CDnAIBotController::PvPOpportunity CDnAIBotController::GetPvPOpportunity( const PvPEnemyRead* pRead ) const
{
	if( !pRead )
		return PvPOpp_Neutral;
	if( pRead->bHelpless )
		return ( pRead->fHelplessSec >= pRead->fHelplessReactSec ) ? PvPOpp_Combo : PvPOpp_Neutral;
	if( pRead->fSeenSec < pRead->fReactSec )
		return PvPOpp_Neutral;
	if( pRead->bAttacking && pRead->bWillDodge )
		return PvPOpp_Danger;
	if( pRead->bRecovering && pRead->bWillPunish && pRead->fRecoverSec > 0.15f )
		return PvPOpp_Punish;
	return PvPOpp_Neutral;
}

// Team state and target choice
void CDnAIBotController::ScanPvPArena( LOCAL_TIME LocalTime )
{
	CDNGameRoom* pRoom = m_pActor->GetGameRoom();
	const EtVector3 vMyPos = *m_pActor->GetPosition();
	const int nMyTeam = m_pActor->GetTeam();
	const DWORD dwNow = timeGetTime();
	CPvPGameMode* pMode = pRoom->GetPvPGameMode();
	CPvPAllKillMode* pDuel = GetDuelMode( pRoom );
	CPvPCaptainMode* pCaptainMode = pMode->bIsCaptainMode() ? static_cast<CPvPCaptainMode*>( pMode ) : NULL;

	m_PvP.bCaptain = pCaptainMode && pCaptainMode->bIsCaptain( m_pActor->GetActorHandle() );
	m_PvP.bGhoul = pMode->bIsZombieMode() && m_pActor->IsTransformMode();
	m_PvP.bKite = pMode->bIsZombieMode() && !m_PvP.bGhoul;
	m_PvP.vFlee = EtVector3( 0.f, 0.f, 0.f );
	m_PvP.nFleeFrom = 0;
	m_PvP.fNearestEnemy = 100000.f;

	ArenaScanResult res;
	res.bHasAnyEnemy = true;	// Keeps the shared steering code from starting a travel sprint
	res.fMyHpRatio = HpRatio( m_pActor );
	res.fMyManaRatio = ( m_pActor->GetMaxSP() > 0 ) ? ClampF( (float)m_pActor->GetSP() / (float)m_pActor->GetMaxSP(), 0.f, 1.f ) : 1.f;
	res.bSelfInCriticalHp = res.fMyHpRatio < 0.30f;

	std::vector<CDnPlayerActor*> vecAllies;
	std::vector<CDnPlayerActor*> vecEnemies;
	float fNearestAlly = FLT_MAX;
	CDnPlayerActor* pMyCaptain = NULL;
	m_PvP.hAlly.Identity();
	for( UINT i = 0; i < pRoom->GetUserCount(); ++i )
	{
		CDNUserSession* pSession = pRoom->GetUserData( i );
		if( !pSession || !pSession->GetActorHandle() )
			continue;
		CDnPlayerActor* pPlayer = static_cast<CDnPlayerActor*>( pSession->GetActorHandle().GetPointer() );
		if( IsLivingPlayerEnemy( pPlayer, nMyTeam, pDuel ) )
		{
			vecEnemies.push_back( pPlayer );
			const float fEnemyDist = XZDist( vMyPos, *pPlayer->GetPosition() );
			if( fEnemyDist < m_PvP.fNearestEnemy )
				m_PvP.fNearestEnemy = fEnemyDist;
			if( m_PvP.bKite && fEnemyDist < 320.f )
			{
				m_PvP.vFlee += FlatDir( *pPlayer->GetPosition(), vMyPos ) * ( 1.1f - fEnemyDist / 320.f );
				++m_PvP.nFleeFrom;
			}
			continue;
		}
		if( pPlayer->GetTeam() != nMyTeam || pPlayer->IsDie() || ( pDuel && pPlayer != m_pActor ) )
			continue;

		vecAllies.push_back( pPlayer );
		if( pCaptainMode && pPlayer != m_pActor && pCaptainMode->bIsCaptain( pPlayer->GetActorHandle() ) )
			pMyCaptain = pPlayer;
		if( !pSession->bIsAIBot() && !res.hHumanLeader )
			res.hHumanLeader = pPlayer->GetActorHandle();
		const float fRatio = HpRatio( pPlayer );
		if( !res.hLowestHpAlly || fRatio < res.fLowestHpRatio )
		{
			res.hLowestHpAlly = pPlayer->GetActorHandle();
			res.fLowestHpRatio = fRatio;
		}
		if( !res.hDebuffedAlly && IsHarmfulDebuffPresent( pPlayer ) )
			res.hDebuffedAlly = pPlayer->GetActorHandle();
		const float fDist = XZDist( vMyPos, *pPlayer->GetPosition() );
		if( pPlayer != m_pActor && fDist < fNearestAlly )
		{
			fNearestAlly = fDist;
			m_PvP.hAlly = pPlayer->GetActorHandle();
		}
	}

	// Every third bot stays around its captain
	const bool bGuard = pMyCaptain && ( m_nBotSlotIndex % 3 ) == 0;
	if( bGuard )
		m_PvP.hAlly = pMyCaptain->GetActorHandle();

	ChoosePvPGoal();
	DWORD dwCapturingUID = 0;
	if( CPvPOccupationPoint* pPoint = FindCapturePoint( pRoom, m_PvP.nGoalArea ) )
	{
		PvPCommon::OccupationStateInfo info;
		memset( &info, 0, sizeof( info ) );
		pPoint->GetPointState( info );
		if( info.nOccupationState & PvPCommon::OccupationState::Try )
			dwCapturingUID = info.nTryUniqueID;
	}

	DnActorHandle hBest;
	float fBest = -FLT_MAX;
	for( size_t i = 0; i < vecEnemies.size(); ++i )
	{
		CDnPlayerActor* pEnemy = vecEnemies[i];
		DnActorHandle hEnemy = pEnemy->GetActorHandle();
		const EtVector3 vEnemyPos = *pEnemy->GetPosition();
		const float fDist = XZDist( vMyPos, vEnemyPos );
		++res.nAliveEnemyCount;

		float fScore = 1000.f - fDist * 0.55f;
		fScore += ( 1.f - HpRatio( pEnemy ) ) * 420.f;
		if( AIBot::GetJobRole( (BYTE)pEnemy->GetJobClassID() ) == AIBot::RoleType::Healer )
			fScore += 110.f;
		if( hEnemy == m_hTargetActor )
			fScore += 170.f;
		if( hEnemy == m_PvP.hLastAttacker && dwNow - m_PvP.dwLastAttackedTick < 2500 )
			fScore += 130.f;
		if( IsProtected( pEnemy ) )
			fScore -= 900.f;
		if( IsHelplessState( pEnemy ) )
			fScore += 120.f;
		if( pCaptainMode && pCaptainMode->bIsCaptain( hEnemy ) )
			fScore += 240.f;
		if( bGuard )
			fScore -= XZDist( vEnemyPos, *pMyCaptain->GetPosition() ) * 0.35f;
		if( m_PvP.nGoalArea > 0 && XZDist( vEnemyPos, m_PvP.vGoal ) < 420.f )
			fScore += 150.f;
		if( dwCapturingUID != 0 && dwCapturingUID == pEnemy->GetUniqueID() )
			fScore += 450.f;

		// Spread out over the enemy team
		fScore -= 130.f * (float)CPvPRoomBoard::Get().CountOtherClaims( pRoom->GetRoomID(), m_pActor->GetUniqueID(), pEnemy->GetUniqueID(), dwNow );

		bool bIsolated = vecEnemies.size() > 1;
		for( size_t k = 0; k < vecEnemies.size(); ++k )
		{
			if( k != i && XZDist( vEnemyPos, *vecEnemies[k]->GetPosition() ) < 450.f )
				bIsolated = false;
		}
		if( bIsolated )
			fScore += 90.f;

		// Help a teammate who is being attacked, most of all one who is low
		const PvPEnemyRead* pRead = FindPvPRead( hEnemy );
		for( size_t k = 0; pRead && pRead->bAttacking && k < vecAllies.size(); ++k )
		{
			if( vecAllies[k] == m_pActor || XZDist( vEnemyPos, *vecAllies[k]->GetPosition() ) > 350.f )
				continue;
			if( AngleDeg( FlatDir( EtVector3( 0.f, 0.f, 0.f ), pEnemy->GetMatEx()->m_vZAxis ), FlatDir( vEnemyPos, *vecAllies[k]->GetPosition() ) ) < 50.f )
				fScore += ( 90.f + ( 1.f - HpRatio( vecAllies[k] ) ) * 160.f ) * ( ( vecAllies[k] == pMyCaptain ) ? 2.f : 1.f );
		}

		if( fScore > fBest )
		{
			fBest = fScore;
			hBest = hEnemy;
		}
	}

	// Enemy summons only matter when one stands close and no player does
	if( !hBest || XZDist( vMyPos, *hBest->GetPosition() ) > 700.f )
	{
		DNVector(DnActorHandle) vecNear;
		EtVector3 vCenter = vMyPos;
		CDnActor::ScanActor( m_pActor->GetRoom(), vCenter, 350.f, vecNear );
		float fNearest = FLT_MAX;
		for( size_t i = 0; i < vecNear.size(); ++i )
		{
			if( !vecNear[i] || !IsHittableEnemy( vecNear[i].GetPointer(), m_pActor->GetActorHandle(), nMyTeam, LocalTime ) )
				continue;
			const float fDist = XZDist( vMyPos, *vecNear[i]->GetPosition() );
			if( fDist < fNearest )
			{
				fNearest = fDist;
				hBest = vecNear[i];
			}
		}
	}

	if( hBest )
	{
		PathObstacle obstacle;
		res.bTargetHasLOS = !CheckSegmentObstacle( vMyPos, *hBest->GetPosition(), 10.f, true, LocalTime, obstacle );
		res.hBestEnemy = hBest;
		for( size_t i = 0; i < vecEnemies.size(); ++i )
		{
			if( XZDist( *hBest->GetPosition(), *vecEnemies[i]->GetPosition() ) < 220.f )
				++res.nEnemiesNearTarget;
		}
	}
	if( hBest != m_hTargetActor )
		m_nBasicComboStep = 0;
	m_hTargetActor = hBest;
	m_LastScan = res;
	m_PvP.bHoldOuter = false;
	// A distant opponent is not worth leaving the capture point for, unless it is shooting at this bot
	m_PvP.bIgnoreTarget = m_PvP.nGoalArea > 0 && hBest && XZDist( vMyPos, *hBest->GetPosition() ) > 420.f &&
		XZDist( *hBest->GetPosition(), m_PvP.vGoal ) > 420.f &&
		!( hBest == m_PvP.hLastAttacker && dwNow - m_PvP.dwLastAttackedTick < 2500 );
	if( hBest && !m_PvP.bIgnoreTarget )
	{
		const int nBefore = CPvPRoomBoard::Get().Claim( pRoom->GetRoomID(), m_pActor->GetUniqueID(), hBest->GetUniqueID(), dwNow );
		m_PvP.bHoldOuter = nBefore >= MAX_ATTACKERS_PER_HUMAN && hBest->IsPlayerActor() &&
			!static_cast<CDnPlayerActor*>( hBest.GetPointer() )->IsAIBotActor();
	}

	if( hBest && !m_bLoggedFirstCombat )
	{
		m_bLoggedFirstCombat = true;
		CDNUserSession* pSession = m_pActor->GetUserSession();
		g_Log.Log( LogType::_NORMAL, pSession->GetWorldSetID(), pSession->GetAccountDBID(), pSession->GetCharacterDBID(), pSession->GetSessionID(),
			L"[AIBot] PvPTarget Bot=%s Team=%d Target=%s Dist=%.1f LOS=%d\n",
			m_pActor->GetName(), nMyTeam, hBest->GetName(), XZDist( vMyPos, *hBest->GetPosition() ), res.bTargetHasLOS ? 1 : 0 );
	}
}

// Occupation mode: which point to take or to defend. Points nobody else looks after come first.
void CDnAIBotController::ChoosePvPGoal()
{
	CDNGameRoom* pRoom = m_pActor->GetGameRoom();
	CPvPOccupactionSystem* pSystem = GetCaptureSystem( pRoom );
	const int nOldGoal = m_PvP.nGoalArea;
	m_PvP.nGoalArea = 0;
	m_PvP.bGoalCapture = false;
	if( !pSystem )
		return;

	const int nMyTeam = m_pActor->GetTeam();
	const DWORD dwMyUID = m_pActor->GetUniqueID();
	const DWORD dwNow = timeGetTime();
	const EtVector3 vMyPos = *m_pActor->GetPosition();
	const std::list<CPvPOccupationPoint*>& listPoint = pSystem->GetOccupationPointList();
	float fBest = -FLT_MAX;
	for( std::list<CPvPOccupationPoint*>::const_iterator it = listPoint.begin(); it != listPoint.end(); ++it )
	{
		if( !*it )
			continue;
		PvPCommon::OccupationStateInfo info;
		memset( &info, 0, sizeof( info ) );
		( *it )->GetPointState( info );
		const bool bTry = ( info.nOccupationState & PvPCommon::OccupationState::Try ) != 0;
		const bool bOurs = ( ( info.nOccupationState & PvPCommon::OccupationState::Own ) && info.nOwnedTemID == nMyTeam ) ||
			( ( info.nOccupationState & PvPCommon::OccupationState::MoveWait ) && info.nMoveWaitTeamID == nMyTeam );

		float fScore = 1000.f - XZDist( vMyPos, ( *it )->GetCenter() ) * 0.35f;
		if( bTry && info.nTryTeamID != nMyTeam )
			fScore += 300.f;	// Stop them
		else if( !bOurs )
			fScore += 450.f;
		if( bTry && info.nTryTeamID == nMyTeam )
			fScore += ( info.nTryUniqueID == dwMyUID ) ? 2000.f : -350.f;
		if( info.nAreaID == nOldGoal )
			fScore += 120.f;
		fScore -= 300.f * (float)CPvPRoomBoard::Get().CountOtherGoals( pRoom->GetRoomID(), dwMyUID, ( (DWORD)nMyTeam << 16 ) ^ (DWORD)info.nAreaID, dwNow );
		if( fScore > fBest )
		{
			fBest = fScore;
			m_PvP.nGoalArea = info.nAreaID;
			m_PvP.vGoal = ( *it )->GetCenter();
			m_PvP.bGoalCapture = !bOurs && !bTry;
		}
	}
	if( m_PvP.nGoalArea > 0 )
		CPvPRoomBoard::Get().NoteGoal( pRoom->GetRoomID(), dwMyUID, ( (DWORD)nMyTeam << 16 ) ^ (DWORD)m_PvP.nGoalArea, dwNow );
}

// Starts taking the point, the same request a player sends by clicking the flag.
bool CDnAIBotController::TryStartPvPCapture( LOCAL_TIME LocalTime )
{
	if( !m_PvP.bGoalCapture || m_PvP.fEvadeTimer > 0.f || m_PvP.fNearestEnemy < 320.f || !( m_pActor->IsStay() || m_pActor->IsMove() ) )
		return false;
	CDNGameRoom* pRoom = m_pActor->GetGameRoom();
	CPvPOccupationPoint* pPoint = FindCapturePoint( pRoom, m_PvP.nGoalArea );
	EtVector3 vPos = *m_pActor->GetPosition();
	if( !pPoint || !pPoint->CheckInside( vPos ) )
		return false;
	PvPCommon::OccupationStateInfo info;
	memset( &info, 0, sizeof( info ) );
	pPoint->GetPointState( info );
	if( info.nOccupationState & PvPCommon::OccupationState::CantTryMask )
		return false;	// Somebody was faster

	if( m_eMoveState == MoveState_Moving )
		SendStopPacket();
	if( !GetCaptureSystem( pRoom )->OnTryAcquirePoint( m_pActor->GetActorHandle(), m_PvP.nGoalArea, LocalTime ) )
		return false;
	m_PvP.nCaptureArea = m_PvP.nGoalArea;
	m_PvP.fCaptureDangerSec = 0.f;
	FacePosition( m_PvP.vGoal );
	if( m_pActor->GetElementIndex( CAPTURE_ACTION ) != -1 )
	{
		m_pActor->CmdAction( CAPTURE_ACTION, 0, 3.f );
		SendActionPacket( CAPTURE_ACTION, 0, 3.f, false );
	}
	return true;
}

// True while the bot keeps standing at the point
bool CDnAIBotController::ContinuePvPCapture( float fDelta, float fReactionSec )
{
	if( m_PvP.nCaptureArea <= 0 )
		return false;
	CPvPOccupationPoint* pPoint = FindCapturePoint( m_pActor->GetGameRoom(), m_PvP.nCaptureArea );
	PvPCommon::OccupationStateInfo info;
	memset( &info, 0, sizeof( info ) );
	if( pPoint )
		pPoint->GetPointState( info );
	if( !( info.nOccupationState & PvPCommon::OccupationState::Try ) || info.nTryUniqueID != m_pActor->GetUniqueID() )
	{
		// Taken, or interrupted by a hit
		if( ( info.nOccupationState & PvPCommon::OccupationState::Own ) && info.nOwnedTemID == m_pActor->GetTeam() )
			++m_PvPMemory.nCaptures;
		EndPvPCapture( false );
		return false;
	}

	// Let go in time to defend: an enemy walks up, or an attack was read
	m_PvP.fCaptureDangerSec = ( m_PvP.fNearestEnemy < 230.f ) ? m_PvP.fCaptureDangerSec + fDelta : 0.f;
	bool bLetGo = m_PvP.fCaptureDangerSec > fReactionSec;
	for( std::map<DWORD, PvPEnemyRead>::const_iterator it = m_PvP.mapReads.begin(); !bLetGo && it != m_PvP.mapReads.end(); ++it )
		bLetGo = it->second.Threat.bBotCurrentlyInDanger && it->second.bWillDodge && it->second.fSeenSec >= it->second.fReactSec;
	if( bLetGo )
		EndPvPCapture( true );
	return !bLetGo;
}

void CDnAIBotController::EndPvPCapture( bool bCancel )
{
	if( m_PvP.nCaptureArea <= 0 )
		return;
	m_PvP.nCaptureArea = 0;
	m_PvP.fCaptureDangerSec = 0.f;
	m_PvP.bGoalCapture = false;	// The next look around decides again
	CPvPOccupactionSystem* pSystem = GetCaptureSystem( m_pActor->GetGameRoom() );
	if( bCancel && pSystem )
		pSystem->OnCancelAcquirePoint( m_pActor->GetActorHandle() );
	const char* szAction = m_pActor->GetCurrentAction();
	if( szAction && strcmp( szAction, CAPTURE_ACTION ) == 0 )
	{
		m_pActor->CmdAction( "Stand", 0, 3.f );
		SendActionPacket( "Stand", 0, 3.f, false );
	}
}

// Walks to the point, or waits next to one that is already held
bool CDnAIBotController::SteerToPvPGoal( float fDelta, bool& bOutWantsToMove )
{
	if( m_PvP.nGoalArea <= 0 )
		return false;
	SteerToward( m_PvP.vGoal, m_PvP.bGoalCapture ? 35.f : 180.f, fDelta, bOutWantsToMove );
	return true;
}

// Nobody to fight yet: keep moving and keep away from the others instead of standing in a crowd
void CDnAIBotController::WanderPvP( LOCAL_TIME LocalTime, float fDelta, bool& bOutWantsToMove )
{
	const EtVector3 vMyPos = *m_pActor->GetPosition();
	m_PvP.fWanderTimer -= fDelta;
	if( m_PvP.fWanderTimer <= 0.f )
	{
		m_PvP.fWanderTimer = 2.0f + PvPRand01() * 2.5f;
		m_PvP.vWander = vMyPos;
		EtVector3 vBase = RotateFlatDeg( EtVector3( 0.f, 0.f, 1.f ), PvPRand01() * 360.f );
		if( m_PvP.hAlly && XZDist( vMyPos, *m_PvP.hAlly->GetPosition() ) < 350.f )
			vBase = RotateFlatDeg( FlatDir( *m_PvP.hAlly->GetPosition(), vMyPos ), ( PvPRand01() - 0.5f ) * 120.f );
		for( int nTry = 0; nTry < 5; ++nTry )
		{
			static const float s_fTurn[5] = { 0.f, 70.f, -70.f, 140.f, -140.f };
			const EtVector3 vTry = RotateFlatDeg( vBase, s_fTurn[nTry] );
			PathObstacle obstacle;
			if( !ProbePathObstacle( vMyPos, EtVector2( vTry.x, vTry.z ), 220.f, true, LocalTime, obstacle ) )
			{
				m_PvP.vWander = vMyPos + vTry * ( 220.f + PvPRand01() * 330.f );
				break;
			}
		}
	}
	SteerToward( m_PvP.vWander, 40.f, fDelta, bOutWantsToMove );
}

// Reacts to the soonest attack this bot has noticed: walk out of it, jump, tumble or use an escape skill.
bool CDnAIBotController::TryPvPEvade( LOCAL_TIME LocalTime )
{
	const PvPEnemyRead* pRead = NULL;
	for( std::map<DWORD, PvPEnemyRead>::const_iterator it = m_PvP.mapReads.begin(); it != m_PvP.mapReads.end(); ++it )
	{
		const PvPEnemyRead& read = it->second;
		if( !read.Threat.bBotCurrentlyInDanger || !read.bWillDodge || read.fSeenSec < read.fReactSec )
			continue;
		if( !pRead || read.Threat.fTimeToImpact < pRead->Threat.fTimeToImpact )
			pRead = &read;
	}
	if( !pRead )
		return false;

	BossThreatInfo threat = pRead->Threat;
	if( !threat.hBoss )
		return false;
	const float fTime = threat.fTimeToImpact;
	const bool bSkill = threat.hBoss->IsProcessSkill();
	const EtVector3 vMyPos = *m_pActor->GetPosition();
	const EtVector3 vEnemyPos = threat.vBossPos;

	EtVector3 vDir = FlatDir( threat.vHitOrigin, vMyPos );
	float fNeed = threat.fSafeMaxDist - XZDist( threat.vHitOrigin, vMyPos );
	if( threat.eKind == Threat_FrontalCleave || threat.eKind == Threat_Projectile )
	{
		vDir = RotateFlatDeg( threat.vBossForward, 90.f * m_fStrafeSign );
		fNeed = ( threat.eKind == Threat_Projectile ) ? 120.f : ( ( fNeed < 150.f ) ? fNeed : 150.f );
		if( threat.eKind == Threat_FrontalCleave && fNeed < 90.f )
			vDir = FlatDir( threat.vHitOrigin, vMyPos );
	}
	else if( threat.eKind == Threat_DonutOuter )
	{
		vDir = FlatDir( vMyPos, threat.vHitOrigin );
		fNeed = XZDist( threat.vHitOrigin, vMyPos ) - threat.fSafeMinDist + 40.f;
	}
	if( fNeed < 30.f )
		fNeed = 30.f;

	if( m_fDodgeCooldown <= 0.f && fTime <= 0.42f && PvPExecutionSlips() )
		vDir = RotateFlatDeg( vDir, PvPRand01() < 0.5f ? 100.f : -100.f );

	// Never dodge into a wall
	for( int nTry = 0; nTry < 4; ++nTry )
	{
		static const float s_fTurn[4] = { 0.f, 180.f, 90.f, -90.f };
		const EtVector3 vTry = RotateFlatDeg( vDir, s_fTurn[nTry] );
		PathObstacle obstacle;
		if( !ProbePathObstacle( vMyPos, EtVector2( vTry.x, vTry.z ), 170.f, true, LocalTime, obstacle ) )
		{
			vDir = vTry;
			break;
		}
	}

	// Enough time to simply walk out: keep the tumble
	const float fSpeed = ( m_pActor->GetMoveSpeed() > 100 ) ? (float)m_pActor->GetMoveSpeed() : 100.f;
	const bool bCanWalk = !m_pActor->IsAttack() && m_pActor->GetCantMoveSEReferenceCount() <= 0;
	if( bCanWalk && fNeed / fSpeed < fTime )
	{
		m_PvP.vEvadeDest = vMyPos + vDir * ( fNeed + 50.f );
		m_PvP.fEvadeTimer = fTime + 0.10f;
		return false;	// Footwork carries it out
	}
	if( fTime > 0.42f )
		return false;

	if( threat.eKind == Threat_StompJump && m_fJumpCooldown <= 0.f && !m_pActor->IsAttack() && fTime <= 0.32f && TryJumpStomp() )
	{
		m_fJumpCooldown = 1.6f;
		m_fSkillDelayTimer = 0.25f;
		return true;
	}
	const bool bWorthTumble = bSkill || pRead->bSpendTumble || m_LastScan.fMyHpRatio < 0.45f;
	if( bWorthTumble && m_fDodgeCooldown <= 0.f && m_pActor->GetCantMoveSEReferenceCount() <= 0 && TryDirectionalTumble( vDir, &vEnemyPos ) )
	{
		m_fDodgeCooldown = TUMBLE_COOLDOWN;
		++m_PvPMemory.nDodges;
		m_fSkillDelayTimer = 0.12f;
		m_PvP.fEvadeTimer = 0.f;
		return true;
	}
	if( bSkill && fTime <= 0.32f && !m_pActor->IsAttack() && ( m_fDodgeCooldown > 0.f || m_LastScan.fMyHpRatio < 0.5f ) && TryPvPEscapeSkill( vDir ) )
	{
		++m_PvPMemory.nDodges;
		return true;
	}
	if( bCanWalk )
	{
		m_PvP.vEvadeDest = vMyPos + vDir * ( fNeed + 50.f );
		m_PvP.fEvadeTimer = fTime + 0.10f;
	}
	return false;
}

// Cheapest ready skill with invulnerable frames. Ultimates are only burned to survive.
bool CDnAIBotController::TryPvPEscapeSkill( const EtVector3& vEscapeDir )
{
	CDnSkill* pBest = NULL;
	float fBestCost = FLT_MAX;
	for( DWORD i = 0; i < m_pActor->GetSkillCount(); ++i )
	{
		DnSkillHandle hSkill = m_pActor->GetSkillFromIndex( i );
		if( !hSkill || hSkill->GetSkillType() != CDnSkill::Active || hSkill->CanExecute() != CDnSkill::UsingResult::Success )
			continue;
		const SkillProfile& prof = GetOrAnalyzeSkillProfile( hSkill.GetPointer() );
		if( !prof.bHasIFrame || ( prof.bIsUltimate && m_LastScan.fMyHpRatio > 0.30f ) )
			continue;
		const float fCost = hSkill->GetDelayTime() - ( prof.bIsBackstep ? 6.f : 0.f );
		if( fCost < fBestCost )
		{
			fBestCost = fCost;
			pBest = hSkill.GetPointer();
		}
	}
	if( !pBest )
		return false;

	if( m_eMoveState == MoveState_Moving )
		SendStopPacket();
	FacePosition( *m_pActor->GetPosition() + vEscapeDir * 200.f );
	if( m_pActor->UseSkill( pBest->GetClassID(), true ) != CDnSkill::UsingResult::Success )
		return false;
	SendUseSkillPacket( pBest );
	m_fSkillDelayTimer = 0.25f;
	return true;
}

bool CDnAIBotController::UpdatePvPDecision( LOCAL_TIME LocalTime )
{
	const Irine::Modules::PvPBotTuning tuning = Irine::Modules::BotStrategyUtil::ResolvePvPTuning(
		Irine::Modules::PlayerBotsModule::GetActiveConfig() );
	const float fReaction = (float)tuning.reactionMs / 1000.f;
	const EtVector3 vMyPos = *m_pActor->GetPosition();
	const PvPEnemyRead* pRead = FindPvPRead( m_hTargetActor );
	const PvPOpportunity eOpp = GetPvPOpportunity( pRead );

	float fCenterDist = FLT_MAX;
	if( m_hTargetActor && !m_hTargetActor->IsDie() )
		fCenterDist = XZDist( vMyPos, *m_hTargetActor->GetPosition() );

	// Heal, cure and buff in quiet moments (ghouls have no support skills)
	const bool bQuiet = !m_PvP.bGhoul && m_PvP.fEvadeTimer <= 0.f && eOpp != PvPOpp_Punish && eOpp != PvPOpp_Combo;
	if( bQuiet && m_PvP.fSupportTimer <= 0.f && m_pActor->GetCantActionSEReferenceCount() <= 0 )
	{
		const float fAllyDist = m_LastScan.hLowestHpAlly ? XZDist( vMyPos, *m_LastScan.hLowestHpAlly->GetPosition() ) : 0.f;
		const bool bNeedHeal = m_LastScan.hLowestHpAlly && m_LastScan.fLowestHpRatio < 0.65f;
		const bool bNeedCure = (bool)m_LastScan.hDebuffedAlly;
		const bool bWantBuff = m_fBuffCheckTimer <= 0.f && ( fCenterDist > 260.f || eOpp == PvPOpp_Neutral );
		if( bNeedHeal || bNeedCure || bWantBuff )
		{
			m_PvP.fSupportTimer = 0.7f;
			if( bWantBuff )
				m_fBuffCheckTimer = 3.0f;
			// Long party buffs are spent when a fight is about to start, not on a nearly dead opponent
			const int nAliveEnemies = m_LastScan.nAliveEnemyCount;
			const bool bFightStarting = fCenterDist < 700.f && m_hTargetActor && HpRatio( m_hTargetActor.GetPointer() ) > 0.5f;
			m_LastScan.nAliveEnemyCount = bFightStarting ? 3 : 1;	// Shared code asks for 3 enemies
			const bool bCast = TryCastSupportOrHeal( bNeedHeal, bNeedCure, bWantBuff, fAllyDist );
			m_LastScan.nAliveEnemyCount = nAliveEnemies;
			if( bCast )
				return true;
		}
	}

	if( fCenterDist == FLT_MAX || m_PvP.bIgnoreTarget )
		return false;
	// Out of reach for now: invulnerable or in the invulnerable part of a dodge
	if( IsProtected( m_hTargetActor.GetPointer() ) || !m_hTargetActor->CDnActorState::IsHittable() )
		return false;
	// Do not trade into an attack that was read, except to finish the target off
	if( eOpp == PvPOpp_Danger && pRead->Threat.bBotCurrentlyInDanger && HpRatio( m_hTargetActor.GetPointer() ) > 0.12f )
		return false;
	if( eOpp == PvPOpp_Neutral && m_PvP.fNeutralTimer > 0.f )
		return false;
	// Two teammates are on this player already, or the current combo has taken enough
	if( m_PvP.bHoldOuter || !CPvPRoomBoard::Get().CanAttack( m_pActor->GetGameRoom()->GetRoomID(), m_hTargetActor->GetUniqueID(),
		HpRatio( m_hTargetActor.GetPointer() ), timeGetTime(), tuning, NULL ) )
		return false;
	// A nervous player drops part of the combo
	if( eOpp == PvPOpp_Combo && PvPExecutionSlips() )
	{
		m_fSkillDelayTimer = 0.25f + PvPRand01() * 0.25f;
		return false;
	}

	const float fRadius = GetActorEffectiveRadius( m_hTargetActor.GetPointer() );
	const float fDistToBox = ( fCenterDist > fRadius ) ? ( fCenterDist - fRadius ) : 0.f;
	const float fVertical = fabsf( m_hTargetActor->GetPosition()->y - vMyPos.y );
	if( !m_LastScan.bTargetHasLOS && fDistToBox > 150.f )
		return false;

	bool bActed = TryCastPvPSkill( eOpp, pRead, fDistToBox, fVertical );
	if( !bActed )
	{
		// Basic attacks do not reach a target lying on the ground
		const bool bGrounded = m_hTargetActor->GetState() == CDnActorState::Down;
		bActed = !bGrounded && TryBasicComboAttack( fDistToBox, fVertical );
		if( bActed && m_nBasicComboStep % 3 != 0 )
			return true;	// Finish the basic combo before backing off
	}
	if( bActed && eOpp == PvPOpp_Punish )
		++m_PvPMemory.nPunishes;
	if( bActed && eOpp == PvPOpp_Neutral )
		m_PvP.fNeutralTimer = ( 0.25f + fReaction * ( 0.8f + PvPRand01() * 1.6f ) ) * m_PvPMemory.fPauseScale * ( m_PvP.bGhoul ? 0.6f : 1.f );
	return bActed;
}

bool CDnAIBotController::TryCastPvPSkill( PvPOpportunity eOpp, const PvPEnemyRead* pRead, float fDistToTargetBox, float fVerticalDelta )
{
	const Irine::Modules::PvPBotTuning tuning = Irine::Modules::BotStrategyUtil::ResolvePvPTuning(
		Irine::Modules::PlayerBotsModule::GetActiveConfig() );
	const float fReaction = (float)tuning.reactionMs / 1000.f;
	CDnActor* pTarget = m_hTargetActor.GetPointer();
	const float fTargetHp = HpRatio( pTarget );
	const bool bOpening = eOpp == PvPOpp_Combo || eOpp == PvPOpp_Punish;
	const bool bGrounded = pTarget->GetState() == CDnActorState::Down;
	const float fWindow = ( eOpp == PvPOpp_Punish && pRead ) ? pRead->fRecoverSec : FLT_MAX;

	// The target has just spent its dodge: commit to something bigger, once the bot has had time to see it
	const bool bNoDodge = pRead && !pRead->bHelpless && pRead->fSinceTumbleSec > fReaction + 0.2f && pRead->fSinceTumbleSec < TUMBLE_COOLDOWN - 0.8f;
	bool bBigUsed = false;
	CPvPRoomBoard::Get().CanAttack( m_pActor->GetGameRoom()->GetRoomID(), pTarget->GetUniqueID(), fTargetHp, timeGetTime(), tuning, &bBigUsed );

	CDnSkill* pBest = NULL;
	bool bBestBig = false;
	bool bBestHits = false;
	float fBest = 0.f;
	for( DWORD i = 0; i < m_pActor->GetSkillCount(); ++i )
	{
		DnSkillHandle hSkill = m_pActor->GetSkillFromIndex( i );
		if( !hSkill || !IsOffensiveActiveSkill( hSkill.GetPointer() ) || hSkill->CanExecute() != CDnSkill::UsingResult::Success )
			continue;
		CDnSkill* pSkill = hSkill.GetPointer();
		if( pSkill->GetClassID() == GHOUL_DANCE_SKILL || pSkill->GetClassID() == GHOUL_GAS_SKILL )
			continue;
		const SkillProfile& prof = GetOrAnalyzeSkillProfile( pSkill );
		if( !prof.bHasHitSignal && !prof.bHasProjectile && !prof.bIsSummon && !prof.bIsStanceChange && !prof.bIsDebuffOrArmorBreak )
			continue;

		// Reach and geometry
		const float fMaxRange = ClampF( prof.fMaxRange * 0.85f, 75.f, 700.f );
		if( fDistToTargetBox > fMaxRange || ( prof.fMinRange > 30.f && fDistToTargetBox < prof.fMinRange ) || fVerticalDelta > prof.fMaxVerticalReach )
			continue;
		if( bGrounded && !prof.bHasProjectile && !prof.bIsSummon && !prof.bCanHitDown )
			continue;
		if( eOpp == PvPOpp_Punish && prof.fFirstHitSec > fWindow + 0.10f )
			continue;	// Too slow for this window

		const float fCooldown = pSkill->GetDelayTime();
		const bool bBig = prof.bIsUltimate || fCooldown >= LONG_COOLDOWN;
		if( bBig )
		{
			const bool bSureHit = ( eOpp == PvPOpp_Combo && !bGrounded ) || eOpp == PvPOpp_Punish ||
				( bNoDodge && prof.fFirstHitSec < 0.6f );
			if( !bSureHit || bBigUsed || ( fTargetHp < 0.12f && m_LastScan.nEnemiesNearTarget < 2 ) )
				continue;
		}
		// Escape tools stay available for defence
		if( ( prof.bHasIFrame || prof.bIsBackstep ) && fCooldown >= 8.f && !bOpening && fTargetHp > 0.25f )
			continue;
		if( prof.bIsDashForward && m_LastScan.bSelfInCriticalHp && !bOpening )
			continue;
		if( prof.bIsDebuffOrArmorBreak && !prof.bHasHitSignal && !prof.bHasProjectile && IsDebuffAlreadyActiveOnTarget( pSkill, pTarget ) )
			continue;

		float fScore = 20.f + ClampF( prof.fTotalDamageProb * 5.f, 0.f, 40.f );
		fScore += ( 1.f - ClampF( fabsf( fDistToTargetBox - prof.fOptimalRange ) / ( fMaxRange + 100.f ), 0.f, 1.f ) ) * 16.f;
		if( bOpening )
			fScore += ClampF( fCooldown * 0.7f, 0.f, 34.f ) + ( 0.5f - ClampF( prof.fFirstHitSec, 0.f, 1.2f ) ) * 26.f;
		else
			fScore -= ClampF( prof.fFirstHitSec, 0.f, 1.2f ) * 30.f + ClampF( fCooldown * 0.4f, 0.f, 14.f );
		if( bNoDodge && !bOpening )
			fScore += ClampF( fCooldown * 0.6f, 0.f, 30.f );
		if( prof.bIsDashForward && bOpening && fDistToTargetBox > 160.f )
			fScore += 16.f;
		if( prof.bIsAoE && m_LastScan.nEnemiesNearTarget >= 2 )
			fScore += 10.f * (float)( m_LastScan.nEnemiesNearTarget - 1 );
		if( fTargetHp < 0.25f && ( prof.bHasProjectile || prof.bIsDashForward ) )
			fScore += 12.f;	// Do not let a wounded target walk away
		if( prof.bIsSummon && !bOpening )
			fScore += 10.f;

		// Prefer what has worked in this match
		std::map<int, float>::const_iterator itTrust = m_PvPMemory.mapSkillTrust.find( pSkill->GetClassID() );
		if( itTrust != m_PvPMemory.mapSkillTrust.end() )
			fScore += itTrust->second * 18.f;

		// Vary the rotation so the bot cannot be read in return
		std::map<int, int>::const_iterator itLast = m_mapSkillLastCastSeq.find( pSkill->GetClassID() );
		if( itLast != m_mapSkillLastCastSeq.end() && m_nCombatCastSeq - itLast->second <= 2 )
			fScore -= 10.f;
		fScore += PvPRand01() * 14.f;

		if( !pBest || fScore > fBest )
		{
			fBest = fScore;
			pBest = pSkill;
			bBestBig = bBig;
			bBestHits = prof.bHasHitSignal || prof.bHasProjectile;
		}
	}
	if( !pBest )
		return false;

	if( m_eMoveState == MoveState_Moving )
		SendStopPacket();
	m_vAimPos = ComputeTargetAimPoint( pTarget, true );
	if( pTarget->IsMove() )
	{
		// Slower reactions also mean a less exact lead on a moving target
		const EtVector3 vSide = RotateFlatDeg( FlatDir( *m_pActor->GetPosition(), m_vAimPos ), 90.f );
		m_vAimPos += vSide * ( ( PvPRand01() * 2.f - 1.f ) * fReaction * 70.f * ( 1.f + m_PvPMemory.fPressure ) );
	}
	FacePosition( m_vAimPos );

	if( m_pActor->UseSkill( pBest->GetClassID(), true ) != CDnSkill::UsingResult::Success )
		return false;
	SendUseSkillPacket( pBest );
	CPvPRoomBoard::Get().NoteSkill( m_pActor->GetGameRoom()->GetRoomID(), pTarget->GetUniqueID(), bOpening, bBestBig, fTargetHp, timeGetTime() );
	if( m_PvPMemory.nCastSkillID > 0 )
		ResolvePvPCast( false, false );
	if( bBestHits )
	{
		m_PvPMemory.nCastSkillID = pBest->GetClassID();
		m_PvPMemory.fCastTimer = 2.0f;
	}
	++m_nCombatCastSeq;
	m_mapSkillLastCastSeq[pBest->GetClassID()] = m_nCombatCastSeq;
	m_fSkillDelayTimer = bOpening ? 0.08f + fReaction * 0.25f * PvPRand01() : 0.12f + fReaction * ( 0.3f + PvPRand01() * 0.5f );
	return true;
}

void CDnAIBotController::UpdatePvPMovement( LOCAL_TIME LocalTime, float fDelta, bool& bOutWantsToMove )
{
	const EtVector3 vMyPos = *m_pActor->GetPosition();
	if( !m_hTargetActor || m_hTargetActor->IsDie() )
	{
		if( SteerToPvPGoal( fDelta, bOutWantsToMove ) )
			return;
		// Everybody is down or waiting to revive: stay with the team
		if( m_PvP.hAlly && !m_PvP.hAlly->IsDie() && !m_PvP.bKite )
			SteerToward( *m_PvP.hAlly->GetPosition(), 220.f, fDelta, bOutWantsToMove );
		else
			WanderPvP( LocalTime, fDelta, bOutWantsToMove );
		return;
	}

	const EtVector3 vTargetPos = *m_hTargetActor->GetPosition();
	if( m_PvP.fEvadeTimer > 0.f )
	{
		SteerToward( m_PvP.vEvadeDest, 20.f, fDelta, bOutWantsToMove, true, &vTargetPos );
		return;
	}
	if( m_PvP.bIgnoreTarget && SteerToPvPGoal( fDelta, bOutWantsToMove ) )
		return;

	const PvPEnemyRead* pRead = FindPvPRead( m_hTargetActor );
	const PvPOpportunity eOpp = GetPvPOpportunity( pRead );
	const float fDist = XZDist( vMyPos, vTargetPos );
	const float fTargetRadius = GetActorEffectiveRadius( m_hTargetActor.GetPointer() );
	const bool bRanged = HasRangedBasicAttack();
	const bool bStandOff = m_PvP.bHoldOuter || !CPvPRoomBoard::Get().CanAttack( m_pActor->GetGameRoom()->GetRoomID(), m_hTargetActor->GetUniqueID(),
		HpRatio( m_hTargetActor.GetPointer() ), timeGetTime(),
		Irine::Modules::BotStrategyUtil::ResolvePvPTuning( Irine::Modules::PlayerBotsModule::GetActiveConfig() ), NULL );
	const bool bOpening = !bStandOff && ( eOpp == PvPOpp_Combo || eOpp == PvPOpp_Punish );
	float fDesired = GetDesiredCombatRange( fTargetRadius, GetActorEffectiveRadius( m_pActor ) ) + fTargetRadius;

	// A human surrounded by ghouls runs, and only turns around once there is room again
	if( m_PvP.nFleeFrom >= 2 || ( m_PvP.nFleeFrom == 1 && !bOpening && ( bRanged || m_PvP.fNeutralTimer > 0.f ) && m_PvP.fNearestEnemy < 170.f ) )
	{
		const EtVector3 vAway = FlatDir( EtVector3( 0.f, 0.f, 0.f ), m_PvP.vFlee );
		EtVector3 vRun = vAway;
		for( int nTry = 0; nTry < 5; ++nTry )
		{
			static const float s_fTurn[5] = { 0.f, 55.f, -55.f, 100.f, -100.f };
			const EtVector3 vTry = RotateFlatDeg( vAway, s_fTurn[nTry] * m_fStrafeSign );
			PathObstacle obstacle;
			if( !ProbePathObstacle( vMyPos, EtVector2( vTry.x, vTry.z ), 220.f, true, LocalTime, obstacle ) )
			{
				vRun = vTry;
				break;
			}
		}
		SteerToward( vMyPos + vRun * 260.f, 20.f, fDelta, bOutWantsToMove );
		return;
	}

	if( !m_LastScan.bTargetHasLOS )
	{
		SteerToward( vTargetPos, 90.f + fTargetRadius, fDelta, bOutWantsToMove, false, &vTargetPos );
		return;
	}

	// Badly hurt: fall back towards the team while the target is not open to attack
	const float fTargetHp = HpRatio( m_hTargetActor.GetPointer() );
	const bool bRetreat = !m_PvP.bGhoul && m_LastScan.fMyHpRatio < ( m_PvP.bCaptain ? 0.50f : 0.25f ) && fTargetHp > m_LastScan.fMyHpRatio + 0.10f && !bOpening && fDist < 550.f;
	if( bRetreat && m_PvP.hAlly && !m_PvP.hAlly->IsDie() && XZDist( vMyPos, *m_PvP.hAlly->GetPosition() ) > 260.f )
	{
		SteerToward( *m_PvP.hAlly->GetPosition(), 200.f, fDelta, bOutWantsToMove, true, &vTargetPos );
		return;
	}

	if( eOpp == PvPOpp_Danger && pRead->Threat.fSafeMaxDist > fDesired )
		fDesired = pRead->Threat.fSafeMaxDist + 25.f;	// Wait just outside, ready to punish
	else if( bRetreat )
		fDesired += bRanged ? 140.f : 170.f;
	else if( bStandOff )
		fDesired += m_PvP.bHoldOuter ? 190.f : 120.f;
	else if( !bOpening && m_PvP.fNeutralTimer > 0.f && !bRanged )
	{
		// Step out after a poke instead of standing in range, and now and then step in to bait an attack
		if( m_PvP.fFeintCooldown <= 0.f )
		{
			m_PvP.fFeintTimer = 0.30f + PvPRand01() * 0.20f;
			m_PvP.fFeintCooldown = 2.5f + PvPRand01() * 3.0f;
		}
		fDesired += ( m_PvP.fFeintTimer > 0.f ) ? 25.f : 85.f + m_PvPMemory.fExtraRange;
		// Nobody has to wait for an opponent who does nothing
		if( pRead && pRead->fIdleSec > 2.0f )
			m_PvP.fNeutralTimer = 0.f;
	}

	// Teammates come in from different sides instead of stacking up
	EtVector3 vFromTarget = FlatDir( vTargetPos, vMyPos );
	if( m_PvP.hAlly && !m_PvP.hAlly->IsDie() && fDist < 600.f )
	{
		const EtVector3 vAllyDir = FlatDir( vTargetPos, *m_PvP.hAlly->GetPosition() );
		if( XZDist( vTargetPos, *m_PvP.hAlly->GetPosition() ) < 500.f && AngleDeg( vFromTarget, vAllyDir ) < 40.f )
			vFromTarget = RotateFlatDeg( vFromTarget, 28.f * ( ( m_nBotSlotIndex % 2 ) ? 1.f : -1.f ) );
	}

	const float fTooClose = bRanged ? fDesired * 0.60f : fDesired - 45.f;
	if( fDist > fDesired + 20.f )
	{
		SteerToward( vTargetPos + vFromTarget * ( fDesired * 0.95f ), 15.f, fDelta, bOutWantsToMove, true, &vTargetPos );
		return;
	}
	if( fDist < fTooClose && !bOpening )
	{
		EtVector3 vBack = vFromTarget;
		PathObstacle obstacle;
		if( ProbePathObstacle( vMyPos, EtVector2( vBack.x, vBack.z ), 150.f, true, LocalTime, obstacle ) )
			vBack = RotateFlatDeg( vBack, 75.f * m_fStrafeSign );	// Slide along the wall
		SteerToward( vMyPos + vBack * 160.f, 15.f, fDelta, bOutWantsToMove, true, &vTargetPos );
		return;
	}
	if( bOpening )
	{
		SteerToward( vMyPos, 15.f, fDelta, bOutWantsToMove, true, &vTargetPos );
		return;
	}
	// In range: circle the target
	const EtVector3 vCircle = RotateFlatDeg( vFromTarget, 26.f * m_fStrafeSign );
	SteerToward( vTargetPos + vCircle * fDist, 15.f, fDelta, bOutWantsToMove, true, &vTargetPos );
}
