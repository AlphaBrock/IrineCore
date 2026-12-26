#include "stdafx.h"
#include "DnAIBotPartyDirector.h"

#ifdef _DEBUG
#define new new(_NORMAL_BLOCK,__FILE__,__LINE__)
#endif

namespace
{
	// A fight stays open this long after the last attack by or on the party
	const DWORD kFightHoldMs = 6500;
	const DWORD kRescueHoldMs = 2500;
	const DWORD kCalloutGapMs = 5000;
	const DWORD kCalloutChannelMs = 20000;
	const DWORD kReportIntervalMs = 60000;

	const WCHAR* PullSourceName( int nSource )
	{
		switch( nSource )
		{
			case CDnAIBotPartyDirector::Pull_Human:   return L"player";
			case CDnAIBotPartyDirector::Pull_Monster: return L"monster";
			case CDnAIBotPartyDirector::Pull_Command: return L"command";
			case CDnAIBotPartyDirector::Pull_Bot:     return L"bot";
			default:                                  return L"none";
		}
	}
}

CDnAIBotPartyDirector& CDnAIBotPartyDirector::Get()
{
	static CDnAIBotPartyDirector s_Instance;
	return s_Instance;
}

unsigned int CDnAIBotPartyDirector::BeginStage( unsigned int uiRoomID, DWORD dwNow )
{
	std::lock_guard<std::mutex> lock( m_Mutex );
	RoomState& State = m_mapRooms[uiRoomID];
	if( State.bStageRunning && State.mapStats.empty() && ( dwNow - State.dwStageStart ) < 5000 )
		return State.uToken;
	WriteStageLog( uiRoomID, State );
	State = RoomState();
	State.bStageRunning = true;
	State.uToken = m_uNextToken++;
	State.dwStageStart = dwNow;
	return State.uToken;
}

void CDnAIBotPartyDirector::EndStage( unsigned int uiRoomID, unsigned int uToken )
{
	std::lock_guard<std::mutex> lock( m_Mutex );
	std::map<unsigned int, RoomState>::iterator it = m_mapRooms.find( uiRoomID );
	if( it == m_mapRooms.end() || it->second.uToken != uToken )
		return;
	WriteStageLog( uiRoomID, it->second );
	m_mapRooms.erase( it );
}

bool CDnAIBotPartyDirector::IsFightRunningLocked( const RoomState& State, DWORD dwNow )
{
	return State.bFightSeen && ( dwNow - State.dwLastFightTick ) <= kFightHoldMs;
}

void CDnAIBotPartyDirector::OpenFightLocked( RoomState& State, DWORD dwNow, PullSource eSource )
{
	if( !IsFightRunningLocked( State, dwNow ) )
	{
		State.Ultimate.hasFightStart = true;
		State.Ultimate.fightStartMs = dwNow;
		++State.nPulls[eSource];
		if( State.nFirstPull < 0 )
			State.nFirstPull = eSource;
	}
	State.bFightSeen = true;
	State.dwLastFightTick = dwNow;
}

void CDnAIBotPartyDirector::OpenFight( unsigned int uiRoomID, DWORD dwNow, PullSource eSource )
{
	std::lock_guard<std::mutex> lock( m_Mutex );
	OpenFightLocked( m_mapRooms[uiRoomID], dwNow, eSource );
}

void CDnAIBotPartyDirector::KeepFightOpen( unsigned int uiRoomID, DWORD dwNow )
{
	std::lock_guard<std::mutex> lock( m_Mutex );
	RoomState& State = m_mapRooms[uiRoomID];
	if( IsFightRunningLocked( State, dwNow ) )
		State.dwLastFightTick = dwNow;
}

bool CDnAIBotPartyDirector::IsFightRunning( unsigned int uiRoomID, DWORD dwNow )
{
	std::lock_guard<std::mutex> lock( m_Mutex );
	return IsFightRunningLocked( m_mapRooms[uiRoomID], dwNow );
}

void CDnAIBotPartyDirector::NoteBoss( unsigned int uiRoomID, DWORD dwBossUID, DWORD dwNow )
{
	std::lock_guard<std::mutex> lock( m_Mutex );
	RoomState& State = m_mapRooms[uiRoomID];
	if( State.setSeenBosses.insert( dwBossUID ).second )
	{
		State.Ultimate.hasFightStart = true;
		State.Ultimate.fightStartMs = dwNow;
	}
}

bool CDnAIBotPartyDirector::IsUltimateAllowed( unsigned int uiRoomID, DWORD dwNow, DWORD dwIntervalMs, DWORD dwOpenerMs )
{
	std::lock_guard<std::mutex> lock( m_Mutex );
	return Irine::Modules::BotStrategyUtil::IsUltimateAllowed( m_mapRooms[uiRoomID].Ultimate, dwNow, dwIntervalMs, dwOpenerMs );
}

bool CDnAIBotPartyDirector::IsFightOpener( unsigned int uiRoomID, DWORD dwNow, DWORD dwOpenerMs )
{
	std::lock_guard<std::mutex> lock( m_Mutex );
	return Irine::Modules::BotStrategyUtil::IsFightOpener( m_mapRooms[uiRoomID].Ultimate, dwNow, dwOpenerMs );
}

