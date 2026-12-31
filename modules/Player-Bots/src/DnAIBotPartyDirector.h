#pragma once

#include "BotPartyTactics.h"
#include <map>
#include <mutex>
#include <set>
#include <string>

// State shared by all party bots of one room. Rooms may run on different threads, so every call locks.
// Only IDs and timestamps are stored, never actor handles. Everything is reset when a stage starts.
class CDnAIBotPartyDirector
{
public:
	enum PullSource
	{
		Pull_Human = 0,
		Pull_Monster,
		Pull_Command,
		Pull_Bot,
		Pull_Max,
	};

	enum CalloutChannel
	{
		Channel_BehindYou = 0,
		Channel_BigAttack,
		Channel_LowHp,
		Channel_Surrounded,
		Channel_Mechanic,
	};

	static CDnAIBotPartyDirector& Get();

	// Both write the stage log line first when there is something to report. Every bot of a room calls
	// BeginStage; only the first call resets. The returned token keeps a late EndStage from touching a
	// newer stage that reuses the room ID.
	unsigned int BeginStage( unsigned int uiRoomID, DWORD dwNow );
	void EndStage( unsigned int uiRoomID, unsigned int uToken );

	void OpenFight( unsigned int uiRoomID, DWORD dwNow, PullSource eSource );
	void KeepFightOpen( unsigned int uiRoomID, DWORD dwNow );
	bool IsFightRunning( unsigned int uiRoomID, DWORD dwNow );
	// A boss seen for the first time restarts the opener
	void NoteBoss( unsigned int uiRoomID, DWORD dwBossUID, DWORD dwNow );

	bool IsUltimateAllowed( unsigned int uiRoomID, DWORD dwNow, DWORD dwIntervalMs, DWORD dwOpenerMs );
	bool IsFightOpener( unsigned int uiRoomID, DWORD dwNow, DWORD dwOpenerMs );
	void NoteUltimate( unsigned int uiRoomID, DWORD dwBotUID, const WCHAR* wszBotName, DWORD dwNow );
	void NoteTumble( unsigned int uiRoomID, DWORD dwBotUID, const WCHAR* wszBotName );

	void NoteRescue( unsigned int uiRoomID, DWORD dwNow );
	bool IsRescueActive( unsigned int uiRoomID, DWORD dwNow );

	// Summons attack on their own: those of bots count for the log but never start a fight
	void RecordDamage( unsigned int uiRoomID, DWORD dwDealerUID, const WCHAR* wszName, bool bBot, bool bSummon, INT64 nDamage, DWORD dwNow );
	bool TryClaimCallout( unsigned int uiRoomID, CalloutChannel eChannel, DWORD dwNow );

private:
	struct MemberStats
	{
		std::wstring strName;
		bool bBot;
		INT64 nDamage;
		int nUltimates;
		int nTumbles;
		MemberStats() : bBot( true ), nDamage( 0 ), nUltimates( 0 ), nTumbles( 0 ) {}
	};

	struct RoomState
	{
		bool bStageRunning;
		unsigned int uToken;
		DWORD dwStageStart;
		DWORD dwLastDamageTick;
		DWORD dwLastReportTick;
		bool bFightSeen;
		DWORD dwLastFightTick;
		bool bRescueSeen;
		DWORD dwLastRescueTick;
		bool bCalloutSent;
		DWORD dwLastCalloutTick;
		int nFirstPull;
		int nPulls[Pull_Max];
		Irine::Modules::BotUltimateContext Ultimate;
		std::set<DWORD> setSeenBosses;
		std::map<int, DWORD> mapChannelTicks;
		std::map<DWORD, MemberStats> mapStats;

		RoomState()
			: bStageRunning( false ), uToken( 0 ), dwStageStart( 0 ), dwLastDamageTick( 0 ), dwLastReportTick( 0 ), bFightSeen( false ), dwLastFightTick( 0 )
			, bRescueSeen( false ), dwLastRescueTick( 0 ), bCalloutSent( false ), dwLastCalloutTick( 0 ), nFirstPull( -1 )
		{
			for( int i = 0; i < Pull_Max; ++i ) nPulls[i] = 0;
		}
	};

	MemberStats& TouchStats( RoomState& State, DWORD dwUID, const WCHAR* wszName, bool bBot );
	static void OpenFightLocked( RoomState& State, DWORD dwNow, PullSource eSource );
	static bool IsFightRunningLocked( const RoomState& State, DWORD dwNow );
	static void WriteStageLog( unsigned int uiRoomID, const RoomState& State );

	std::mutex m_Mutex;
	unsigned int m_uNextToken = 1;
	std::map<unsigned int, RoomState> m_mapRooms;
};
