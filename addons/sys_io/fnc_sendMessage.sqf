#include "script_component.hpp"
/*
 * Author: ACRE2Team
 * Queues a message for the voice client. Queued messages are handed to the tre_arma extension
 * in one batch per frame by tre_sys_io_fnc_flushMessages, keeping their order.
 *
 * Arguments:
 * 0: Message <STRING>
 *
 * Return Value:
 * Successful Queueing <BOOL>
 *
 * Example:
 * ["getPluginVersion:,"] call tre_sys_io_fnc_sendMessage
 *
 * Public: No
 */

if (GVAR(pipeCode) != "1") exitWith { false };

GVAR(outbox) pushBack _this;

true
