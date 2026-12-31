#pragma once

#include "DnActor.h"
#include "DnAIBotBuildData.h"
#include "BotClassRotation.h"
#include "BotPartyTactics.h"
#include "BotStageMechanics.h"
#include <map>
#include <string>
#include <vector>

class CDnPlayerActor;
class CDnVehicleActor;
class CDnSkill;
class CDnMonsterActor;
class CDnWorldProp;
class CDnProjectile;
class CEtWorldEventArea;
struct ProjectileStruct;
struct BotRoomMechanics;

class CDnAIBotController
{
public:
	CDnAIBotController( CDnPlayerActor* pActor );
	~CDnAIBotController();

	void Process( LOCAL_TIME LocalTime, float fDelta );
	bool CanJoinPlayerAtGate( CDnPlayerActor* pPlayer ) const;
	void OnStageStart();

	// Live combat & learning feedback hooks from CDnPlayerActor / CDnGameTask
	void OnDamaged( DnActorHandle hHitter, INT64 nDamage );
	void OnAttackHitTarget( DnActorHandle hTarget, bool bFromProjectile );
	void OnPvPDamageDealt( INT64 nDamage ) { m_PvPMemory.nDamageDealt += nDamage; }
	static void ObserveBossHitOnActor( CDnActor* pHitter, CDnActor* pVictim, INT64 nDamage );
	static void ObserveHumanAttackTarget( CDNGameRoom* pRoom, DnActorHandle hTarget );
	static bool HandlePartyChatCommand( CDNGameRoom* pRoom, CDNUserSession* pSender, const WCHAR* wszMsg );

	// Outgoing damage tuning ([Damage] in Player-Bots.ini). Returns 1.0 unless a bot, or a
	// monster summoned by a bot, is hitting an enemy monster.
	static float GetOutgoingDamageScale( CDnActor* pHitter, CDnActor* pTarget );
	// Damage value used for threat: tank bots keep the threat of their unscaled damage.
	static INT64 GetThreatDamage( CDnActor* pHitter, CDnActor* pTarget, INT64 nDamage );
	// Damage actually dealt to a monster by a player, a bot or their summons, for the stage log
	static void RecordDamageDealt( CDnActor* pHitter, CDnActor* pTarget, INT64 nDamage );

	// Strategy engine accessors (composable combat & non-combat flags)
	uint32_t GetCombatStrategies() const { return m_uCombatStrategies; }
	uint32_t GetNonCombatStrategies() const { return m_uNonCombatStrategies; }
	void SetCombatStrategies( uint32_t uMask ) { m_uCombatStrategies = uMask; }
	void SetNonCombatStrategies( uint32_t uMask ) { m_uNonCombatStrategies = uMask; }
	void ResetStrategiesToDefaults();
	void RequestImmediateBuff() { m_fBuffCheckTimer = 0.f; }
	void RequestImmediateHeal() { m_fDecisionTimer = 0.f; m_fSkillDelayTimer = 0.f; }
	void RequestAssistEngage( DnActorHandle hTarget );

	DnActorHandle GetTargetActor() const { return m_hTargetActor; }
	const EtVector3& GetAimPosition() const { return m_vAimPos; }

	static void SendBotProjectilePacket( CDnPlayerActor* pBotActor, CDnProjectile* pProjectile, ProjectileStruct* pStruct, int nActionIndex, int nSignalIndex );

private:
	enum MoveCommandState
	{
		MoveState_None = 0,
		MoveState_Moving,
		MoveState_Stopped,
	};

	enum EncounterMode
	{
		Mode_Dungeon = 0,
		Mode_Nest,
		Mode_DragonNest,
		Mode_DarkLair,
	};

	enum ObstacleType
	{
		Obstacle_None = 0,
		Obstacle_SolidProp,
		Obstacle_BreakableProp,
		Obstacle_WorldCollision,
		Obstacle_NavEdge,
		Obstacle_SteepSlope,
		Obstacle_Trap,
	};

	enum BossThreatKind
	{
		Threat_None = 0,
		Threat_StompJump,
		Threat_FrontalCleave,
		Threat_PointBlankAoE,
		Threat_DonutOuter,
		Threat_RoomWipe,
		Threat_Projectile,
	};

	struct PathObstacle
	{
		ObstacleType eType;
		DnPropHandle hProp;
		EtVector3 vHitNormal;
		float fHitDist;

		PathObstacle()
			: eType( Obstacle_None )
			, vHitNormal( 0.f, 0.f, 0.f )
			, fHitDist( FLT_MAX )
		{}
	};

	struct BossThreatInfo
	{
		BossThreatKind eKind;
		DnActorHandle hBoss;
		EtVector3 vBossPos;
		EtVector3 vBossForward;
		EtVector3 vHitOrigin;
		float fTimeToImpact;
		float fSafeMinDist;
		float fSafeMaxDist;
		float fThreatDamageRatio;
		bool bBotCurrentlyInDanger;

		BossThreatInfo()
			: eKind( Threat_None )
			, vBossPos( 0.f, 0.f, 0.f )
			, vBossForward( 0.f, 0.f, 1.f )
			, vHitOrigin( 0.f, 0.f, 0.f )
			, fTimeToImpact( 99.f )
			, fSafeMinDist( 0.f )
			, fSafeMaxDist( 0.f )
			, fThreatDamageRatio( 0.f )
			, bBotCurrentlyInDanger( false )
		{}
	};

