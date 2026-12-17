// Soul Gem Hub - SKSE plugin
// Copyright (C) 2026 izzydoingit
// GPL-3.0-or-later; see LICENSE.txt and the notice at the top of main.cpp.
//
// Which lighting the game draws with: the shared GameLighting.h finds it once, at data load (Community Shaders, ENB or Vanilla,
// never picked by the player); this file keeps the answer for the rest of the plugin. On Community Shaders a light's reach comes
// from its fade and cutoff, in Community Shaders' words, where a shader draws inverse square; elsewhere, and on a Community Shaders
// with no such shader, every light of ours is drawn plain, reaching its own radius (GemMath.h ShownFor, GemLights.cpp SetOwnLinear).

#include "Plugin.h"

#include "GameLighting.h"

namespace Plugin
{
	static_assert(static_cast<int>(Lighting::kShaders) == static_cast<int>(GameLighting::Lighting::kShaders) &&
				  static_cast<int>(Lighting::kEnb) == static_cast<int>(GameLighting::Lighting::kEnb) &&
				  static_cast<int>(Lighting::kVanilla) == static_cast<int>(GameLighting::Lighting::kVanilla));

	namespace
	{
		std::atomic<Lighting> gFound{ Lighting::kVanilla };
		std::atomic<bool>     gShaderFiles{ false };   // an inverse square shader file is in Data (it counts only with the DLL)
		std::atomic<bool>     gShadowSystem{ false };  // the shader mod gives many lights a shadow of their own
		std::atomic<bool>     gCsLoaded{ false };      // CommunityShaders.dll loaded: Light Limit Fix reads every light's first words
		std::atomic<bool>     gInverseSquare{ false };
		std::atomic<bool>     gEnbRunning{ false }, gEnbFiles{ false };
		std::atomic<bool>     gRead{ false };  // ReadLighting ran: before it nothing was looked at
	}

	void ReadLighting()
	{
		// Community Shaders writes its log to the same folder as every SKSE plugin: its own word on loading the 1.4.6 add-on
		const auto logs = SKSE::log::log_directory();
		const auto found = GameLighting::Read(logs ? *logs / "CommunityShaders.log" : std::filesystem::path{});
		gShaderFiles = found.shaderAddOn || found.shaderAddOnOff || found.shaderAddOnAlone || found.shaderInLightLimitFix;
		gCsLoaded = found.communityShaders;
		// not on VR: the step that leaves the glowing thing out of its own light's shadow is not there (ShadowCut.h), so a shadow light would
		// be walled in by the very thing it glows from
		gShadowSystem = found.shadowSystem && !REL::Module::IsVR();
		gInverseSquare = found.inverseSquare;
		gEnbRunning = found.enb;
		gEnbFiles = found.enbFilesLeft;
		gFound = static_cast<Lighting>(found.lighting);
		gRead = true;
		const auto lines = GameLighting::Describe(found);
		SKSE::log::info("{}", lines.info);
		for (const auto& warning : lines.warnings) {
			SKSE::log::warn("{}", warning);
		}
	}

	// a player who switched the shader mod's local shadows off and saved: from here on our lights are plain ones, or those past the game's
	// four shadow slots would go dark. Returns whether it changed
	bool ReadShadowSystemAgain()
	{
		if (!gShadowSystem.load() || GameLighting::ShadowSystemStill()) {
			return false;
		}
		gShadowSystem = false;
		SKSE::log::info("lighting: the shader mod's local light shadows are switched off - our lights go without them from here on");
		return true;
	}

	// the same question as a menu closes, asked only once the shader mod's settings were saved since: our lights in the scene are made again
	// at once, not only behind the next loading screen
	bool ShadowSystemSwitchedOff() { return gShadowSystem.load() && GameLighting::SettingsSaved() && ReadShadowSystemAgain(); }

	Lighting LightingFound()
	{
		return gFound.load();
	}

	const char* LightingName(Lighting a_lighting)
	{
		return GameLighting::Name(static_cast<GameLighting::Lighting>(a_lighting));
	}

	bool InverseSquare()
	{
		return gInverseSquare.load();
	}

	bool LightLimitFix()
	{
		return gCsLoaded.load();
	}

	bool ShadowSystem()
	{
		return gShadowSystem.load();
	}

	std::string LightingReport()
	{
		return std::format(
			R"({{"lighting":"{}","detected":{},"inverseSquareFiles":{},"communityShadersLoaded":{},"enbRunning":{},"enbFiles":{},"inverseSquare":{}}})",
			LightingName(gFound), gRead.load(), gShaderFiles.load(), gCsLoaded.load(), gEnbRunning.load(), gEnbFiles.load(), InverseSquare());
	}
}
