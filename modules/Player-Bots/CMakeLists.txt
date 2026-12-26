# =============================================================================
# IrineCore Module — modules/Player-Bots/CMakeLists.txt
# IrineCore self-registering module (can be disabled without core edits).
# =============================================================================
irine_register_module(
    NAME "Player-Bots"
    LOADER_FUNC "Addmod_Player_BotsScripts"
    COMMON_SOURCES
        "src/BotClassRotation.cpp"
        "src/BotPartyTactics.cpp"
        "src/BotStageMechanics.cpp"
        "src/PlayerBotsModule.cpp"
    VILLAGESERVER_SOURCES
        "src/DnPvPBotStartGate.cpp"
    GAMESERVER_SOURCES
        "src/DnAIBotAreaGather.cpp"
        "src/DnAIBotBuildData.cpp"
        "src/DnAIBotController.cpp"
        "src/DnAIBotFollow.cpp"
        "src/DnAIBotGate.cpp"
        "src/DnAIBotPvP.cpp"
        "src/DnAIBotPartyDirector.cpp"
        "src/DnAIBotPartyTactics.cpp"
        "src/DnAIBotRotation.cpp"
        "src/DnAIBotStageMechanic.cpp"
)
