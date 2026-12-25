// =============================================================================
// IrineCore - modules/Player-Bots/src/DnPvPBotStartGate.h
// VillageServer: decides whether a short-handed PvP room may start with bots.
// =============================================================================
#pragma once

namespace Irine {
namespace Modules {

// True when the PvP room of the given account is an ordinary room of a mode that bots can play, cannot
// start with its real players alone and may be filled with bots. Full rooms always return false.
bool ShouldStartPvPRoomWithBots(unsigned int uiAccountDBID);

} // namespace Modules
} // namespace Irine
