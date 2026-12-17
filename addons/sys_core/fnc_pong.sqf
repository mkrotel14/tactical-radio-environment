#include "script_component.hpp"
/*
 * Author: ACRE2Team
 * Records pong messages from the voice client to keep the connection alive.
 *
 * Arguments:
 * None
 *
 * Return Value:
 * None
 *
 * Example:
 * [] call tre_sys_core_fnc_pong
 *
 * Public: No
 */

// diag_log text format["PONG!!!!!!!!!!!!!!"];
EGVAR(sys_io,pongTime) = diag_tickTime;
