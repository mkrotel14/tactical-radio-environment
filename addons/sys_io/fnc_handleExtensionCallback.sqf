#include "script_component.hpp"
/*
 * Author: ACRE2Team
 * Handles ExtensionCallback events from the tre_arma extension: messages from the voice client
 * and loss of the pipe connection.
 *
 * Arguments:
 * 0: Extension name <STRING>
 * 1: Function ("msg" or "disconnected") <STRING>
 * 2: Data (message or disconnect reason) <STRING>
 *
 * Return Value:
 * None
 *
 * Example:
 * ["tre_arma", "msg", "pong:"] call tre_sys_io_fnc_handleExtensionCallback
 *
 * Public: No
 */

params ["_name", "_function", "_data"];

if (_name != "tre_arma") exitWith {};

if (_function == "msg") exitWith {
    TRACE_1("got message",_data);
    _data call CALLSTACK(GVAR(ioEventFnc));
};

if (_function == "disconnected") exitWith {
    if (GVAR(pipeCode) != "1") exitWith {};
    GVAR(hasErrored) = true;
    private _msg = "Experienced a pipe error! Closing!";
    WARNING_2("%1 (%2)",_msg,_data);
    if (isMultiplayer) then {
        [localize LSTRING(acreNotConnected)] call CBA_fnc_notify;
    };
    "tre_arma" callExtension ["close", []];
    GVAR(pipeCode) = "0";
    GVAR(outbox) = [];
};
