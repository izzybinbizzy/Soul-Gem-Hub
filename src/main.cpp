// Soul Gem Hub - SKSE plugin
// Copyright (C) 2026 izzydoingit
//
// This program is free software: you can redistribute it and/or modify it under the terms of the
// GNU General Public License as published by the Free Software Foundation, either version 3 of the
// License, or (at your option) any later version. It is distributed WITHOUT ANY WARRANTY; see the
// GNU General Public License in LICENSE.txt for details.
//
// Every soul gem in the world glows in its own color - the game's own gems, Praedy's Soul Gems, Rustic Soul Gems, Azura's
// Star, the Black Star, the named quest gems and the Soul Cairn's gem bowl and chunks - with lights made in memory, on
// Community Shaders (with or without Light Placer), ENB and Vanilla, the lighting found by itself. No plugin file, nothing in
// the save; the settings live in its SKSE Menu Framework page (and the file the page writes). Ours goes on every gem and any other
// light on it is put out (its menu's choice of whose light, and a switch per other mod, change that); this mod's own RE::Light files
// light their gems.
//
// THE FILES, AND WHAT EACH ONE IS FOR (laid out as Illuminated's and Dynamic Wards')
//   main.cpp        this file - the order of the data-load work, and the SKSE messages
//   Plugin.h        what the files share; PCH.h what every file includes
//   GemMath.h       game-free: the gems' looks and strengths, the light maths, the settings file - tested off the game
//   GemLights.cpp   which forms are gems we light, and the lights themselves (on the game's events, on the main thread)
//   Lighting.cpp    Community Shaders, ENB or Vanilla (Illuminated's automatic detection)
//   Settings.cpp    the settings file, read at load and saved after each change
//   Menu.cpp        the SKSE Menu Framework page          DevBench.cpp  DevBench's inspect and control (optional)
//   SKSEMenuFramework.h, DevBenchAPI.*  those mods' own files; DevBenchGlue.h, MenuStyle.h, Translation.h are shared word for
//                   word with our other plugins (master: Tools\Shared Plugin Code)
//   tests\testgems.cpp  the off-game tests of GemMath.h

#include "Plugin.h"

#include "FrameCost.h"
#include "FloorLightFix.h"
#include "Po3Tweaks.h"
#include "RuntimeGuard.h"
#include "Translation.h"

using namespace Plugin;

namespace
{
	void LoadEverything()
	{
		const auto started = std::chrono::steady_clock::now();
		ReadLighting();
		FindGems();
		WatchGems();  // before the menu's steps: a throw in them leaves the gems lit
		SKSE::log::info("{}", Translation::Load("SoulGemHub"));
		RegisterMenu();
		SKSE::log::info("ready in {:.1f} ms", std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count());
	}

	// an exception never leaves into the game: one thrown by the load work is logged, and the steps before it keep what they did
	void OnDataLoaded()
	{
		try {
			Po3Tweaks::Judge(Gems::kAdvancedTitle);  // the mod's name; before another mod's Light Placer files are matched by editor ID
			LoadEverything();
		} catch (const std::exception& e) {
			SKSE::log::critical("the data-load work stopped part way: {} - the steps before it keep their work, the rest is not done this session",
				e.what());
		}
	}

	void Handle(SKSE::MessagingInterface::Message* a_msg)
	{
		switch (a_msg->type) {
		case SKSE::MessagingInterface::kPostLoad:
			// the settings files are read inside SKSE's message: nothing that throws on the way (a stream, no memory) may leave it. Each
			// read on its own, so one that fails never skips the other; a failed one is held unread before DevBench or the menu can save
			// (a log line that throws too is dropped, so the next read and DevBench still run)
			try {
				LoadSettings();  // before DevBench can change one and save the rest
			} catch (const std::exception& e) {
				const char* held = MarkSettingsUnread();
				try {
					SKSE::log::critical("the settings could not be read: {} - {}", e.what(), held);
				} catch (...) {
				}
			} catch (...) {
				const char* held = MarkSettingsUnread();
				try {
					SKSE::log::critical("the settings could not be read - {}", held);
				} catch (...) {
				}
			}
			try {
				LoadAdvanced();
			} catch (const std::exception& e) {
				const char* held = MarkAdvancedUnread();
				try {
					SKSE::log::critical("the Advanced Settings could not be read: {} - {}", e.what(), held);
				} catch (...) {
				}
			} catch (...) {
				const char* held = MarkAdvancedUnread();
				try {
					SKSE::log::critical("the Advanced Settings could not be read - {}", held);
				} catch (...) {
				}
			}
			OfferToDevBench();
			break;
		case SKSE::MessagingInterface::kDataLoaded:
			OnDataLoaded();
			break;
		case SKSE::MessagingInterface::kPreLoadGame:
		case SKSE::MessagingInterface::kNewGame:
			DropGemLights(a_msg->type == SKSE::MessagingInterface::kPreLoadGame);  // the gems they hang on are the old game's
			FrameCost::Reset();                                                    // the worst times start again with each game
			break;
		case SKSE::MessagingInterface::kPostLoadGame:
			SaveLoadEnded(a_msg->data != nullptr);
			LookAfterLoad();
			break;
		default:
			break;
		}
	}

	void OnMessage(SKSE::MessagingInterface::Message* a_msg)
	{
		if (a_msg) {
			Guarded("SKSE message", [a_msg]() { Handle(a_msg); });
		}
	}
}

SKSEPluginLoad(const SKSE::LoadInterface* a_skse)
{
	// the trampoline holds only the shared Floor Light Fix's call hooks (every hook of ours is a vtable slot): AE 2 x 14, 1.5.97 its
	// drain call alone, VR none; a new call hook adds its own 14 bytes here (trampoline check.py counts them)
	SKSE::InitInfo info{};
	const bool     vr = REL::Module::IsVR();
	const bool     ae = REL::Module::IsAE();
	info.trampoline = !vr;
	info.trampolineSize = vr ? 0 : ae ? FloorLightFix::kTrampolineBytes :
	                                    FloorLightFix::kTrampolineBytesSE;
	SKSE::Init(a_skse, info);
	// the wrong game: loaded but idle - a false here makes SKSE add its own "exit game?" box over the guard's
	if (!RuntimeGuard::RightGame("Illuminated - Soul Gem Hub", "Illuminated - Soul Gem Hub", "Illuminated - Soul Gem Hub - VR")) {
		return true;
	}
	// a light leaving the scene no longer stays on the floors it lit; the first of our mods to load hooks it, the rest stand down
	FloorLightFix::Install();
	// the start line is the only work here that can throw (low memory): it never leaves the plugin
	try {
		// the version the DLL declares (xmake.lua set_version), never a typed number
		const auto* decl = SKSE::PluginDeclaration::GetSingleton();
		const auto  ver = decl ? std::format("{}.{}", decl->GetVersion().major(), decl->GetVersion().minor()) : std::string("?");
		SKSE::log::info("Illuminated - Soul Gem Hub {} - every soul gem glows in its own color, on any lighting", ver);
	} catch (...) {
	}
	// a refused listener means no moment ever comes and no gem is lit: the log says so rather than the plugin idling without a word
	const auto* messaging = SKSE::GetMessagingInterface();
	if (!messaging || !messaging->RegisterListener(OnMessage)) {
		try {
			SKSE::log::critical("SKSE's messages could not be listened to: no soul gem is lit this session");
		} catch (...) {
		}
	}
	return true;
}
