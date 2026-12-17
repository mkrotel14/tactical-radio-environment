#include "script_component.hpp"
/*
 * Author: ACRE2Team
 * Starts the SQF code that maintains the voice connection through the tre_arma extension.
 *
 * Arguments:
 * None
 *
 * Return Value:
 * Successful Start <BOOL>
 *
 * Example:
 * [] call tre_sys_io_fnc_startServer
 *
 * Public: No
 */

GVAR(hasErrored) = false;
GVAR(connectCount) = 15;

// test dsound.dll

GVAR(runserver) = true;
[] call FUNC(server);
LOG("server started");
[DFUNC(flushMessages), 0, []] call CBA_fnc_addPerFrameHandler;
[] call FUNC(ping);


true