	struct SkillProfile
	{
		int nSkillID;
		float fMinRange;
		float fMaxRange;
		float fOptimalRange;
		float fMaxVerticalReach;
		float fDashDistance;
		float fTotalDamageProb;
		float fPropDurability;	// What all hits of the skill together take off the durability of a prop
		float fActionSec;
		bool bLeapsBack;		// Named "..._Back": the animation carries the bot away
		float fFirstHitSec;
		bool bCanHitDown;
		bool bHasHitSignal;
		bool bHasProjectile;
		bool bHasIFrame;
		bool bIsAoE;
		bool bIsDashForward;
		bool bIsBackstep;
		bool bIsSummon;
		bool bIsStanceChange;
		bool bIsUltimate;
		bool bIsBurstBuff;
		bool bIsDebuffOrArmorBreak;
		bool bHasFoeEffect;		// Works on a foe although the action itself may show no hit
		bool bAnalyzed;

		SkillProfile()
			: nSkillID( 0 )
			, fMinRange( 0.f )
			, fMaxRange( 160.f )
			, fOptimalRange( 110.f )
			, fMaxVerticalReach( 140.f )
			, fDashDistance( 0.f )
			, fTotalDamageProb( 1.0f )
			, fPropDurability( 0.f )
			, fActionSec( 0.f )
			, bLeapsBack( false )
			, fFirstHitSec( 0.40f )
			, bCanHitDown( false )
			, bHasHitSignal( false )
			, bHasProjectile( false )
			, bHasIFrame( false )
			, bIsAoE( false )
			, bIsDashForward( false )
			, bIsBackstep( false )
			, bIsSummon( false )
			, bIsStanceChange( false )
			, bIsUltimate( false )
			, bIsBurstBuff( false )
			, bIsDebuffOrArmorBreak( false )
			, bHasFoeEffect( false )
			, bAnalyzed( false )
		{}
	};

	struct ArenaScanResult
	{
		DnActorHandle hBestEnemy;
		DnActorHandle hPriorityBoss;
		DnActorHandle hEnemyAttackingHuman;
		DnActorHandle hEnemyAttackingHealer;
		DnActorHandle hHumanTarget;
		DnActorHandle hLowestHpAlly;
		DnActorHandle hHealerAlly;
		float fLowestHpRatio;
		float fLowestMortalHpRatio;	// Most wounded party member who can die
		float fMyHpRatio;
		float fMyManaRatio;
		DnActorHandle hDebuffedAlly;
		DnActorHandle hHumanLeader;
		DnPropHandle hSafeBuffProp;
		DnPropHandle hBreakableProp;
		DnPropHandle hBlockingBreakableProp;
		EtVector3 vDangerAvoidVec;
		EtVector3 vAllyRepulsionVec;
		EtVector3 vGateTargetPos;
		int nActiveGateIndex;
		int nEnemiesNearTarget;
		int nAliveEnemyCount;
		float fBossHpRatio;
		bool bHumanInGate;
		bool bHumanApproachingGate;
		bool bTargetHasLOS;
		bool bHasTrapDanger;
		bool bBossCastingNearMe;
		bool bBossInvulnerable;
		DnActorHandle hProtectedBoss; // The stage switched damage off, so no other code sees this boss
		bool bHasAnyEnemy;
		bool bIsNestEncounter;
		bool bBurstWindowActive;
		bool bPartyBurstBuff;
		bool bHumanInDanger;
		bool bBotHasBossAggro;
		bool bHasLiveTankAlly;
		bool bSelfInCriticalHp;
		BossThreatInfo BossThreat;

		ArenaScanResult()
			: fLowestHpRatio( 1.0f )
			, fLowestMortalHpRatio( 1.0f )
			, fMyHpRatio( 1.0f )
			, fMyManaRatio( 1.0f )
			, vDangerAvoidVec( 0.f, 0.f, 0.f )
			, vAllyRepulsionVec( 0.f, 0.f, 0.f )
			, vGateTargetPos( 0.f, 0.f, 0.f )
			, nActiveGateIndex( -1 )
			, nEnemiesNearTarget( 0 )
			, nAliveEnemyCount( 0 )
			, fBossHpRatio( 1.0f )
			, bHumanInGate( false )
			, bHumanApproachingGate( false )
			, bTargetHasLOS( true )
			, bHasTrapDanger( false )
			, bBossCastingNearMe( false )
			, bBossInvulnerable( false )
			, bHasAnyEnemy( false )
			, bIsNestEncounter( false )
			, bBurstWindowActive( false )
			, bPartyBurstBuff( false )
			, bHumanInDanger( false )
			, bBotHasBossAggro( false )
			, bHasLiveTankAlly( false )
			, bSelfInCriticalHp( false )
		{}
	};

	// ---- PvP (DnAIBotPvP.cpp) ----

	// What a bot has read about one enemy player. A new action is only acted on after the reaction
	// delay, and only when the difficulty rolls for that action succeeded.
	struct PvPEnemyRead
	{
		int nActionIndex;
		float fLastFrame;
		float fSeenSec;
		float fReactSec;
		bool bWillDodge;
		bool bWillPunish;
		bool bSpendTumble;
		bool bAttacking;	// A hit or projectile of the current action is still to come
		bool bRecovering;	// The attack is over but the animation still locks the player
		float fRecoverSec;	// Time left in that animation
		bool bHelpless;		// Staggered, stunned, airborne or on the ground
		float fHelplessSec;
		float fHelplessReactSec;
		float fIdleSec;			// Neither attacking nor helpless for this long
		float fSinceTumbleSec;	// Its dodge is probably not ready again yet
		BossThreatInfo Threat;

