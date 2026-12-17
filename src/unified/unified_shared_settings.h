#pragma once

namespace KisakUnified
{
// These dvars have the same meaning in the CoD4 SP/MP runtimes and in the
// WaW frontend hosted by MP. Missing dvars are intentionally skipped by each
// runtime, so game-specific preferences stay in their own profiles.
inline constexpr const char *SharedDvars[] = {
	// Display and renderer quality.
	"r_mode", "r_customMode", "r_fullscreen", "r_noborder", "r_displayRefresh",
    // The user-selected frame cap is shared by the CoD4 and WaW MP runtimes.
    "com_maxfps",
	"r_aspectRatio", "r_monitor", "r_aaSamples", "r_aaAlpha", "r_gamma", "r_vsync",
	"r_ignorehwgamma", "r_specular", "sm_enable", "sm_maxLights", "fx_marks",
	"fx_marks_ents", "fx_marks_smodels", "r_texFilterMipMode", "r_texFilterAnisoMin",
	"r_texFilterAnisoMax", "r_picmip", "r_picmip_bump", "r_picmip_spec", "r_picmip_manual",
	"r_altModelLightingUpdate", "r_depthPrepass", "r_distortion", "r_dlightLimit", "r_dof_enable",
	"r_drawDecals", "r_drawSun", "r_drawWater", "r_fastSkin", "r_glow_allowed",
	"r_lodBiasRigid", "r_lodBiasSkinned", "r_lodScaleRigid", "r_lodScaleSkinned",
	"r_multiGpu", "r_preloadShaders", "r_zFeather",
	// Shared audio controls. No separate music/effects dvars exist in both runtimes.
	"snd_volume", "snd_cinematicVolumeScale", "snd_outputConfiguration", "snd_khz",
	// Mouse sensitivity, inversion, and smoothing.
	"sensitivity", "m_pitch", "m_yaw", "cl_mouseAccel", "m_filter", "in_mouse",
	// Common gameplay and interface preferences.
	"cg_subtitles", "cg_drawCrosshair", "cg_crosshairAlpha", "cg_crosshairAlphaMin",
	"cg_blood", "cg_brass",
	// Optional WaW MP runtime integration; absent in CoD4 runtimes and ignored there.
	"kisak_t4_bot_warfare"
};

inline constexpr const char *WaWOnlyDvars[] = {
	"r_gfxopt_water_simulation", "r_gfxopt_dynamic_foliage", "ai_corpsecount"
};

// Commands with the same player-action meaning in CoD4 SP/MP and in the
// WaW frontend hosted by the MP runtime. Chat, pause, menu, and game-specific
// weapon/action-slot bindings remain profile-local.
inline constexpr const char *SharedBindingActions[] = {
	"+forward", "+back", "+moveleft", "+moveright", "+gostand", "gocrouch", "goprone",
	"+breath_sprint", "+sprint", "+attack", "+toggleads_throw", "+reload", "+activate",
	"+melee", "weapnext", "+frag", "+smoke"
};
}
