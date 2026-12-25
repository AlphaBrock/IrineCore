// =============================================================================
// IrineCore - modules/Player-Bots/src/DnPvPBotStartGate.cpp
// VillageServer: decides whether a short-handed PvP room may start with bots.
// =============================================================================
#include "stdafx.h"
#include "DnPvPBotStartGate.h"
#include "PlayerBotsModule.h"

#include "DNGameDataManager.h"
#include "DNPvPRoom.h"
#include "DNPvPRoomManager.h"
#include "DNUserSession.h"
#include "DNUserSessionManager.h"
#include "Log.h"

namespace Irine {
namespace Modules {

static_assert(PVP_BOT_MODE_RESPAWN == PvPCommon::GameMode::PvP_Respawn && PVP_BOT_MODE_ROUND == PvPCommon::GameMode::PvP_Round &&
              PVP_BOT_MODE_CAPTAIN == PvPCommon::GameMode::PvP_Captain && PVP_BOT_MODE_FREE_FOR_ALL == PvPCommon::GameMode::PvP_IndividualRespawn &&
              PVP_BOT_MODE_GHOUL == PvPCommon::GameMode::PvP_Zombie_Survival && PVP_BOT_MODE_GUILD_WAR == PvPCommon::GameMode::PvP_GuildWar &&
              PVP_BOT_MODE_OCCUPATION == PvPCommon::GameMode::PvP_Occupation && PVP_BOT_MODE_ALL_KILL == PvPCommon::GameMode::PvP_AllKill &&
              PVP_BOT_MODE_RACING == PvPCommon::GameMode::PvP_Racing && PVP_BOT_MODE_TOURNAMENT == PvPCommon::GameMode::PvP_Tournament,
              "PvPBotModeEnum must match PvPCommon::GameMode");

bool ShouldStartPvPRoomWithBots(unsigned int uiAccountDBID)
{
    const PlayerBotsConfig& cfg = PlayerBotsModule::GetActiveConfig();
    if (!cfg.enabled || !cfg.enablePvPBots || !g_pUserSessionManager || !g_pDataManager)
        return false;

    CDNUserSession* pSession = g_pUserSessionManager->FindUserSessionByAccountDBID(uiAccountDBID);
    if (!pSession)
        return false;
    CDNPvPRoom* pRoom = CDNPvPRoomManager::GetInstance().GetPvPRoom(pSession->GetChannelID(), pSession->GetPvPIndex());
    if (!pRoom)
        return false;

    const TPvPGameModeTable* pModeTable = g_pDataManager->GetPvPGameModeTable(pRoom->GetGameModeTableID());
    const TPvPGameStartConditionTable* pStartTable = g_pDataManager->GetPvPGameStartConditionTable(pRoom->GetMaxUser());
    if (!pModeTable || !pStartTable)
        return false;

    UINT uiReadyA = 0, uiReadyB = 0, uiNotReady = 0;
    pRoom->GetStartMemberCount(uiReadyA, uiReadyB, uiNotReady);

    PvPBotStartRequest req;
    const int nGameMode = static_cast<int>(pModeTable->uiGameMode);
    req.isSupportedMode = BotStrategyUtil::IsPvPBotModeEnabled(nGameMode, cfg);
    req.fillByTotal = BotStrategyUtil::IsPvPTotalFillMode(nGameMode);
    req.isOrdinaryRoom = pRoom->GetEventRoomIndex() <= 0 && !pRoom->IsGuildWarSystem();
#if defined(PRE_WORLDCOMBINE_PVP)
    req.isOrdinaryRoom = req.isOrdinaryRoom && pRoom->GetWorldPvPRoomType() == 0;
#endif
    req.isWaiting = (pRoom->GetRoomState() & ~PvPCommon::RoomState::Password) == PvPCommon::RoomState::None;
    // Same rules as CDNPvP::StartPvP on the master server
    if (req.fillByTotal)
        req.normalStartAllowed = uiReadyA + uiReadyB >= pStartTable->uiMinTeamPlayerNum * 2;
    else
        req.normalStartAllowed = pStartTable->Check(uiReadyA, uiReadyB, pRoom->bIsRandomTeam()) == ERROR_NONE;
    // Player-made Guild War also requires both teams to have a ready captain for a normal start.
    if (nGameMode == PVP_BOT_MODE_GUILD_WAR && (uiReadyA == 0 || uiReadyB == 0))
        req.normalStartAllowed = false;
    req.maxUser = static_cast<int>(pRoom->GetMaxUser());
    req.maxAllowedUsers = BotStrategyUtil::GetPvPBotMaxRoomUsers(nGameMode);
    req.readyTeamA = static_cast<int>(uiReadyA);
    req.readyTeamB = static_cast<int>(uiReadyB);
    req.notReadyPlayers = static_cast<int>(uiNotReady);

    if (!BotStrategyUtil::ShouldStartPvPWithBots(req, cfg))
        return false;

    g_Log.Log(LogType::_NORMAL, L"[AIBot] PvP room %u starts with bots: Mode=%u MaxUser=%d RealA=%d RealB=%d\n",
        pRoom->GetIndex(), pModeTable->uiGameMode, req.maxUser, req.readyTeamA, req.readyTeamB);
    return true;
}

} // namespace Modules
} // namespace Irine