		PvPEnemyRead()
			: nActionIndex( -1 ), fLastFrame( 0.f ), fSeenSec( 0.f ), fReactSec( 0.f )
			, bWillDodge( false ), bWillPunish( false ), bSpendTumble( false )
			, bAttacking( false ), bRecovering( false ), fRecoverSec( 0.f ), bHelpless( false )
			, fHelplessSec( 0.f ), fHelplessReactSec( 0.f ), fIdleSec( 0.f ), fSinceTumbleSec( 99.f )
		{}
	};

	enum PvPOpportunity
	{
		PvPOpp_Neutral = 0,
		PvPOpp_Danger,		// Target is mid-attack and we noticed: do not trade
		PvPOpp_Punish,		// Target whiffed or is recovering
		PvPOpp_Combo,		// Target cannot act
	};

	struct PvPState
	{
		bool bActive;
		unsigned int uSeed;
		std::map<DWORD, PvPEnemyRead> mapReads;
		EtVector3 vEvadeDest;
		float fEvadeTimer;
		float fNeutralTimer;	// Footwork pause between neutral attacks
		float fSupportTimer;
		float fDisabledSec;
		bool bWillRecover;
		DnActorHandle hLastAttacker;
		DWORD dwLastAttackedTick;
		DnActorHandle hAlly;	// Nearest living teammate
		bool bHoldOuter;		// Two teammates already attack this player: circle further out
		float fFeintTimer;		// > 0 while stepping in to bait an attack
		float fFeintCooldown;

		// Special goals of the arena modes
		bool bCaptain;			// Captain mode: the round is lost when this bot dies
		bool bGhoul;			// Ghoul mode: transformed, so it hunts without holding back
		bool bKite;				// Ghoul mode: still human, one mistake means infection
		EtVector3 vFlee;		// Away from the ghouls close by, weighted by distance
		int nFleeFrom;
		EtVector3 vWander;
		float fWanderTimer;
		float fNearestEnemy;
		int nGoalArea;			// Occupation mode: point this bot looks after, 0 = none
		EtVector3 vGoal;
		bool bGoalCapture;		// The point can be taken right now
		bool bIgnoreTarget;		// The point matters more than the distant target
		int nCaptureArea;		// Point this bot is taking at the moment
		float fCaptureDangerSec;

		// Guild War castle / shifter / siege navigation
		bool bGuildWar;
		int nGuildWarShifterPropID;
		EtVector3 vGuildWarShifter;
		float fShifterCooldown;
		bool bGuildWarSiegeRoute;
		EtVector3 vGuildWarBreach;

		// Racing mode vehicle & track navigation
		bool bRacingInit;
		bool bRacingMoving;
		bool bRacingFinished;
		size_t nRaceWaypoint;
		float fRaceLaneOffset;
		float fRaceMountDelay;
		float fRaceStartDelay;
		float fRaceSyncTimer;
		float fRaceJumpCooldown;
		float fRaceStuckTimer;
		float fRaceAvoidOffset;
		float fRaceAvoidTimer;
		EtVector3 vRaceStuckPos;
		EtVector2 vRaceLastDir;

		PvPState()
			: bActive( false ), uSeed( 0 ), vEvadeDest( 0.f, 0.f, 0.f ), fEvadeTimer( 0.f ), fNeutralTimer( 0.f )
			, fSupportTimer( 0.f ), fDisabledSec( 0.f ), bWillRecover( false ), dwLastAttackedTick( 0 )
			, bHoldOuter( false ), fFeintTimer( 0.f ), fFeintCooldown( 0.f )
			, bCaptain( false ), bGhoul( false ), bKite( false ), vFlee( 0.f, 0.f, 0.f ), nFleeFrom( 0 )
			, vWander( 0.f, 0.f, 0.f ), fWanderTimer( 0.f ), fNearestEnemy( 100000.f )
			, nGoalArea( 0 ), vGoal( 0.f, 0.f, 0.f ), bGoalCapture( false ), bIgnoreTarget( false )
			, nCaptureArea( 0 ), fCaptureDangerSec( 0.f )
			, bGuildWar( false ), nGuildWarShifterPropID( 0 ), vGuildWarShifter( 0.f, 0.f, 0.f )
			, fShifterCooldown( 0.f ), bGuildWarSiegeRoute( false ), vGuildWarBreach( 0.f, 0.f, 0.f )
			, bRacingInit( false ), bRacingMoving( false ), bRacingFinished( false ), nRaceWaypoint( 0 )
			, fRaceLaneOffset( 0.f ), fRaceMountDelay( 0.f ), fRaceStartDelay( 0.f ), fRaceSyncTimer( 0.f )
			, fRaceJumpCooldown( 0.f ), fRaceStuckTimer( 0.f ), fRaceAvoidOffset( 0.f ), fRaceAvoidTimer( 0.f )
			, vRaceStuckPos( 0.f, 0.f, 0.f ), vRaceLastDir( 0.f, 1.f )
		{}
	};

	// Learned during one match; unlike PvPState it survives deaths and rounds
	struct PvPMemory
	{
		bool bStyleChosen;
		float fPauseScale;		// Fighting style: pause between attacks and preferred extra distance
		float fExtraRange;
		float fPressure;
		float fPendingLoss;		// HP share lost since the last pressure update
		std::map<DWORD, std::vector<int>> mapHabits;	// Latest attack actions of each opponent
		std::map<int, float> mapSkillTrust;				// -1 .. 1 per own skill
		int nCastSkillID;
		float fCastTimer;
		float fSinceHitSec;		// Time since an own attack landed, and on whom
		DWORD dwLastHitUID;
		bool bLogged;
		INT64 nDamageDealt;
		int nDodges;
		int nPunishes;
		int nCaptures;
		int nLastTransformSkinID;
		int nLastMutationID;
		bool bGuildWarSkillsReady;
		float fGuildWarSkillTimer;
		int nGuildWarCaptainSkillIdx;

