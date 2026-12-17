#include "script_component.hpp"
/*
 * Author: ACRE2Team
 * Sends periodic pings through tre_arma to check that the voice connection is still active.
 *
 * Arguments:
 * None
 *
 * Return Value:
 * Successful Ping <BOOL>
 *
 * Example:
 * [] call tre_sys_io_fnc_ping
 *
 * Public: No
 */

DFUNC(pingFunc) = {
    if (GVAR(serverStarted)) then {
        LOG("Checking voice connection: ping.");
        // diag_log text format["%1 TRE: ping!", diag_tickTime];
        "ping:" call FUNC(sendMessage);
        if (diag_tickTime - GVAR(pongTime) > 10) then {
            [[localize LSTRING(noPingReturn)]] call CBA_fnc_notify;

            "tre_arma" callExtension ["reset", []];
            GVAR(pipeCode) = "0";
            GVAR(outbox) = [];
            GVAR(runServer) = false;
            [] spawn {
                INFO("Pipe error. No ping return, attempting to reattach named pipe.");
                sleep 2;
                GVAR(runserver) = true;
                [] call FUNC(server);
                LOG("server started");
                [] call FUNC(ping);
            };
        };
        if !(GVAR(runServer)) then {
            INFO("Server shutting down ping loop.");
            [(_this select 1)] call CBA_fnc_removePerFrameHandler;
        };
    };
    true
};

GVAR(pongTime) = diag_tickTime;
[{!isNull player}, {
    [DFUNC(pingFunc), 2, []] call CBA_fnc_addPerFrameHandler;
}] call CBA_fnc_waitUntilAndExecute;

true
