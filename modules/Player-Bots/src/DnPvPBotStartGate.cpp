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
    req.isSupportedMode = pModeTable->uiGameMode == PvPCommon::GameMode::PvP_Respawn
        || pModeTable->uiGameMode == PvPCommon::GameMode::PvP_Round;
    req.isOrdinaryRoom = pRoom->GetEventRoomIndex() <= 0 && !pRoom->IsGuildWarSystem();
#if defined(PRE_WORLDCOMBINE_PVP)
    req.isOrdinaryRoom = req.isOrdinaryRoom && pRoom->GetWorldPvPRoomType() == 0;
#endif
    req.isWaiting = (pRoom->GetRoomState() & ~PvPCommon::RoomState::Password) == PvPCommon::RoomState::None;
    req.normalStartAllowed = pStartTable->Check(uiReadyA, uiReadyB, pRoom->bIsRandomTeam()) == ERROR_NONE;
    req.maxUser = static_cast<int>(pRoom->GetMaxUser());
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