		PvPMemory()
			: bStyleChosen( false ), fPauseScale( 1.f ), fExtraRange( 0.f ), fPressure( 0.f ), fPendingLoss( 0.f )
			, nCastSkillID( 0 ), fCastTimer( 0.f ), fSinceHitSec( 99.f ), dwLastHitUID( 0 )
			, bLogged( false ), nDamageDealt( 0 ), nDodges( 0 ), nPunishes( 0 )
			, nCaptures( 0 ), nLastTransformSkinID( -1 ), nLastMutationID( -1 )
			, bGuildWarSkillsReady( false ), fGuildWarSkillTimer( 0.f ), nGuildWarCaptainSkillIdx( 0 )
		{}
	};

	PvPState m_PvP;
	PvPMemory m_PvPMemory;

	CDnPlayerActor* m_pActor;
	AIBot::RoleType m_Role;
	int m_nBotSlotIndex;
	bool m_bRoleInitialized;
	EncounterMode m_eEncounterMode;
	uint32_t m_uCombatStrategies;
	uint32_t m_uNonCombatStrategies;
	bool m_bStrategiesInitialized;

	DnActorHandle m_hTargetActor;
	DnActorHandle m_hForcedAssistTarget;
	float m_fForcedAssistTimer;
	EtVector3 m_vAimPos;
	EtVector3 m_vStayAnchorPos;
	bool m_bHasStayAnchor;

	std::vector<EtVector3> m_vecWaypoints;
	size_t m_nCurWaypoint;
	EtVector3 m_vLastPathGoal;
	float m_fRepathTimer;
	float m_fMoveSyncTimer;
	EtVector3 m_vLastMoveDir;
	EtVector2 m_vLastLookDir;
	char m_cLastMoveFlag;
	std::string m_strLastMoveAction;
	MoveCommandState m_eMoveState;

	EtVector3 m_vStuckCheckPos;
	float m_fStuckCheckTimer;
	float m_fStuckAccumTime;

	float m_fScanTimer;
	float m_fDecisionTimer;
	float m_fSkillDelayTimer;
	float m_fDodgeCooldown;
	float m_fJumpCooldown;
	float m_fRecoveryCooldown;
	float m_fDashGapCooldown;
	float m_fComboChainTimer;
	float m_fBuffCheckTimer;
	int m_nBasicComboStep;
	bool m_bLoggedStageSummary;
	bool m_bLoggedFirstCombat;
	bool m_bLoggedFirstAction;

	// Humanized movement, orbit & adaptive defense state
	float m_fStrafeSign;
	float m_fStrafeSwitchTimer;
	float m_fReactionJitter;
	float m_fDefensiveBias;
	float m_fPostCombatPauseTimer;
	float m_fOutOfCombatTimer;
	float m_fHealStanceTimer;		// Weapon drawn between fights to cast a heal
	DWORD m_dwRuleSkillLogTime;		// Last log of the key skills of the class rules
	float m_fHealStanceCooldown;	// Pause after a heal that could not be cast
	bool m_bWasInCombatLastTick;
	bool m_bIsSprintDashing;
	int m_nSprintSpeedBlowID;

	// Exact skill profile cache, rotation variety tracker & live hit/whiff learning tracker
	std::map<int, SkillProfile> m_mapSkillProfiles;
	std::map<int, int> m_mapSkillLastCastSeq;
	int m_nCombatCastSeq;
	int m_nPendingCastSkillID;
	float m_fPendingCastDist;
	float m_fPendingCastTimer;
	bool m_bPendingCastHit;
	int m_nPendingCastHitCount;
	DnActorHandle m_hPendingCastTarget;

	// Smart navigation, obstacle avoidance & portal tracking state
	bool m_bHasValidPath;
	bool m_bBlockedByObstacle;
	float m_fObstacleProbeTimer;
	float m_fAvoidHoldTimer;
	float m_fAvoidSideSign;
	EtVector2 m_vAvoidDir;
	float m_fGateWaitTimer;
	float m_fGateFightTimer;
	float m_fGateRetryTimer;
	float m_fGateLogTimer;
	float m_fGateNearTimer;
	float m_fGateInBoxTimer;
	float m_fGateNearLogTimer;
	float m_fGateFloorY; // Height a player stood at inside portal m_nGateFloorIndex
	int m_nGateNearIndex;
	int m_nGateFloorIndex;
	int m_nGateStandIndex; // Portal that m_vGateStand and m_bGateStandWalkable belong to
	EtVector3 m_vGateStand;
	bool m_bGateStandWalkable;
	LOCAL_TIME m_GateLocalTime;
	int m_nGateWaitIndex;
	bool m_bGateFight;
	bool m_bGateRefused;
	int m_nSyncedGateIndex; // Copy of the server state, refreshed every tick
	DnPropHandle m_hPathBlockingBreakable;

