#include "script_component.hpp"

ADDON = false;

LOG(MSG_INIT);

PREP_RECOMPILE_START;
#include "XEH_PREP.hpp"
PREP_RECOMPILE_END;

if (hasInterface) then {
    DGVAR(pipeCode) = "0";
    DGVAR(ioEventFnc) = {};
    DGVAR(runserver) = false;
    DGVAR(serverStarted) = false;
    DGVAR(pongTime) = diag_tickTime;
    DGVAR(connectCount) = 15;
    DGVAR(outbox) = [];

    // Voice messages and pipe disconnects arrive from the extension's background thread
    addMissionEventHandler ["ExtensionCallback", {_this call FUNC(handleExtensionCallback)}];
};

ADDON = true;
