#include "script_component.hpp"
/*
 * Author: ACRE2Team
 * Checks the voice client's reported TRE version and warns the player if the versions do not match.
 *
 * Arguments:
 * 0: Voice client's TRE version <STRING>
 *
 * Return Value:
 * Handled <BOOL>
 *
 * Example:
 * ["2.3.0.926"] call tre_sys_core_fnc_handleGetPluginVersion
 *
 * Public: No
 */
// for testing below...
GVAR(pluginVersion) = _this select 0;

private _warn = false;

if (!isNil "ACRE_FULL_SERVER_VERSION") then {
    if (ACRE_FULL_SERVER_VERSION != QUOTE(VERSION_STR)) then {
        _warn = true;
    };
};
if (GVAR(pluginVersion) != QUOTE(VERSION_PLUGIN)) then {
    _warn = true;
};

if (!ACRE_SPIT_VERSION && {!isNil "ACRE_FULL_SERVER_VERSION"}) then {
    ACRE_SPIT_VERSION = true;
    INFO_3("Version information. Voice client: %1 - Game client: %2 - Game server: %3",GVAR(pluginVersion),QUOTE(VERSION_STR),ACRE_FULL_SERVER_VERSION);
};

if (_warn) then {
    ACRE_HAS_WARNED = true;
    ERROR_WITH_TITLE_3("TRE version mismatch!","\nVoice client: %1\nGame client: %2\nGame server: %3",GVAR(pluginVersion),QUOTE(VERSION_STR),ACRE_FULL_SERVER_VERSION);
} else {
    if (ACRE_HAS_WARNED) then {
        ACRE_HAS_WARNED = false;
        titleFadeOut 0;
    };
};

true