	// Following a player over ledges, blocks and gaps (DnAIBotFollow.cpp)
	std::vector<Irine::Modules::BotTrailPoint> m_vecTrail; // Solid spots the player stood on, oldest first
	DWORD m_dwTrailPlayerUID;
	EtVector3 m_vTrailLastGround;
	bool m_bTrailHasGround;
	bool m_bTrailAirborne;
	float m_fTrailSampleTimer;
	Irine::Modules::BotFollowContext m_FollowCtx;
	float m_fFollowCheckTimer;
	float m_fFollowLogTimer;
	bool m_bPerched; // Stands on something the walk mesh does not know
	bool m_bHasFollowApproach;
	EtVector3 m_vFollowApproach;
	int m_nFollowSpot;
	float m_fRingCheckTimer;
	bool m_bRingUsable; // The usual place behind the player is on the same level and outside traps
	EtVector3 m_vRingFallback;
	int m_nTrailIndex;
	float m_fTrailStallTimer;
	float m_fTrailPauseTimer;
	float m_fTrailJumpTimer;
	float m_fFallCheckTimer;
	EtVector3 m_vFallCheckPos;

	// Joining a player in an area that needs the whole party (DnAIBotAreaGather.cpp)
	int m_nGatherArea; // Create ID of the area, -1 = none
	std::vector<int> m_vecGatherOthers; // Further areas of that kind around the player, overlapping it
	bool m_bGatherFired; // Its trigger is running or done, more may follow for those inside
	bool m_bGatherSpot;
	EtVector3 m_vGatherSpot;
	bool m_bGatherInside;
	bool m_bGatherLinked;
	int m_nGatherPlaced;
	EtVector3 m_vGatherAnchor; // Where the player stands
	float m_fGatherStillSec;
	float m_fGatherOutsideSec;
	float m_fGatherFiredSec;
	float m_fGatherScanTimer;
	float m_fGatherPickTimer;
	float m_fGatherLogTimer;

	// Stage mechanics during a fight (DnAIBotStageMechanic.cpp)
	int m_nMechanicArea; // Area to stand in, -1 = none
	EtVector3 m_vMechanicSpot;
	bool m_bMechanicGround;
	int m_nMechanicPlaced;
	int m_nMechanicMove;
	float m_fMechanicOutside;
	float m_fMechanicLogTimer;
	bool m_bPushing; // The target has to be knocked along m_vPushDir
	bool m_bPushHold; // It has arrived, wait for the trigger
	EtVector3 m_vPushDir;
	float m_fPushTurn;
	float m_fPushDirTimer;
	float m_fPushLogTimer;
	const char* m_szPushAttack; // What came of the last attempts, for the log
	const char* m_szBuffReason;
	int m_nPillarSwings;
	int m_nPillarSkill; // Last skill used on a prop, 0 = basic attack
	DWORD m_dwPillarLog;
	DWORD m_dwPillarSkillLog;
	float m_fNoActionSec; // Since the last action ended without a next one
	std::string m_strLastAction;
	DWORD m_dwLostActionLog;
	float m_fBusySec; // In the middle of something at the same place
	float m_fBusyActionSec;
	float m_fBusyFrame; // When the action began
	float m_fBusyLogTimer;
	EtVector3 m_vBusyPos;
	std::string m_strBusyAction;
	DWORD m_dwPushSkipLog;
	DWORD m_dwSwitchClick; // Last click on a stage switch
	float m_fMechanicBusySec; // Same animation while the bot should walk to its area
	bool m_bPushDuty; // This bot has to help with a push, also while something keeps it from scanning
	float m_fPushTick;
	float m_fPushIdleSec; // Since the bot last walked or swung for the push
	float m_fPushTraceSec;
	std::map<std::string, float> m_mapPushTime; // Seconds per reason since the last trace line
	bool m_bMechanicProp; // hBreakableProp of the scan is a pillar the stage wants destroyed

	ArenaScanResult m_LastScan;

	// ---- Dungeon and Nest tactics (DnAIBotPartyTactics.cpp) ----

	struct FoeActionRead
	{
		int nActionIndex;
		DWORD dwFirstSeen;
		DWORD dwLastSeen;
		int nReactMs;
		bool bOverlooked;

		FoeActionRead() : nActionIndex( -1 ), dwFirstSeen( 0 ), dwLastSeen( 0 ), nReactMs( 0 ), bOverlooked( false ) {}
	};

	// Lives for one ScanArenaAndParty call
	struct TeamScan
	{
		DWORD dwNow;
		unsigned int uiRoomID;
		CDnPlayerActor* pLeader;
		DnActorHandle hHealer;
		DWORD dwHumanTargetUID;
		EtVector3 vHumanTargetPos;
		std::vector<DWORD> vecMateTargets;
		bool bFightRunning;
		bool bHoldFire;
		bool bRescue;
		bool bSplitTrash;
		bool bAssistBot;
		std::vector<CDnPlayerActor*> vecHumans; // Living players
		std::vector<int> vecFoesAtHuman;        // Close attackers, same order as vecHumans

		TeamScan()
			: dwNow( 0 ), uiRoomID( 0 ), pLeader( NULL ), dwHumanTargetUID( 0 ), vHumanTargetPos( 0.f, 0.f, 0.f )
			, bFightRunning( false ), bHoldFire( false ), bRescue( false ), bSplitTrash( false ), bAssistBot( false )
		{}
	};

	std::map<DWORD, FoeActionRead> m_mapFoeReads;
	unsigned int m_uTacticsSeed;
	unsigned int m_uiTacticsRoomID;
	unsigned int m_uTacticsToken;
	Irine::Modules::BotPersonalityTuning m_Personality;
	bool m_bRetreating;
	float m_fRecoverTimer;
	EtVector3 m_vPendingCastTargetPos;

