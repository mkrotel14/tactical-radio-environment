[
    QGVAR(postmixGlobalVolume),
    "SLIDER",
    localize LSTRING(postmixGlobalVolume_displayName),
    "TRE",
    [0, 3, 1, 2],
    false,
    {["globalVolume", _this] call FUNC(setPluginSetting)}
] call CBA_fnc_addSetting;

[
    QGVAR(premixGlobalVolume),
    "SLIDER",
    localize LSTRING(premixGlobalVolume_displayName),
    "TRE",
    [0, 3, 1, 2],
    false,
    {["premixGlobalVolume", _this] call FUNC(setPluginSetting)}
] call CBA_fnc_addSetting;

[
    QGVAR(defaultRadioVolume),
    "LIST",
    localize LSTRING(defaultRadioVolume_displayName),
    "TRE",
    [[0.2, 0.4, 0.6, 0.8, 1], ["20%", "40%", "60%", "80%", "100%"], 3]
] call CBA_fnc_addSetting;

[
    QGVAR(spectatorVolume),
    "SLIDER",
    localize LSTRING(spectatorVolume_displayName),
    "TRE",
    [0, 1, 1, 2],
    false,
    {}
] call CBA_fnc_addSetting;

[
    QGVAR(godVolume),
    "SLIDER",
    localize LSTRING(godVolume_displayName),
    "TRE",
    [0.2, 1, 1, 2], // Minimal value so it always stays hearable
    false,
    {}
] call CBA_fnc_addSetting;

[
    QGVAR(radioNoise),
    "CHECKBOX",
    localize LSTRING(radioNoise_displayName),
    "TRE",
    true,
    false,
    {["disableRadioNoise", _this] call FUNC(setPluginSetting)}
] call CBA_fnc_addSetting;

[
    QGVAR(enhancedAudio),
    "CHECKBOX",
    [localize LSTRING(enhancedAudio_displayName), localize LSTRING(enhancedAudio_description)],
    "TRE",
    true,
    false,
    {["disableEnhancedAudio", _this] call FUNC(setPluginSetting)}
] call CBA_fnc_addSetting;

[
    QGVAR(hrtf),
    "CHECKBOX",
    [localize LSTRING(hrtf_displayName), localize LSTRING(hrtf_description)],
    "TRE",
    true,
    false,
    {["disableHrtf", _this] call FUNC(setPluginSetting)}
] call CBA_fnc_addSetting;

[
    QGVAR(unmuteClients),
    "CHECKBOX",
    localize LSTRING(unmuteClients_displayName),
    "TRE",
    true,
    false,
    {["disableUnmuteClients", _this] call FUNC(setPluginSetting)}
] call CBA_fnc_addSetting;


// Difficulty settings
// Interference
[
    QGVAR(interference),
    "CHECKBOX",
    localize LSTRING(interference_displayName),
    "TRE",
    true,
    true,
    {[_this] call FUNC(setInterference)}
] call CBA_fnc_addSetting;

// Full duplex
[
    QGVAR(fullDuplex),
    "CHECKBOX",
    localize LSTRING(fullDuplex_displayName),
    "TRE",
    false,
    true
] call CBA_fnc_addSetting;

// Antena direction
[
    QGVAR(ignoreAntennaDirection),
    "CHECKBOX",
    localize LSTRING(antennaDirection_displayName),
    "TRE",
    false,
    true,
    {[_this] call FUNC(ignoreAntennaDirection)}
] call CBA_fnc_addSetting;

// Antena direction
[
    QGVAR(automaticAntennaDirection),
    "CHECKBOX",
    localize LSTRING(autoAntennaDirection_displayName),
    "TRE",
    false
] call CBA_fnc_addSetting;

// Terrain loss
[
    QGVAR(terrainLoss),
    "SLIDER",
    localize LSTRING(terrainLoss_displayName),
    "TRE",
    [0, 1, 1, 2],
    true,
    {[_this] call FUNC(setLossModelScale)}
] call CBA_fnc_addSetting;

// Reveal to AI
[
    QGVAR(revealToAI),
    "SLIDER",
    localize LSTRING(revealToAI_displayName),
    "TRE",
    [0, 2.50, 1, 2],
    true,
    {[_this] call FUNC(setRevealToAI)}
] call CBA_fnc_addSetting;

// Notification Settings - not yet implemented
/*[
    QGVAR(incomingTransmissionNotification),
    "CHECKBOX",
    localize LSTRING(incomingTransmissionNotification),
    "TRE",
    false,
    true,
    {}
] call CBA_fnc_addSetting;

[
    QGVAR(rackTransmissionNotification),
    "CHECKBOX",
    localize LSTRING(rackTransmissionNotification),
    "TRE",
    false,
    true,
    {}
] call CBA_fnc_addSetting;*/

[
    QGVAR(unconsciousMute),
    "CHECKBOX",
    [localize LSTRING(unconsciousMute_displayName), localize LSTRING(unconsciousMute_description)],
    "TRE",
    true,
    true, // Global: forced the same for everyone, set by the server/mission
    {}
] call CBA_fnc_addSetting;

[
    QGVAR(radioBackground),
    "CHECKBOX",
    [localize LSTRING(radioBackground_displayName), localize LSTRING(radioBackground_description)],
    "TRE",
    true,
    true, // Global: forced the same for everyone, set by the server/mission
    {}
] call CBA_fnc_addSetting;

[
    QGVAR(radioBackgroundLevel),
    "SLIDER",
    [localize LSTRING(radioBackgroundLevel_displayName), localize LSTRING(radioBackgroundLevel_description)],
    "TRE",
    [0.1, 1, 0.5, 2],
    true, // Global: every player's background goes out equally loud
    {}
] call CBA_fnc_addSetting;

[
    QGVAR(underwaterRadio),
    "CHECKBOX",
    [localize LSTRING(underwaterRadio_displayName), localize LSTRING(underwaterRadio_description)],
    "TRE",
    true,
    true, // Global: forced the same for everyone, set by the server/mission
    {}
] call CBA_fnc_addSetting;

[
    QGVAR(restrainedRadio),
    "CHECKBOX",
    [localize LSTRING(restrainedRadio_displayName), localize LSTRING(restrainedRadio_description)],
    "TRE",
    true,
    true, // Global: forced the same for everyone, set by the server/mission
    {}
] call CBA_fnc_addSetting;
