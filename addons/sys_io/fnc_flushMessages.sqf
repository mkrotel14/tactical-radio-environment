#include "script_component.hpp"
/*
 * Author: ACRE2Team
 * Hands all queued messages to the tre_arma extension, which writes them to the voice client
 * on a background thread. Runs every frame. Never blocks: if the extension's queue is full,
 * the remaining messages are kept, in order, for the next frame.
 *
 * Arguments:
 * None
 *
 * Return Value:
 * None
 *
 * Example:
 * [] call tre_sys_io_fnc_flushMessages
 *
 * Public: No
 */

if (GVAR(outbox) isEqualTo []) exitWith {};

if (GVAR(pipeCode) != "1") exitWith {
    GVAR(outbox) = [];
};

private _outbox = GVAR(outbox);
GVAR(outbox) = [];

private _count = count _outbox;
private _start = 0;
while {_start < _count} do {
    ("tre_arma" callExtension ["send", _outbox select [_start, MAX_SEND_BATCH]]) params ["_queued", "_code"];
    _start = _start + parseNumber _queued;
    if (_code != 0) exitWith {
        if (_code == SEND_QUEUE_FULL) then {
            // Keep the unsent messages in front of anything queued meanwhile.
            GVAR(outbox) = (_outbox select [_start]) + GVAR(outbox);
            if (count GVAR(outbox) > MAX_OUTBOX) then {
                WARNING_1("Outgoing message queue full, dropping %1 oldest messages",(count GVAR(outbox)) - MAX_OUTBOX);
                GVAR(outbox) deleteRange [0, (count GVAR(outbox)) - MAX_OUTBOX];
            };
        };
        // Any other code means the pipe is closed; the extension reports that through the "disconnected" callback
    };
};