	unsigned int GetTacticsRoomID() const;
	float TacticsRand01();
	void InitializeTactics();
	void BeginTacticsStage();
	void EndTacticsStage();
	static float GetSharedDamagePercent( CDNGameRoom* pRoom, int nPerBotPercent );
	static void NoteHumanAttack( CDNGameRoom* pRoom );
	void NoteAttackCommand();
	bool IsUltimateReady() const;
	bool IsFightOpener() const;
	void NoteUltimateCast();
	void NoteTumble();
	void BeginTeamScan( TeamScan& Team, CDnPlayerActor* pLeader, DnActorHandle hHumanTarget );
	bool MayEngageFoe( TeamScan& Team, CDnMonsterActor* pMon );
	int ScoreTeamwork( TeamScan& Team, CDnMonsterActor* pMon );
	void EndTeamScan( TeamScan& Team, ArenaScanResult& res );
	void ObserveFoeAction( CDnMonsterActor* pMon );
	bool HasNoticedThreat( CDnMonsterActor* pMon, const BossThreatInfo& Threat ) const;
	bool ShouldTumbleAgainst( const BossThreatInfo& Threat ) const;
	void UpdateSelfPreservation( float fDelta );
	bool GetRetreatPosition( EtVector3& vOut ) const;
	void SayCallout( const char* szKey, const WCHAR* wszFallback, float fRoomCooldownSec );
	void WarnHuman( CDnPlayerActor* pHuman, int nChannel, const char* szKey, const WCHAR* wszFallback );
	void WarnHumanAboutFoe( CDnMonsterActor* pMon, CDnPlayerActor* pLeader );

	void EnsureRoleInitialized();
	void InitializeDefaultStrategies();
	bool HasCombatStrategy( uint32_t uFlag ) const { return ( m_uCombatStrategies & uFlag ) != 0; }
	bool HasNonCombatStrategy( uint32_t uFlag ) const { return ( m_uNonCombatStrategies & uFlag ) != 0; }
	bool IsBuffAlreadyActiveOnTarget( CDnSkill* pSkill, CDnPlayerActor* pTarget ) const;
	bool IsDebuffAlreadyActiveOnTarget( CDnSkill* pSkill, CDnActor* pTarget ) const;
	EncounterMode DetectEncounterMode() const;
	void ScanArenaAndParty( LOCAL_TIME LocalTime );
	void UpdateMovementAndPositioning( float fDelta, bool& bOutWantsToMove );
	void UpdateCombatDecision( LOCAL_TIME LocalTime, float fDelta );
	void UpdateStuckDetection( bool bWantsToMove, float fDelta );

	void ProcessPvP( LOCAL_TIME LocalTime, float fDelta );
	void ResetPvPState( LOCAL_TIME LocalTime );
	float PvPRand01();
	void UpdatePvPMemory( float fDelta );
	void ResolvePvPCast( bool bHit, bool bCountered );
	int NotePvPHabit( DWORD dwEnemyUID, int nActionIndex );
	bool PvPExecutionSlips();
	void LogPvPMatch();
	void UpdatePvPReads( float fDelta );
	void AnalyzePvPThreat( CDnPlayerActor* pEnemy, PvPEnemyRead& read ) const;
	void ScanPvPArena( LOCAL_TIME LocalTime );
	void ChoosePvPGoal();
	bool TryStartPvPCapture( LOCAL_TIME LocalTime );
	bool ContinuePvPCapture( float fDelta, float fReactionSec );
	void EndPvPCapture( bool bCancel );
	bool SteerToPvPGoal( float fDelta, bool& bOutWantsToMove );
	void WanderPvP( LOCAL_TIME LocalTime, float fDelta, bool& bOutWantsToMove );
	const PvPEnemyRead* FindPvPRead( DnActorHandle hEnemy ) const;
	PvPOpportunity GetPvPOpportunity( const PvPEnemyRead* pRead ) const;
	bool TryPvPEvade( LOCAL_TIME LocalTime );
	bool TryPvPEscapeSkill( const EtVector3& vEscapeDir );
	bool UpdatePvPDecision( LOCAL_TIME LocalTime );
	bool TryCastPvPSkill( PvPOpportunity eOpp, const PvPEnemyRead* pRead, float fDistToTargetBox, float fVerticalDelta );
	void UpdatePvPMovement( LOCAL_TIME LocalTime, float fDelta, bool& bOutWantsToMove );

	// Guild War helpers (DnAIBotPvP.cpp)
	void UpdateGuildWarCaptainSkills( float fDelta );
	bool UpdateGuildWarWaitingPhase( LOCAL_TIME LocalTime, float fDelta );
	bool TryOperateGuildWarShifter( LOCAL_TIME LocalTime, float fDelta, bool& bOutWantsToMove );

	// Racing helpers (DnAIBotPvP.cpp)
	void ProcessPvPRacing( LOCAL_TIME LocalTime, float fDelta );
	bool TryMountRacingVehicle();
	void SendVehicleMovePacket( CDnVehicleActor* pVehicle, const EtVector2& vDir2 );
	void SendVehicleStopPacket( CDnVehicleActor* pVehicle, bool bResetStop = false );
	void SendVehicleJumpPacket( CDnVehicleActor* pVehicle, const EtVector2& vDir2 );