CDnAIBotPartyDirector::MemberStats& CDnAIBotPartyDirector::TouchStats( RoomState& State, DWORD dwUID, const WCHAR* wszName, bool bBot )
{
	MemberStats& Stats = State.mapStats[dwUID];
	if( Stats.strName.empty() && wszName )
		Stats.strName = wszName;
	Stats.bBot = bBot;
	return Stats;
}

void CDnAIBotPartyDirector::NoteUltimate( unsigned int uiRoomID, DWORD dwBotUID, const WCHAR* wszBotName, DWORD dwNow )
{
	std::lock_guard<std::mutex> lock( m_Mutex );
	RoomState& State = m_mapRooms[uiRoomID];
	State.Ultimate.hasLastUltimate = true;
	State.Ultimate.lastUltimateMs = dwNow;
	++TouchStats( State, dwBotUID, wszBotName, true ).nUltimates;
}

void CDnAIBotPartyDirector::NoteTumble( unsigned int uiRoomID, DWORD dwBotUID, const WCHAR* wszBotName )
{
	std::lock_guard<std::mutex> lock( m_Mutex );
	++TouchStats( m_mapRooms[uiRoomID], dwBotUID, wszBotName, true ).nTumbles;
}

void CDnAIBotPartyDirector::NoteRescue( unsigned int uiRoomID, DWORD dwNow )
{
	std::lock_guard<std::mutex> lock( m_Mutex );
	RoomState& State = m_mapRooms[uiRoomID];
	State.bRescueSeen = true;
	State.dwLastRescueTick = dwNow;
}

bool CDnAIBotPartyDirector::IsRescueActive( unsigned int uiRoomID, DWORD dwNow )
{
	std::lock_guard<std::mutex> lock( m_Mutex );
	std::map<unsigned int, RoomState>::const_iterator it = m_mapRooms.find( uiRoomID );
	return it != m_mapRooms.end() && it->second.bRescueSeen && ( dwNow - it->second.dwLastRescueTick ) <= kRescueHoldMs;
}

void CDnAIBotPartyDirector::RecordDamage( unsigned int uiRoomID, DWORD dwDealerUID, const WCHAR* wszName, bool bBot, bool bSummon, INT64 nDamage, DWORD dwNow )
{
	std::lock_guard<std::mutex> lock( m_Mutex );
	std::map<unsigned int, RoomState>::iterator it = m_mapRooms.find( uiRoomID );
	if( it == m_mapRooms.end() || !it->second.bStageRunning )
		return;
	RoomState& State = it->second;
	if( !( bBot && bSummon ) && !IsFightRunningLocked( State, dwNow ) )
		OpenFightLocked( State, dwNow, bBot ? Pull_Bot : Pull_Human );
	State.dwLastDamageTick = dwNow; // only for the stage length in the log
	TouchStats( State, dwDealerUID, wszName, bBot ).nDamage += nDamage;

	// Long nest stages: do not depend on the line at the end of the stage alone
	if( State.dwLastReportTick == 0 )
		State.dwLastReportTick = dwNow;
	else if( dwNow - State.dwLastReportTick >= kReportIntervalMs )
	{
		State.dwLastReportTick = dwNow;
		WriteStageLog( uiRoomID, State );
	}
}

bool CDnAIBotPartyDirector::TryClaimCallout( unsigned int uiRoomID, CalloutChannel eChannel, DWORD dwNow )
{
	std::lock_guard<std::mutex> lock( m_Mutex );
	RoomState& State = m_mapRooms[uiRoomID];
	if( State.bCalloutSent && ( dwNow - State.dwLastCalloutTick ) < kCalloutGapMs )
		return false;
	std::map<int, DWORD>::const_iterator it = State.mapChannelTicks.find( eChannel );
	if( it != State.mapChannelTicks.end() && ( dwNow - it->second ) < kCalloutChannelMs )
		return false;
	State.bCalloutSent = true;
	State.dwLastCalloutTick = dwNow;
	State.mapChannelTicks[eChannel] = dwNow;
	return true;
}

void CDnAIBotPartyDirector::WriteStageLog( unsigned int uiRoomID, const RoomState& State )
{
	INT64 nTotal = 0;
	for( std::map<DWORD, MemberStats>::const_iterator it = State.mapStats.begin(); it != State.mapStats.end(); ++it )
		nTotal += it->second.nDamage;
	if( nTotal <= 0 )
		return;

	std::wstring strMembers;
	for( std::map<DWORD, MemberStats>::const_iterator it = State.mapStats.begin(); it != State.mapStats.end(); ++it )
	{
		const MemberStats& Stats = it->second;
		WCHAR wszPart[160] = { 0 };
		swprintf_s( wszPart, _countof( wszPart ), L" %s(%s)=%.1f%% ult=%d tumble=%d;",
			Stats.strName.c_str(), Stats.bBot ? L"bot" : L"player",
			(double)Stats.nDamage * 100.0 / (double)nTotal, Stats.nUltimates, Stats.nTumbles );
		strMembers += wszPart;
	}

	g_Log.Log( LogType::_NORMAL, L"[AIBot] StageSummary Room=%u Sec=%u FirstPull=%s Pulls(player/monster/command/bot)=%d/%d/%d/%d Damage:%s\n",
		uiRoomID, (unsigned int)( ( State.dwLastDamageTick - State.dwStageStart ) / 1000 ), PullSourceName( State.nFirstPull ),
		State.nPulls[Pull_Human], State.nPulls[Pull_Monster], State.nPulls[Pull_Command], State.nPulls[Pull_Bot], strMembers.c_str() );
}