	void SteerToward( const EtVector3& vDest, float fStopDist, float fDelta, bool& bOutWantsToMove, bool bAllowCombatStrafe = false, const EtVector3* pCombatFaceTarget = NULL, bool bSameLevel = false );
	bool BuildPath( const EtVector3& vStart, const EtVector3& vGoal );
	bool HasNavMeshConnectivity( const EtVector3& vStart, const EtVector3& vEnd, int& nAStarBudget ) const;
	bool CheckSegmentObstacle( const EtVector3& vFrom, const EtVector3& vTo, float fExpandRadius, bool bForProjectileLOS, LOCAL_TIME LocalTime, PathObstacle& outObs, bool bIgnoreTraps = false ) const;
	bool ProbePathObstacle( const EtVector3& vFrom, const EtVector2& vDir2, float fProbeDist, bool bTestWorldCollision, LOCAL_TIME LocalTime, PathObstacle& outObs ) const;
	bool ChooseClearSteeringDir( const EtVector3& vFrom, const EtVector2& vDesiredDir, float fProbeDist, bool bTestWorldCollision, LOCAL_TIME LocalTime, EtVector2& outDir, PathObstacle& outFrontObs );
	// Following a player over ledges, blocks and gaps (DnAIBotFollow.cpp)
	void ResetFollowState();
	void UpdatePlayerTrail( float fDelta );
	bool ProcessFollowGap( float fDelta );
	void RefreshFollowState( CDnPlayerActor* pLeader );
	bool WalkTrail( CDnPlayerActor* pLeader, float fDelta );
	bool TryTrailJump( const EtVector3& vTarget );
	bool PlaceOnTrail( const char* szReason );
	int FindTrailSpot( const EtVector3& vPlayerPos ) const;
	void StopTrailFor( float fSeconds );
	void LogFollow( const char* szStep, const char* szReason, const EtVector3& vSpot );
	bool FindSolidGround( const EtVector3& vPos, float fUp, float fDown, float& fOutY ) const;
	bool IsWalkLinked( const EtVector3& vStart, const EtVector3& vEnd ) const;
	bool IsInTrapReach( const EtVector3& vPos ) const;
	static bool IsAboveTrap( float fFeetY, float fTrapY );
	bool IsSolidAhead( const EtVector2& vDir2, float fDist ) const;
	void WalkStraight( const EtVector3& vDest );
	EtVector3 GetFollowSpot( const EtVector3& vRingPos, const EtVector3& vLeaderPos );

	void PlaceBotAt( const EtVector3& vSpot, const EtVector3& vLookAt );

	// Joining a player in an area that needs the whole party (DnAIBotAreaGather.cpp)
	void ResetAreaGather();
	bool ProcessAreaGather( float fDelta );
	bool RefreshAreaGather( CDnPlayerActor* pLeader );
	bool PickAreaSpot( CDnPlayerActor* pLeader, CEtWorldEventArea* pArea );
	bool IsUsableAreaSpot( const EtVector3& vPlayer, EtVector3& vSpot ) const;
	void LogAreaGather( const char* szStep, CEtWorldEventArea* pArea, const EtVector3& vPlayer );

	// Stage mechanics during a fight (DnAIBotStageMechanic.cpp)
	void ResetStageMechanic();
	bool ProcessStageMechanic( LOCAL_TIME LocalTime, float fDelta );
	void RefreshStageMechanics( BotRoomMechanics& Room );
	void AssignStagePlatforms( BotRoomMechanics& Room );
	int PickStageBuffArea( BotRoomMechanics& Room, float& fOutEta );
	int FindStageBuffArea( BotRoomMechanics& Room, float& fOutEta, const char*& szOutReason );
	void HoldStageArea( int nArea, bool bAlone, float fEta, LOCAL_TIME LocalTime, float fDelta );
	void BeginStageSpot( int nKey, const EtVector3& vSpot );
	void HoldStageSpot( const char* szKind, bool bInside, bool bHard, bool bHeals, float fEta, LOCAL_TIME LocalTime, float fDelta );
	void AssignStageSwitches( BotRoomMechanics& Room );
	bool ProcessStageSwitch( BotRoomMechanics& Room, LOCAL_TIME LocalTime, float fDelta );
	void RefreshStageShelter( BotRoomMechanics& Room );
	bool ProcessStageShelter( BotRoomMechanics& Room, LOCAL_TIME LocalTime, float fDelta );
	bool IsStageHeldMonster( CDnMonsterActor* pMon );
	void ApplyStageMechanicTarget( ArenaScanResult& res );
	Irine::Modules::BotPushStance GetPushStance();
	bool MoveToPushStance( float fDelta, bool& bOutWantsToMove );
	void TryPushAttack();
	bool StaysOutOfPush() const;
	void BeginPushTrace( float fDelta );
	void NotePush( const char* szWhat );
	void FreeStuckAction( const char* szKind );
	void RecoverLostAction( float fDelta );
	void RecoverStuckBusy( float fDelta );
	std::string DescribeAction();
	bool StaysAtPillar();
	bool IsHoldingCharge();
	static bool IsStagePushMonster( CDNGameRoom* pGameRoom, CDnActor* pActor );
	static float GetStagePushDamageScale();
	static bool SparesRevivingBoss( CDNGameRoom* pGameRoom, CDnActor* pActor );
	int ScoreReviveOrder( CDnMonsterActor* pMon );
	std::string DescribeStageMembers( const BotRoomMechanics& Room, const std::vector<int>& vecAreas );
	void LogStageMechanic( const char* szKind, const char* szStep, const std::string& strDetail );

	// Stage portals (DnAIBotGate.cpp)
	bool ProcessGateGathering( LOCAL_TIME LocalTime, float fDelta );
	bool ProcessGateApproach( float fDelta );
	EtVector3 GetGateStand( int nGateIndex, CEtWorldEventArea* pGateArea, bool& bWalkable );
	void FillGateBotState( Irine::Modules::BotGateContext& ctx ) const;
	CDnPlayerActor* FindPlayerInGate( int& nOutGateIndex ) const;
	bool IsGateFightRunning( CDnPlayerActor* pPlayer, LOCAL_TIME LocalTime ) const;
	void PerformPortalTeleport( const EtVector3& vGatePos, int nGateIndex );
	EtVector3 ComputeGateStandPoint( CEtWorldEventArea* pGateArea, bool* pbWalkable = NULL ) const;
	EtVector3 ComputeTargetAimPoint( CDnActor* pTarget, bool bLeadVelocity ) const;
	static float GetActorEffectiveRadius( CDnActor* pActor );

	// Exact skill signal profiling & distance/learning engine
	const SkillProfile& GetOrAnalyzeSkillProfile( CDnSkill* pSkill );
	float GetEffectiveSkillMaxRange( const SkillProfile& prof ) const;
	float GetDesiredCombatRange( float fTargetRadius, float fMyRadius ) const;
	void FinalizePendingSkillOutcome( bool bForce );
	void AnalyzeBossThreat( CDnMonsterActor* pBoss, const EtVector3& vMyPos, BossThreatInfo& outThreat ) const;

	// Human reflexes: hit recovery, combo chaining, stomp jump, directional dodge, callouts
	bool TryHandleHitRecovery();
	bool TrySkillChainFollowUp();
	bool TryReactToBossThreat();
	bool TryCastIFrameSkill( const EtVector3& vEscapeDir );
	bool TryJumpStomp();
	bool TryDirectionalTumble( const EtVector3& vEscapeDir, const EtVector3* pFaceTarget = NULL );
	void MaybeSendTacticalCallout( const WCHAR* wszMsg, float fRoomCooldownSec = 24.f );

	void SendMovePacket( const EtVector2& vDir2 );
	void SendDirectionalMovePacket( const char* szMoveAction, char cFlag, const EtVector2& vZVec, const EtVector2& vLook );
	void SendStopPacket( bool bResetStop = false );
	void SendLookPacket( const EtVector2& vDir2 );
	void SendActionPacket( const char* szActionName, int nLoopCount = 0, float fBlendFrame = 3.f, bool bSkillChain = false, char cMoveFlag = 0 );
	void SendPassiveSkillActionPacket( int nSkillID, BYTE cLevel, const char* szActionName, int nLoopCount, float fBlendFrame, float fStartFrame, const EtVector2& vZVec, const EtVector2& vLook, char cFlag, bool bChargeKey, bool bOnlyCheck = false );
	void SendUseSkillPacket( CDnSkill* pSkill );

	bool IsHumanLeaderDashing() const;
	bool IsActiveWarriorDash() const;
	bool CanUseWarriorDash() const;
	bool CanUseLevel10SprintPassive() const;
	void CancelSprintPassiveIfActive( bool bResetActionToStand = false );

	bool TryCastSupportOrHeal( bool bNeedHeal, bool bNeedCure, bool bWantBuff, float fAllyDist );
	bool TryCastCombatSkill( float fDistToTargetBox, float fVerticalDelta, bool bBossInvuln );
	bool TryBasicComboAttack( float fDistToTargetBox, float fVerticalDelta );
	bool TryBreakPropSkillOrAttack( const EtVector3& vPropPos, float fPropRadius = 0.f );
	bool TryEvadeDanger();
	bool ResolveBasicAttackAction( int nComboStep, const char** pOutAction, bool* pbOutIsRanged ) const;
	bool HasRangedBasicAttack() const;
	void PerformLeashTeleport( const EtVector3& vAnchor );
	void FacePosition( const EtVector3& vTargetPos );
	void ToggleBattleState( bool bBattle );

	static bool IsHarmfulDebuffPresent( CDnPlayerActor* pAlly );
	static bool HasSkillBlow( CDnSkill* pSkill, int nBlowIndex );
	static uint32_t GetSkillTags( CDnSkill* pSkill );	// BotSkillTag flags
	static bool IsHealSkill( CDnSkill* pSkill );
	bool AllyMayDie( const DnActorHandle& hAlly ) const;
	float GetHealThreshold() const;
	bool WantsHealStance( float fDelta );

	// Rules of the Guardian and the Saint (DnAIBotRotation.cpp)
	bool UsesClassRules() const;
	Irine::Modules::BotRotationState GetRotationState();
	void LogClassRule( CDnSkill* pSkill, const Irine::Modules::BotRotationState& State );
	void LogRuleSkills( const Irine::Modules::BotRotationState& State );
	static bool IsCureSkill( CDnSkill* pSkill );
	static bool IsPartyOrSelfBuffSkill( CDnSkill* pSkill );
	static bool IsRaidBurstBuffSkill( CDnSkill* pSkill );
	static bool IsIceStackSkill( CDnSkill* pSkill );
	static bool IsThreatSkill( CDnSkill* pSkill );
	static bool IsOffensiveActiveSkill( CDnSkill* pSkill );
	static bool IsHittableEnemy( CDnActor* pActor, DnActorHandle hHitter, int nBotTeam, LOCAL_TIME LocalTime );
	static int ScoreEnemyPriority( CDnMonsterActor* pMon, AIBot::RoleType role, float fDistSq, CDnPlayerActor* pHumanLeader, EncounterMode eMode, uint32_t uCombatStrategies, DnActorHandle hHumanTarget, CDnPlayerActor* pSelfBot );
};
