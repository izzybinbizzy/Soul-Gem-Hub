// Soul Gem Hub - SKSE plugin
// Copyright (C) 2026 izzydoingit
// GPL-3.0-or-later; see LICENSE.txt and the notice at the top of main.cpp.
//
// The gems and their lights.
//
// WHAT IS LIT (FindGems, once at data load): every soul gem record - lit when it holds a soul, or when the gem placed in the
// world does (a soul trapped into an empty one), and always for Azura's Star and the Black Star - and the items and pieces known
// by their own model (the Soul Essence Gem, the Soul Cairn's gem bowl and chunks). A gem's look - its color and strength -
// comes from the model its record wears in this load order, so it follows whatever mesh mod wins: Praedy's Soul Gems (Subtle
// Soul Gems' copies of them too), Rustic Soul Gems (either download), or the game's own gems by their size; a gem mod whose
// author asked not to be supported stays unlit (GemPermissions.h). Never a static or
// a museum display that only wears a gem's model (displays are never lit) - with RE::Light loaded, its light on one
// is put out.
//
// HOW (from what the game announces, on the main thread; nothing runs on a clock): a look runs when a gem's 3D loads or is released,
// a cell loads, her cell changes, a game loads or a setting changes. The nearest 24 (the Advanced Settings file's MaxLitGems) gems each get one
// light of ours hung on its model, made and registered the way ReLight does it (the credit below), in its color, at its strength and
// reach for the lighting found (Lighting.cpp - Community Shaders' inverse-square words, or the same light drawn plain on ENB and
// Vanilla). The soft pulse is a dimmer controller the game itself runs on the light. A gem picked up, unloaded or turned off loses
// its light; a game loaded drops them all.
//
// WHOSE LIGHT (the menu's one choice, Gems::WhoLights): what else lights a gem is read off its model when it loads and once more -
// a Light Placer file's light, RE::Light's, or a light inside the gem's own model (the ENB particle lights of Praedy's, Subtle's,
// Skyking's ... meshes) wherever it shines: on ENB, and on Community Shaders when a particle-light config
// (Data\ParticleLights\<texture>.ini) names it. By default ours goes on and the other is put out, but for a mod handed its gems back in
// the menu; on another mod's lights a gem with such a light keeps it and ours stays off; on the game's own lights none of ours and the
// other is put out. This mod's own RE::Light files light their gems themselves (Gems::OwnerOf).
//
// CREDIT: a light is made and registered the way ReLight by Truman does it (github.com/TrumanGIT/ReLight, GPL-3.0-or-later,
// used with his permission, as Illuminated uses it): a master NiPointLight cloned for every use and handed to the shadow scene
// node.

#include "Plugin.h"
#include "Po3Tweaks.h"
#include "SceneTakeOff.h"
#include "ShadowCut.h"

#include "FrameCost.h"

#include <DirectXTex.h>
#include <nlohmann/json.hpp>
#include <cmath>
#include <cstring>
#include <new>
#include <optional>
#include <span>
#include <stdexcept>
#include <utility>

namespace Plugin
{
	namespace
	{
		constexpr const char* kName = "SoulGemLight";
		constexpr float       kAmbient = 0.1f;  // a plain light's ambient: a tenth of its color (RE::Light's rule)
		// the most gem lights at once (the Advanced Settings file), and the nearest gems a look looks at closely (on show? another light on it?)
		[[nodiscard]] std::size_t MaxLights() noexcept { return Gems::gTuning.maxLit; }
		[[nodiscard]] std::size_t MostLooked() noexcept { return 4 * Gems::gTuning.maxLit; }
		constexpr RE::FormID      kAzurasStar = 0x063B27, kBlackStar = 0x063B29;  // in Skyrim.esm

		// ---------------------------------------------------------- the light, as Illuminated's LightKit.h makes it
		// Community Shaders' inverse-square lighting reads a flag and the cutoff from the first eight bytes of a light's runtime data
		// (as the game lays it out, its ambient color's red and green); read and written as bytes, always after SetLightAttenuation
		namespace Isl
		{
			constexpr std::uint32_t kFlag = 1u << 10;        // InverseSquare
			constexpr std::uint32_t kInitialised = 1u << 8;  // Light Limit Fix marks every light it makes so
			constexpr std::uint32_t kLinear = 1u << 11;      // the color is used as it is (LightMath.h)

			void Write(RE::NiLight* a_light, const std::array<std::uint32_t, 2>& a_words) noexcept
			{
				std::memcpy(reinterpret_cast<std::byte*>(&a_light->GetLightRuntimeData()), a_words.data(), sizeof(a_words));
			}
			// a light of our own: the flag word written whole, the cutoff beside it, and the third word (Community Shaders' light
			// record id - a clone carries 1.0f there) cleared
			void SetOwn(RE::NiLight* a_light, float a_cutoff) noexcept
			{
				Write(a_light, { kFlag | kInitialised | kLinear, std::bit_cast<std::uint32_t>(std::clamp(a_cutoff, Gems::kLowestCutoff, Gems::kHighestCutoff)) });
				a_light->GetLightRuntimeData().ambient.blue = 0.0f;
			}
			// the same where Community Shaders draws linear: Initialised and Linear alone, no cutoff - an ambient color there reads as flags
			void SetOwnLinear(RE::NiLight* a_light) noexcept
			{
				Write(a_light, { kInitialised | kLinear, 0u });
				a_light->GetLightRuntimeData().ambient.blue = 0.0f;
			}
		}

		// a new light for the scene, cloned from one master made once: ReLight found that a freshly made light, attached straight
		// away, crashes. nullptr when the game could not make one
		[[nodiscard]] RE::NiPointLight* CloneLight()
		{
			static RE::NiPointer<RE::NiPointLight> master;
			if (!master) {
				const RE::NiPointer<RE::NiPointLight> fresh(RE::NiPointLight::Create());
				auto*                                 clone = fresh ? netimmerse_cast<RE::NiPointLight*>(fresh->Clone()) : nullptr;
				if (!clone) {
					return nullptr;
				}
				master.reset(clone);
			}
			return netimmerse_cast<RE::NiPointLight*>(master->Clone());
		}

		// a light already attached and updated once, registered as ReLight registers its own: dynamic, kept inside its cell (portal
		// strict), lighting land and water too. A shadow light where the shader mod gives many lights a shadow of their own; anywhere
		// else the game's few slots stay free for the spell mods' hand shadows
		[[nodiscard]] RE::BSLight* AddToScene(RE::ShadowSceneNode* a_scene, RE::NiPointLight* a_light, bool a_shadow)
		{
			RE::ShadowSceneNode::LIGHT_CREATE_PARAMS params{};
			params.dynamic = true;
			params.shadowLight = a_shadow;
			params.portalStrict = true;
			params.affectLand = true;
			params.affectWater = true;
			params.neverFades = true;
			// in radians, read only for a shadow light (AddLight, Signatures 106326): two pi, so the gem's shadow falls all round it
			params.fov = a_shadow ? 6.2831855f : 90.0f;
			params.falloff = 1.0f;
			params.nearDistance = 5.0f;
			params.depthBias = 1.0f;
			params.sceneGraphIndex = 0;
			params.restrictedNode = nullptr;
			params.lensFlareData = nullptr;
			return a_scene && a_light ? a_scene->AddLight(a_light, params) : nullptr;
		}

		// ---------------------------------------------------------- the gems, found once at data load
		struct Gem
		{
			Gems::Look         look;
			bool               needsSoul{ false };              // an empty gem record: lit only when the placed gem holds a soul
			Gems::Owner        owner{ Gems::Owner::kThisMod };  // the light mod that would light it (the menu may leave it to that one)
			const std::string* ownerName{ nullptr };            // that mod's name for the menu: the Light Placer folder its file sits in
		};
		std::unordered_map<const RE::TESBoundObject*, Gem> gGems;             // the gems this plugin lights; read on the main thread after data load
		std::vector<std::pair<std::string, std::size_t>>   gFamilies;         // the lit gem records by look, for the menu
		std::array<std::size_t, 4>                         gOtherLighters{};  // gem records another light mod lights too, by Gems::Owner
		std::vector<std::pair<std::string, std::size_t>>   gBlocked;          // gem records left unlit by their mod, at its author's request
		std::string                                        gRustic;           // which Rustic Soul Gems download is loaded
		bool                                               gRusticLit{ false };
		// the mods whose Light Placer files light our gems (each name's address stays put for the gems that point at it) and the gem
		// records each lights, for the menu - written at data load only
		std::unordered_set<std::string>                  gOwnerNames;
		std::vector<std::pair<std::string, std::size_t>> gLitBy;

		// What Light Placer's configs claim (models by their whole path as NormalPath writes it, formIDs tokens in lower case), read
		// once when Light Placer is loaded: whose light a gem would wear, for the menu's names. Emissive Soul Gems' own file's models
		// apart
		struct Claims
		{
			std::unordered_map<std::string, std::string> models, forms;  // -> the mod whose file claims it
			std::unordered_set<std::string>              emissive;
		};

		// a file's extension in lower case, as wide text: path::string() throws on a name the ANSI code page cannot show
		[[nodiscard]] std::wstring LowerExtension(const std::filesystem::path& a_path)
		{
			auto ext = a_path.extension().wstring();
			std::ranges::transform(ext, ext.begin(), [](wchar_t c) { return static_cast<wchar_t>(std::towlower(c)); });
			return ext;
		}

		// a path as UTF-8 for the log (path::string() throws on a name the local code page cannot hold)
		[[nodiscard]] std::string Utf8(const std::filesystem::path& a_path)
		{
			const auto  u8 = a_path.u8string();
			std::string out(u8.size(), '\0');
			std::ranges::transform(u8, out.begin(), [](char8_t c) { return static_cast<char>(c); });
			return out;
		}

		[[nodiscard]] Claims ReadLightPlacerClaims()
		{
			Claims          out;
			std::error_code ec;
			const auto      root = std::filesystem::current_path() / "Data" / "LightPlacer";
			std::size_t     files = 0;
			using enum std::filesystem::directory_options;
			for (std::filesystem::recursive_directory_iterator it(root, skip_permission_denied, ec), end; !ec && it != end; it.increment(ec)) {
				std::error_code fileEc;  // one file that cannot be looked at must not end the walk
				// exactly as Light Placer takes a file (its Manager.cpp: an exact ".json"): a ".JSON" it never reads lights no gem
				if (!it->is_regular_file(fileEc) || it->path().extension() != L".json") {
					continue;
				}
				std::ifstream in(it->path(), std::ios::binary);
				const auto    doc = nlohmann::json::parse(in, nullptr, false, true);  // no exceptions; a comment does not drop the file
				const bool    emissive = Lower(Utf8(it->path().stem())) == "emissive soul gems";
				// Light Placer's own layout is LightPlacer\<mod>\<file>.json: the folder names the mod; a file straight in it, itself
				const auto rel = it->path().lexically_relative(root);
				auto       owner = emissive ? std::string("Emissive Soul Gems") : Utf8(rel.has_parent_path() ? *rel.begin() : rel.stem());
				if (!emissive && Lower(owner) == "emissive soul gems") {
					owner += " (" + Utf8(it->path().stem()) + ")";  // its menu line and switch are Light Placer's, never Emissive's own
				}
				++files;
				if (!doc.is_array()) {
					if (doc.is_discarded()) {
						SKSE::log::warn("Light Placer: {} did not read as JSON - the gems it claims are not known", Utf8(it->path().lexically_relative(root)));
					}
					continue;
				}
				for (const auto& entry : doc) {
					if (!entry.is_object()) {
						continue;
					}
					for (const auto& [key, into] : { std::pair{ "models", &out.models }, std::pair{ "formIDs", &out.forms } }) {
						const auto found = entry.find(key);
						if (found == entry.end() || !found->is_array()) {
							continue;
						}
						const bool models = key == std::string_view("models");
						for (const auto& v : *found) {
							if (!v.is_string()) {
								continue;
							}
							auto name = models ? Gems::NormalPath(v.get<std::string>()) : Lower(v.get<std::string>());
							if (models && emissive) {
								out.emissive.insert(name);
							}
							into->try_emplace(std::move(name), owner);  // the first file read keeps it
						}
					}
				}
			}
			if (ec && ec != std::errc::no_such_file_or_directory) {
				SKSE::log::warn("Light Placer: its folder could not be read to the end ({}) - configs after that point are not known", ec.message());
			}
			SKSE::log::info("Light Placer is loaded: {} config file(s) read, {} model(s) and {} form(s) claimed, {} model(s) by Emissive Soul Gems' own file",
				files, out.models.size(), out.forms.size(), out.emissive.size());
			return out;
		}

		// which file claims this form: by its model's whole path, or a formIDs token ("SoulGemGrandFilled", "0x2E4FF~Skyrim.esm" ...)
		[[nodiscard]] Gems::Claim Claimed(const Claims& a_claims, const RE::TESForm* a_form, std::string_view a_model, std::string& a_mod)
		{
			const auto path = Gems::NormalPath(a_model);
			if (a_claims.emissive.contains(path)) {
				a_mod = "Emissive Soul Gems";
				return Gems::Claim::kEmissive;
			}
			if (const auto m = a_claims.models.find(path); m != a_claims.models.end()) {
				a_mod = m->second;
				return Gems::Claim::kOther;
			}
			// the game keeps no editor ID for a soul gem: only while powerofthree's Tweaks keeps them can a claim name one that way
			if (const auto id = Po3Tweaks::EditorID(a_form); !id.empty()) {
				if (const auto f = a_claims.forms.find(Lower(id)); f != a_claims.forms.end()) {
					a_mod = f->second;
					return Gems::Claim::kOther;
				}
			}
			const auto* file = a_form->GetFile(0);
			if (!file) {
				return Gems::Claim::kNone;
			}
			const auto plugin = Lower(file->GetFilename());
			const auto local = a_form->GetLocalFormID();
			const auto byId = std::ranges::find_if(a_claims.forms, [&](const auto& a_token) { return Gems::TokenNamesForm(a_token.first, plugin, local); });
			if (byId == a_claims.forms.end()) {
				return Gems::Claim::kNone;
			}
			a_mod = byId->second;
			return Gems::Claim::kOther;
		}

		// ---------------------------------------------------------- a gem model's own color, read once per model at data load
		std::unordered_set<std::string> gParticleTextures;  // the textures Data\ParticleLights\*.ini name (lower case, no extension)

		// the textures an ENB particle light draws (ENB Light's, Rudy's): the names Light Limit Fix and Bottled Shaders ship particle
		// light configs for
		constexpr std::array<std::string_view, 3> kEnbLightTextures{ "fxglowenb", "glowsoft01_enbl", "enblightglow" };

		// the file name of the texture an effect-shader shape draws, lower case without folder or extension ("" for any other shape)
		[[nodiscard]] std::string EffectTexture(RE::NiAVObject* a_object)
		{
			auto* geometry = a_object ? a_object->AsGeometry() : nullptr;
			auto* shader = geometry ? geometry->GetGeometryRuntimeData().shaderProperty.get() : nullptr;
			if (!shader || !shader->material || shader->GetMaterialType() != RE::BSShaderMaterial::Type::kEffect) {
				return {};
			}
			const char* path = static_cast<RE::BSEffectShaderMaterial*>(shader->material)->sourceTexturePath.c_str();
			auto        name = Gems::BareName(path ? path : "");
			if (const auto dot = name.rfind('.'); dot != std::string::npos) {
				name.erase(dot);
			}
			return name;
		}

		// the material of a shape that is a light of the gem's own: an effect shape drawing an ENB light texture or one a
		// particle-light config names (Animated Filled Soul Gems' blue halo), else nullptr
		[[nodiscard]] const RE::BSEffectShaderMaterial* OwnLightShape(RE::NiAVObject* a_object)
		{
			const auto texture = EffectTexture(a_object);
			if (texture.empty() || (std::ranges::find(kEnbLightTextures, texture) == kEnbLightTextures.end() && !gParticleTextures.contains(texture))) {
				return nullptr;
			}
			return static_cast<const RE::BSEffectShaderMaterial*>(a_object->AsGeometry()->GetGeometryRuntimeData().shaderProperty->material);
		}

		// a file the game can open under a_folder ("textures", "meshes"), handed to a_take piece by piece; false when it cannot be
		// opened. A loose file is read off the disk (through the mod manager's virtual folder): the game takes a loose file before an
		// archive, and a runtime mesh patcher (PGLite) hands the game's loader bytes of its own for the path, so the file's own
		// bytes - its fingerprint - are only on the disk. An archived file goes through the game's loader
		template <class F>
		bool ReadGameFile(std::string_view a_path, std::string_view a_folder, F&& a_take)
		{
			// the same normal form the permission lookups use, so "Data\Textures\x.dds" or "\Meshes\x.nif" open too
			const auto                path = std::string(a_folder) + "\\" + (a_folder == "meshes" ? Gems::NormalPath(a_path) : Gems::TexturePath(a_path));
			std::vector<std::uint8_t> chunk(65536);
			// a path the ANSI code page might not hold goes through the game, which reads it as it is
			std::error_code ec;
			const auto      root = std::filesystem::current_path(ec);
			if (!ec && std::ranges::none_of(path, [](char a_c) { return static_cast<unsigned char>(a_c) >= 0x80; })) {
				if (std::ifstream loose(root / "Data" / path, std::ios::binary); loose) {
					while (loose.read(reinterpret_cast<char*>(chunk.data()), static_cast<std::streamsize>(chunk.size())) || loose.gcount() > 0) {
						a_take(std::span<const std::uint8_t>(chunk.data(), static_cast<std::size_t>(loose.gcount())));
					}
					// a read that broke off part way gave only some of the file: no fingerprint, no color from it
					return !loose.bad();
				}
			}
			RE::BSResourceNiBinaryStream stream(path);
			const auto*                  source = stream.good() ? stream.stream.get() : nullptr;
			if (!source) {
				return false;
			}
			std::uint64_t all = 0;
			for (std::uint64_t got = 0; source->DoRead(chunk.data(), chunk.size(), got) == RE::BSResource::ErrorCode::kNone && got > 0; all += got) {
				a_take(std::span<const std::uint8_t>(chunk.data(), static_cast<std::size_t>(got)));
			}
			// an uncompressed file in an archive with embedded names: its size counts the name in front of it (a length byte and up to 255
			// more), which the game steps past as it opens the file (Signatures 69650)
			return all + 256 >= source->totalSize;
		}

		// a texture's fingerprint, once per file: the permission block and the picture rows each ask for it
		std::optional<std::uint64_t> TexturePrint(std::string_view a_path)
		{
			static std::unordered_map<std::string, std::optional<std::uint64_t>> read;
			const auto [it, added] = read.try_emplace(Gems::TexturePath(a_path));
			if (added) {
				Gems::FingerprintSum sum;
				if (ReadGameFile(a_path, "textures", [&](std::span<const std::uint8_t> a_piece) { sum.Add(a_piece); }) && sum.Size()) {
					it->second = sum.Result();
				}
			}
			return it->second;
		}

		// the gem mod a file of the game's belongs to, while its author has not allowed this mod to light it: by its name, else
		// by its bytes (streamed - only the first 64 KB are hashed, a 4K texture is never held whole)
		std::optional<std::string_view> BlockedTexture(std::string_view a_path)
		{
			if (const auto byName = Gems::BlockedModOfPath(Gems::TexturePath(a_path))) {
				return byName;
			}
			const auto print = TexturePrint(a_path);
			return print ? Gems::BlockedModOf(*print) : std::nullopt;
		}

		[[nodiscard]] const char* DiffuseOf(RE::BSGeometry* a_geometry)
		{
			auto* shader = netimmerse_cast<RE::BSLightingShaderProperty*>(a_geometry ? a_geometry->GetGeometryRuntimeData().shaderProperty.get() : nullptr);
			auto* material = shader ? static_cast<RE::BSLightingShaderMaterialBase*>(shader->material) : nullptr;
			return material && material->textureSet ? material->textureSet->GetTexturePath(RE::BSTextureSet::Textures::kDiffuse) : nullptr;
		}

		// where a texture's decoded mip lies in its file: a mip level near 64 pixels wide is enough for a mean color
		struct MipPlan
		{
			DirectX::TexMetadata meta{};
			std::size_t          width{ 0 }, height{ 0 };
			std::size_t          from{ 0 }, size{ 0 };  // its bytes in the file
		};

		// off the DDS header (with its DX10 part when it has one): the mip near 64 pixels wide of the first image. Nothing for a layout
		// whose stored bytes are not the format DirectXTex reports (a legacy one it expands on load), or anything but a 2D texture
		[[nodiscard]] std::optional<MipPlan> PlanMip(std::span<const std::uint8_t> a_head)
		{
			MipPlan plan;
			if (a_head.size() < 128 || FAILED(DirectX::GetMetadataFromDDSMemory(a_head.data(), a_head.size(), DirectX::DDS_FLAGS_NO_LEGACY_EXPANSION, plan.meta)) ||
				plan.meta.dimension != DirectX::TEX_DIMENSION_TEXTURE2D || plan.meta.depth != 1) {
				return std::nullopt;
			}
			// "DDS " and its 124-byte header, then the DX10 part (20 bytes) when its pixel format says so
			const bool  dx10 = Gems::HasDx10Part(a_head);
			std::size_t mip = 0;
			while (mip + 1 < plan.meta.mipLevels && (plan.meta.width >> mip) > 64) {
				++mip;
			}
			std::size_t offset = dx10 ? 148 : 128;
			for (std::size_t m = 0; m <= mip; ++m) {
				std::size_t row = 0, slice = 0;
				const auto  w = (std::max)(plan.meta.width >> m, std::size_t{ 1 }), h = (std::max)(plan.meta.height >> m, std::size_t{ 1 });
				if (FAILED(DirectX::ComputePitch(plan.meta.format, w, h, row, slice))) {
					return std::nullopt;
				}
				if (m < mip) {
					offset += slice;
				} else {
					plan.width = w;
					plan.height = h;
					plan.from = offset;
					plan.size = slice;
				}
			}
			return plan;
		}

		// The pixels of a texture into a_sum: one mip level near 64 pixels wide, read alone - the header first, then only that mip's
		// bytes - so a texture of any size costs that mip and never the whole file (a 512 MB cap turned large textures away before: the
		// audit's I20 kind). A legacy-format texture is read whole, at any size; one whose memory cannot be had says no.
		// False when the file cannot be read or decoded.
		bool AddTexturePixels(const std::string& a_path, Gems::ColorSum& a_sum)
		{
			constexpr std::size_t     kHeadBytes = 148;  // a DDS header with its DX10 part
			std::vector<std::uint8_t> head, whole;
			std::optional<MipPlan>    plan;
			Gems::ByteWindow          window;
			bool                      readWhole = false, noMemory = false;
			std::size_t               at = 0;  // the file offset of the piece in hand
			const bool                opened = ReadGameFile(a_path, "textures", [&](std::span<const std::uint8_t> a_piece) {
				try {
					auto piece = a_piece;
					if (!plan && !readWhole) {
						const auto take = (std::min)(kHeadBytes - head.size(), piece.size());
						head.insert(head.end(), piece.begin(), piece.begin() + static_cast<std::ptrdiff_t>(take));
						at += take;
						piece = piece.subspan(take);
						if (head.size() < kHeadBytes) {
							return;
						}
						plan = PlanMip(head);
						if (plan) {
							window.Open(plan->from, plan->size);
							window.Take(head, 0);
						} else {
							readWhole = true;
							whole = head;
						}
					}
					if (readWhole) {
						whole.insert(whole.end(), piece.begin(), piece.end());
					} else {
						window.Take(piece, at);
					}
					at += piece.size();
				} catch (const std::bad_alloc&) {
					noMemory = true;
				} catch (const std::length_error&) {
					noMemory = true;
				}
			});
			if (!opened || noMemory) {
				return false;
			}
			DirectX::ScratchImage loaded;
			const DirectX::Image* image = nullptr;
			if (plan) {
				// the one mip as a DDS file of its own, decoded by DirectXTex as the whole file would be: a legacy layout it reads with no
				// expansion can still need its fixups (X8B8G8R8's unused alpha made opaque, A2R10G10B10's channels put in order -
				// DirectXTexDDS.cpp's legacy table), which a copy of the stored bytes never had
				if (!window.Full()) {
					return false;
				}
				const auto           one = Gems::OneMipDds(head, plan->width, plan->height, window.Bytes());
				DirectX::TexMetadata meta{};
				if (one.empty() || FAILED(DirectX::LoadFromDDSMemory(one.data(), one.size(), DirectX::DDS_FLAGS_EXPAND_LUMINANCE, &meta, loaded))) {
					return false;
				}
				image = loaded.GetImage(0, 0, 0);
			} else {
				// a file smaller than a header with its DX10 part, or a legacy layout: decoded whole; luminance read as grey either way
				if (!readWhole) {
					whole = head;
				}
				DirectX::TexMetadata meta{};
				if (whole.empty() || FAILED(DirectX::LoadFromDDSMemory(whole.data(), whole.size(), DirectX::DDS_FLAGS_EXPAND_LUMINANCE, &meta, loaded))) {
					return false;
				}
				std::size_t mip = 0;
				while (mip + 1 < meta.mipLevels && (meta.width >> mip) > 64) {
					++mip;
				}
				image = loaded.GetImage(mip, 0, 0);
			}
			if (!image) {
				return false;
			}
			// 8-bit RGBA as stored: an sRGB texture stays sRGB (made plain, DirectXTex turns it linear - darker and stronger than the
			// gem shows); one already in that format is read as it is (DirectXTex refuses a conversion to the same format)
			const auto            rgbaFormat = DirectX::IsSRGB(image->format) ? DXGI_FORMAT_R8G8B8A8_UNORM_SRGB : DXGI_FORMAT_R8G8B8A8_UNORM;
			DirectX::ScratchImage rgba;
			const DirectX::Image* pixels = image;
			if (image->format != rgbaFormat) {
				const auto result = DirectX::IsCompressed(image->format) ?
				                        DirectX::Decompress(*image, rgbaFormat, rgba) :
				                        DirectX::Convert(*image, rgbaFormat, DirectX::TEX_FILTER_DEFAULT, DirectX::TEX_THRESHOLD_DEFAULT, rgba);
				pixels = SUCCEEDED(result) ? rgba.GetImage(0, 0, 0) : nullptr;
			}
			if (!pixels) {
				return false;
			}
			for (std::size_t y = 0; y < pixels->height; ++y) {
				const auto* row = pixels->pixels + y * pixels->rowPitch;
				for (std::size_t x = 0; x < pixels->width; ++x) {
					a_sum.Add(row[x * 4], row[x * 4 + 1], row[x * 4 + 2], row[x * 4 + 3]);
				}
			}
			return true;
		}

		// the color a gem model shows: the diffuse textures of its lit shapes that glow (the gem itself - an inner shape that does not
		// glow, or an effect-shader glow shell, is left out; every lit shape when none glows), a normal map in a color slot never
		// counted, so a gem mod with no gem texture of its own follows the texture it wears. Only when no texture carries a color: the
		// color a grey texture's shape's emissive gives it (a cloud tile), then a light shape of its own. Read through the game's own
		// model loader, once per model; none on VR (the loader's address is SE / AE only) or when nothing in it carries a color -
		// the caller keeps the table's color then. A star (a_star: by its record or its model) never takes a light shape's color - it
		// wears its body's color (ColorSum::Body), whatever light a replacer hangs in it; a_gem: a star's gem instead, the colored
		// part of its textures (ColorSum::Result)
		std::optional<Gems::Rgb> ModelColor(std::string_view a_model, bool a_star, bool a_gem = false)
		{
			static std::map<std::tuple<std::string, bool, bool>, std::optional<Gems::Rgb>> read;
			if (REL::Module::IsVR() || a_model.empty()) {
				return std::nullopt;
			}
			const auto [it, added] = read.try_emplace({ Gems::NormalPath(a_model), a_star, a_gem });
			if (!added) {
				return it->second;
			}
			RE::NiPointer<RE::NiNode> root;
			const std::string         path(a_model);
			if (RE::BSModelDB::Demand(path.c_str(), root, RE::BSModelDB::DBTraits::ArgsType{}) != RE::BSResource::ErrorCode::kNone || !root) {
				return std::nullopt;
			}
			// each texture decoded once; it counts as glowing when ANY shape wearing it glows, whichever shape came first
			struct Texture
			{
				Gems::ColorSum sum;
				bool           read{ false }, glows{ false };
			};
			std::unordered_map<std::string, Texture> textures;
			Gems::ColorSum                           ownLight, greyGlow;
			RE::BSVisit::TraverseScenegraphGeometries(root.get(), [&](RE::BSGeometry* a_geometry) {
				if (const auto* light = OwnLightShape(a_geometry)) {
					ownLight.AddShaderColor(light->baseColor.red, light->baseColor.green, light->baseColor.blue);
					return RE::BSVisit::BSVisitControl::kContinue;
				}
				const char* diffuse = DiffuseOf(a_geometry);
				if (!diffuse || !*diffuse || Gems::IsNormalMap(diffuse)) {
					return RE::BSVisit::BSVisitControl::kContinue;
				}
				auto*       lit = netimmerse_cast<RE::BSLightingShaderProperty*>(a_geometry->GetGeometryRuntimeData().shaderProperty.get());
				const auto* e = lit ? lit->emissiveColor : nullptr;
				const bool  glows = e && lit->emissiveMult > 0.0f && (std::max)({ e->red, e->green, e->blue }) > 0.0f;
				auto [tex, fresh] = textures.try_emplace(Lower(diffuse));
				if (fresh && !(tex->second.read = AddTexturePixels(diffuse, tex->second.sum))) {
					SKSE::log::info("gems: {} - its texture {} could not be read", a_model, diffuse);
				}
				tex->second.glows = tex->second.glows || glows;
				if (glows && tex->second.read && tex->second.sum.Colorless()) {
					greyGlow.AddShaderColor(e->red, e->green, e->blue);
				}
				return RE::BSVisit::BSVisitControl::kContinue;
			});
			Gems::ColorSum glowing, all, body;
			for (const auto& [name, tex] : textures) {
				if (tex.read) {
					all.Add(tex.sum);
					(tex.glows ? glowing : body).Add(tex.sum);
				}
			}
			// a star wears its body's color as a whole - the textures that do not glow, else all of them - never its stripes'
			if (a_star || Gems::StarOf(a_model) != Gems::StarModel::kNone) {
				const auto whole = body.Body();
				const auto metal = whole ? whole : all.Body();
				const auto gem = all.Result();
				// both come from this one load, so the other reading is kept too
				read.insert_or_assign({ std::get<0>(it->first), a_star, !a_gem }, a_gem ? metal : gem);
				return it->second = a_gem ? gem : metal;
			}
			it->second = Gems::ModelColorOf(glowing, all, greyGlow, ownLight);
			return it->second;
		}

		// the gem mod whose author has not allowed this mod to light it yet, when a_model or one of its diffuse textures is that
		// mod's file - such a gem stays unlit until the permission comes; once per model
		std::optional<std::string_view> BlockedBy(std::string_view a_model)
		{
			static std::unordered_map<std::string, std::optional<std::string_view>> read;
			if (a_model.empty()) {
				return std::nullopt;
			}
			const auto [it, added] = read.try_emplace(Gems::NormalPath(a_model));
			if (!added) {
				return it->second;
			}
			auto& found = it->second;
			if ((found = Gems::BlockedModOfPath(it->first))) {
				return found;
			}
			std::vector<std::uint8_t> nif;
			if (!ReadGameFile(a_model, "meshes", [&](std::span<const std::uint8_t> a_piece) { nif.insert(nif.end(), a_piece.begin(), a_piece.end()); }) || nif.empty()) {
				return found;
			}
			if ((found = Gems::BlockedModOf(Gems::Fingerprint(nif)))) {
				return found;
			}
			// the color textures the model names (read off its bytes, so VR is covered too)
			for (const auto& texture : Gems::TexturesNamed(nif)) {
				if (Gems::ColorTexture(texture) && (found = BlockedTexture(texture))) {
					break;
				}
			}
			return found;
		}

		struct ModelFiles
		{
			std::vector<std::uint64_t> prints;    // its color textures' (the winning files, in the order it names them), then its own
			std::vector<std::string>   textures;  // every texture path it names (TexturePath form)
		};

		// once per model
		const ModelFiles& FilesOf(std::string_view a_model)
		{
			static std::unordered_map<std::string, ModelFiles> read;
			const auto [it, added] = read.try_emplace(Gems::NormalPath(a_model));
			if (!added) {
				return it->second;
			}
			std::vector<std::uint8_t> nif;
			if (!ReadGameFile(a_model, "meshes", [&](std::span<const std::uint8_t> a_piece) { nif.insert(nif.end(), a_piece.begin(), a_piece.end()); }) || nif.empty()) {
				return it->second;
			}
			for (const auto& texture : Gems::TexturesNamed(nif)) {
				it->second.textures.push_back(Gems::TexturePath(texture));
				if (const auto print = Gems::ColorTexture(texture) ? TexturePrint(texture) : std::nullopt) {
					it->second.prints.push_back(*print);
				}
			}
			it->second.prints.push_back(Gems::Fingerprint(nif));
			return it->second;
		}

		const std::vector<std::uint64_t>& PrintsOf(std::string_view a_model) { return FilesOf(a_model).prints; }

		// the color a gem's picture shows, when one of its model's files is one a close picture of that gem has read
		// (GemSeenColors.h) - for a named quest gem (a_named: its record's id) its own row first, then the plain gem's
		std::optional<Gems::Rgb> SeenColor(std::string_view a_model, std::uint32_t a_named = 0)
		{
			if (a_model.empty()) {
				return std::nullopt;
			}
			const auto& prints = PrintsOf(a_model);
			if (a_named) {
				for (const auto print : prints) {
					if (const auto seen = Gems::NamedSeenColorOf(a_named, print)) {
						return seen;
					}
				}
			}
			for (const auto print : prints) {
				if (const auto seen = Gems::SeenColorOf(print)) {
					return seen;
				}
			}
			return std::nullopt;
		}

		// the color textures a gem actually wears, off its loaded model: a runtime patcher or a pack can point it elsewhere than its
		// file names. Once per model; none on VR (the loader's address is SE / AE only)
		const std::vector<std::uint64_t>& WornPrintsOf(std::string_view a_model)
		{
			static std::unordered_map<std::string, std::vector<std::uint64_t>> read;
			const auto [it, added] = read.try_emplace(Gems::NormalPath(a_model));
			if (!added || a_model.empty() || REL::Module::IsVR()) {
				return it->second;
			}
			RE::NiPointer<RE::NiNode> root;
			const std::string         path(a_model);
			if (RE::BSModelDB::Demand(path.c_str(), root, RE::BSModelDB::DBTraits::ArgsType{}) != RE::BSResource::ErrorCode::kNone || !root) {
				return it->second;
			}
			auto& worn = it->second;
			RE::BSVisit::TraverseScenegraphGeometries(root.get(), [&worn](RE::BSGeometry* a_geometry) {
				const char* diffuse = OwnLightShape(a_geometry) ? nullptr : DiffuseOf(a_geometry);
				const auto  print = diffuse && *diffuse && Gems::ColorTexture(diffuse) ? TexturePrint(diffuse) : std::nullopt;
				if (print && std::ranges::find(worn, *print) == worn.end()) {
					worn.push_back(*print);
				}
				return RE::BSVisit::BSVisitControl::kContinue;
			});
			return worn;
		}

		// a pack or a patcher dresses this gem in something else than its own files: the rows of those files do not hold for it. The game's own
		// gems keep his set whatever dresses them
		bool PackOnTop(std::string_view a_model)
		{
			const auto& named = PrintsOf(a_model);
			return !a_model.empty() && !Gems::GameFilesIn(named) && !Gems::WearsNamed(named, WornPrintsOf(a_model));
		}

		// the color measured off the gem's own pictures, by what it wears (GemMath.h MeasuredColorWorn; the game's gems MeasuredPairColor)
		std::optional<Gems::Rgb> MeasuredColor(std::string_view a_model)
		{
			if (a_model.empty()) {
				return std::nullopt;
			}
			// the game's own gems keep their set, but for a pack measured on them (Vanilla PBR's set): only this model's row in that
			// texture counts there, never a row another model's take left on the texture
			const auto& named = PrintsOf(a_model);
			const auto& worn = WornPrintsOf(a_model);
			if (!Gems::GameFilesIn(named)) {
				return Gems::MeasuredColorWorn(named, worn);
			}
			return Gems::WearsNamed(named, worn) ? Gems::MeasuredColorIn(named) : Gems::MeasuredPairColor(named, worn);
		}

		// a color set by eye (GemMath.h kCairnEyeColors / kStarEyeColors, through a_of), by the files SeenColor reads
		std::optional<Gems::Rgb> EyeColor(std::string_view a_model, std::optional<Gems::Rgb> (*a_of)(std::uint64_t) noexcept)
		{
			for (const auto print : PrintsOf(a_model)) {
				if (const auto eye = a_of(print)) {
					return eye;
				}
			}
			return std::nullopt;
		}

		// the gem's own glow, when its first model file the glow table lists (GemGlowColors.h) says it differs from its light
		const Gems::GlowColor* GlowOf(std::string_view a_model)
		{
			if (a_model.empty()) {
				return nullptr;
			}
			for (const auto print : PrintsOf(a_model)) {
				if (const auto* glow = Gems::GlowColorOf(print)) {
					return glow;
				}
			}
			return nullptr;
		}

		// a game gem model laid out as the game's: its own glow (GemMath.h kGameGlows)
		std::optional<Gems::Rgb> GameGlow(std::string_view a_model)
		{
			const auto& files = FilesOf(a_model);
			return files.prints.empty() ? std::nullopt : Gems::GameGlowOf(a_model, files.textures, files.prints);
		}

		// a look's own glow, from a glow table row (none: the look keeps only its color)
		void SetGlow(Gems::Look& a_look, const Gems::GlowColor* a_glow) noexcept
		{
			a_look.glow = a_glow ? std::optional(Gems::Rgb{ a_glow->r, a_glow->g, a_glow->b }) : std::nullopt;
			a_look.glowAlways = a_glow && a_glow->always;
		}

		// the diffuse textures a record's own texture swaps (MODS) put on its model: Andrealletius Soul Gem Overhaul's Solar and
		// Astral gems wear the game's models in textures of their own, so a color read off the model alone would be the game's
		[[nodiscard]] std::vector<std::string> SwappedDiffuses(const RE::TESForm* a_form)
		{
			std::vector<std::string> out;
			const auto*              swap = a_form ? a_form->As<RE::TESModelTextureSwap>() : nullptr;
			if (!swap || !swap->alternateTextures) {
				return out;
			}
			for (const auto& alt : std::span(swap->alternateTextures, swap->numAlternateTextures)) {
				const char* diffuse = alt.textureSet ? alt.textureSet->GetTexturePath(RE::BSTextureSet::Textures::kDiffuse) : nullptr;
				if (diffuse && *diffuse && !Gems::IsNormalMap(diffuse)) {
					out.emplace_back(diffuse);
				}
			}
			return out;
		}

		// the gem mod waiting on its author's permission whose texture a record swaps onto its model, if any
		// once per set of textures: a gem mod's many records share a few texture sets
		std::optional<std::string_view> BlockedSwap(const std::vector<std::string>& a_textures)
		{
			static std::map<std::vector<std::string>, std::optional<std::string_view>> read;
			const auto [it, added] = read.try_emplace(a_textures);
			if (added) {
				for (const auto& texture : a_textures) {
					if ((it->second = BlockedTexture(texture))) {
						break;
					}
				}
			}
			return it->second;
		}

		// the fingerprints of swapped textures, once per set (the picture row and the glow row are both looked up by them)
		const std::vector<std::uint64_t>& SwapPrints(const std::vector<std::string>& a_textures)
		{
			static std::map<std::vector<std::string>, std::vector<std::uint64_t>> read;
			const auto [it, added] = read.try_emplace(a_textures);
			if (added) {
				for (const auto& texture : a_textures) {
					if (const auto print = TexturePrint(texture)) {
						it->second.push_back(*print);
					}
				}
			}
			return it->second;
		}

		// the color measured off a texture-set gem's own pictures: this model in that texture where sizes sharing it read apart, else
		// that texture's own row (gem color measure.py TXST_PICKS, New Filled Soul Gems)
		std::optional<Gems::Rgb> SwapMeasured(std::string_view a_model, const std::vector<std::string>& a_textures)
		{
			const auto& swapped = SwapPrints(a_textures);
			if (const auto pair = Gems::MeasuredPairColor(PrintsOf(a_model), swapped)) {
				return pair;
			}
			return Gems::MeasuredColorIn(swapped);
		}

		std::optional<Gems::Rgb> SwapColorOnce(const std::vector<std::string>& a_textures);

		// the color swapped textures show: a picture row of one of them first, else their pixels (ColorSum); once per set of textures
		std::optional<Gems::Rgb> SwapColor(const std::vector<std::string>& a_textures)
		{
			static std::map<std::vector<std::string>, std::optional<Gems::Rgb>> read;
			const auto [it, added] = read.try_emplace(a_textures);
			if (added) {
				it->second = SwapColorOnce(a_textures);
			}
			return it->second;
		}

		std::optional<Gems::Rgb> SwapColorOnce(const std::vector<std::string>& a_textures)
		{
			for (const auto print : SwapPrints(a_textures)) {
				if (const auto seen = Gems::SeenColorOf(print)) {
					return seen;
				}
			}
			Gems::ColorSum all;
			for (const auto& texture : a_textures) {
				Gems::ColorSum one;
				if (AddTexturePixels(texture, one)) {
					all.Add(one);
				}
			}
			return all.Result();
		}

		// the own glow swapped textures show, when the glow table lists one of them
		const Gems::GlowColor* SwapGlow(const std::vector<std::string>& a_textures)
		{
			for (const auto print : SwapPrints(a_textures)) {
				if (const auto* glow = Gems::GlowColorOf(print)) {
					return glow;
				}
			}
			return nullptr;
		}

		// one more of a_name in a name -> count list (kept in the order first seen)
		void CountName(std::vector<std::pair<std::string, std::size_t>>& a_list, std::string_view a_name)
		{
			const auto it = std::ranges::find(a_list, a_name, &std::pair<std::string, std::size_t>::first);
			if (it == a_list.end()) {
				a_list.emplace_back(std::string(a_name), 1);
			} else {
				++it->second;
			}
		}

		[[nodiscard]] Gems::Kind KindOfCapacity(RE::SOUL_LEVEL a_level) noexcept
		{
			switch (a_level) {
			case RE::SOUL_LEVEL::kPetty:
				return Gems::Kind::kPetty;
			case RE::SOUL_LEVEL::kLesser:
				return Gems::Kind::kLesser;
			case RE::SOUL_LEVEL::kCommon:
				return Gems::Kind::kCommon;
			case RE::SOUL_LEVEL::kGreater:
				return Gems::Kind::kGreater;
			default:
				return Gems::Kind::kGrand;
			}
		}

		[[nodiscard]] bool Loaded(RE::TESDataHandler* a_dh, std::string_view a_plugin)
		{
			return a_dh->LookupLoadedModByName(a_plugin) || a_dh->LookupLoadedLightModByName(a_plugin);
		}

		// the other light mods in this game, read once at data load
		struct Others
		{
			bool   lightPlacer{ false }, reLight{ false };
			Claims claims;
		};

		// a gem this plugin lights is kept. One a Light Placer file lights is counted and named: the menu's choice of whose light decides
		// at each look, off what really hangs on it; one this mod's own RE::Light files light is left to RE::Light (Gems::OwnerOf)
		bool Take(const RE::TESBoundObject* a_form, std::string_view a_model, const Gem& a_gem, const Others& a_others)
		{
			if (const auto mod = BlockedBy(a_model)) {
				CountName(gBlocked, *mod);
				return false;
			}
			std::string mod;
			const auto  claim = a_others.lightPlacer ? Claimed(a_others.claims, a_form, a_model, mod) : Gems::Claim::kNone;
			const auto  owner = Gems::OwnerOf(a_model, a_gem.look.family, claim, a_others.reLight);
			if (owner != Gems::Owner::kThisMod) {
				++gOtherLighters[static_cast<std::size_t>(owner)];
			}
			if (owner == Gems::Owner::kReLight) {
				return false;
			}
			auto gem = a_gem;
			gem.owner = owner;
			if (owner != Gems::Owner::kThisMod && !mod.empty()) {
				gem.ownerName = &*gOwnerNames.insert(mod).first;
				CountName(gLitBy, mod);
			}
			gGems.insert_or_assign(a_form, std::move(gem));
			return true;
		}

		// New Filled Soul Gems (Nexus 118160) dresses the game's gem models in its pink through three texture sets: on the filled gems
		// (its main file) or on the empty ones (its optional New Empty file). The menu moves that look between
		// them, whichever file is installed. Each record's model and the shape its set dresses, as both of its plugins write them
		struct PinkGem
		{
			RE::FormID  id{ 0 };
			bool        empty{ false };
			std::size_t set{ 0 };  // the set's place in PinkSets
			const char* model{ "" };
			const char* shape{ "" };
		};
		constexpr std::array<PinkGem, 13> kPinkGems{ {
			{ 0x2E4E3, false, 0, "Clutter\\SoulGem\\SoulGemPetty01.nif", "SoulGemPetty01" },
			{ 0x2E4E5, false, 0, "Clutter\\SoulGem\\SoulGemLesser01.nif", "SoulGemLesser" },
			{ 0x2E4F3, false, 0, "Clutter\\SoulGem\\SoulGemCommon01.nif", "SoulGemCommon" },
			{ 0x2E4FB, false, 1, "Clutter\\SoulGem\\SoulGemGreater01.nif", "SoulGemGreat" },
			{ 0x2E4FF, false, 1, "Clutter\\SoulGem\\SoulGemGrand01.nif", "SoulGemGrand" },
			{ 0x2E504, false, 2, "Clutter\\SoulGem\\SoulGemBlack01.nif", "SoulGemBlack01" },
			{ 0x2E4E2, true, 0, "Clutter\\SoulGem\\SoulGemPetty01.nif", "SoulGemPetty01" },
			{ 0x2E4E4, true, 0, "Clutter\\SoulGem\\SoulGemLesser01.nif", "SoulGemLesser" },
			{ 0x2E4E6, true, 0, "Clutter\\SoulGem\\SoulGemCommon01.nif", "SoulGemCommon" },
			{ 0x2E4F4, true, 1, "Clutter\\SoulGem\\SoulGemGreater01.nif", "SoulGemGreat" },
			{ 0x2E4FC, true, 1, "Clutter\\SoulGem\\SoulGemGrand01.nif", "SoulGemGrand" },
			{ 0x2E500, true, 2, "Clutter\\SoulGem\\SoulGemBlack01.nif", "SoulGemBlack01" },
			{ 0x43E26, true, 1, "Clutter\\SoulGem\\SoulGemGrand01.nif", "SoulGemGrand" },  // Wylandriah's, dressed by the New Empty file only
		} };

		// its two plugins and their three sets (common, grand, black); with both loaded the main file decides where the look starts
		struct PinkPlugin
		{
			const char*               name{ "" };
			std::array<RE::FormID, 3> sets{};
			bool                      empty{ false };
		};
		constexpr std::array<PinkPlugin, 2> kPinkPlugins{ { { "NewFilledSoulGems.esp", { 0xD62, 0xD63, 0xD64 }, false },
			{ "NewEmptySoulGems.esp", { 0x800, 0x801, 0x802 }, true } } };

		struct PinkSets
		{
			std::array<RE::BGSTextureSet*, 3> sets{};   // the sets a dress uses: the first loaded plugin's in kPinkPlugins
			std::vector<RE::BGSTextureSet*>   known{};  // every loaded plugin's sets: a swap with any of them is this pink
			bool                              found{ false }, installedOnEmpty{ false };
			std::atomic<bool>                 onEmpty{ false };  // where the look is now (the menu reads it on the render thread)
		};
		PinkSets gPink;

		// a New Filled record we light: its look bare and in the pink, so the menu moves the pink with no new reading
		struct PinkLooks
		{
			Gems::Look bare, dressed;
			bool       empty{ false };
		};
		std::unordered_map<const RE::TESBoundObject*, PinkLooks> gPinkLooks;
		std::unordered_set<RE::FormID>                           gPinkSet;  // the records PlacePink sets (another mod's are left out)

		void FindPink(RE::TESDataHandler* a_dh)
		{
			gPink.found = false;
			gPink.known.clear();
			for (const auto& p : kPinkPlugins) {
				if (!Loaded(a_dh, p.name)) {
					continue;
				}
				std::array<RE::BGSTextureSet*, 3> sets{};
				for (std::size_t i = 0; i < sets.size(); ++i) {
					sets[i] = a_dh->LookupForm<RE::BGSTextureSet>(p.sets[i], p.name);
				}
				if (std::ranges::find(sets, nullptr) != sets.end()) {
					SKSE::log::warn("New Filled Soul Gems: {} is loaded without its three texture sets - its pink stays where the file puts it", p.name);
					continue;
				}
				gPink.known.insert(gPink.known.end(), sets.begin(), sets.end());
				if (!gPink.found) {
					gPink.sets = sets;
					gPink.installedOnEmpty = p.empty;
					gPink.found = true;
				}
			}
		}

		[[nodiscard]] const PinkGem* PinkOf(const RE::TESForm* a_form)
		{
			const auto it = std::ranges::find(kPinkGems, a_form->GetFormID(), &PinkGem::id);
			return gPink.found && it != kPinkGems.end() ? &*it : nullptr;
		}

		[[nodiscard]] std::vector<std::string> PinkDiffuses(const PinkGem& a_gem)
		{
			const char* diffuse = gPink.sets[a_gem.set]->GetTexturePath(RE::BSTextureSet::Textures::kDiffuse);
			return diffuse && *diffuse ? std::vector<std::string>{ diffuse } : std::vector<std::string>{};
		}

		// one record's swap on (its pink set) or off. A loader thread reading it meanwhile sees the old swap or the new one: a new
		// entry is written into a fresh array while the count reads 0, never over a published one. A record another mod's model or
		// swaps win is left alone
		bool DressPink(const PinkGem& a_gem, bool a_on)
		{
			auto*       dh = RE::TESDataHandler::GetSingleton();
			auto*       form = dh ? dh->LookupForm(a_gem.id, "Skyrim.esm") : nullptr;
			auto*       swap = form && form->Is(RE::FormType::SoulGem) ? form->As<RE::TESModelTextureSwap>() : nullptr;
			const char* model = swap ? swap->GetModel() : nullptr;
			if (!swap || Gems::NormalPath(model ? model : "") != Gems::NormalPath(a_gem.model)) {
				return false;
			}
			std::atomic_ref<std::uint32_t> count(swap->numAlternateTextures);
			auto*                          array = swap->alternateTextures;
			const auto                     now = count.load(std::memory_order_acquire);
			// this pink only when the set, the shape and the index are all the gem's: another mod's swap with one of these sets is its own
			const bool pinkNow = now == 1 && array && std::ranges::find(gPink.known, array[0].textureSet) != gPink.known.end() &&
			                     array[0].index3D == 0 && Gems::Lower(array[0].name3D.c_str()) == Gems::Lower(a_gem.shape);
			if (now > 1 || (now == 1 && !pinkNow)) {
				return false;
			}
			// a plain gem gets its array too, at data load before any model loads: the menu's pick never turns a null pointer a loader has
			// read into a count of one
			if ((!a_on && array) || (pinkNow && array[0].textureSet == gPink.sets[a_gem.set])) {
				count.store(a_on ? 1 : 0, std::memory_order_release);
				return true;
			}
			// never an entry a loader may be reading: each dress a fresh array (a few bytes kept per menu change)
			// laid out as the game's own: the count stands in the 8 bytes before the first entry, and the record frees from there (Signatures 14833)
			auto* block = static_cast<std::uint64_t*>(RE::calloc(1, sizeof(std::uint64_t) + sizeof(RE::TESModelTextureSwap::AlternateTexture)));
			if (!block) {
				return false;
			}
			*block = 1;
			array = reinterpret_cast<RE::TESModelTextureSwap::AlternateTexture*>(block + 1);
			count.store(0, std::memory_order_release);
			array[0].textureSet = gPink.sets[a_gem.set];
			array[0].index3D = 0;
			array[0].name3D = a_gem.shape;
			// published only once the entry is whole: a loader that read the old count may follow the new pointer
			std::atomic_ref<RE::TESModelTextureSwap::AlternateTexture*>(swap->alternateTextures).store(array, std::memory_order_release);
			count.store(a_on ? 1 : 0, std::memory_order_release);
			return true;
		}

		void PlacePink(bool a_onEmpty)
		{
			std::size_t placed = 0, left = 0;
			for (const auto& g : kPinkGems) {
				if (DressPink(g, g.empty == a_onEmpty)) {
					gPinkSet.insert(g.id);
					++placed;
				} else {
					gPinkSet.erase(g.id);
					++left;
				}
			}
			gPink.onEmpty = a_onEmpty;
			SKSE::log::info("New Filled Soul Gems: its pink on the {} gems ({} record(s) set, {} left as another mod has them)", a_onEmpty ? "empty" : "filled",
				placed, left);
		}

		// main thread: the menu's pick onto the records and the looks of the gems we light; a gem already in view wears it when it
		// next loads, our light on it at once
		void ApplyPink()
		{
			if (!gPink.found) {
				return;
			}
			const bool onEmpty = Gems::PinkOnEmpty(SettingsNow().pink, gPink.installedOnEmpty);
			if (onEmpty == gPink.onEmpty.load()) {
				return;
			}
			PlacePink(onEmpty);
			for (const auto& [form, looks] : gPinkLooks) {
				if (const auto it = gGems.find(form); it != gGems.end() && gPinkSet.contains(form->GetFormID())) {
					it->second.look = looks.empty == onEmpty ? looks.dressed : looks.bare;
				}
			}
		}

		// items and pieces that are not soul gem records, known by their own model: a_items lets an item take a named gem's model
		// (the Soul Essence Gem) or a Paragon's; the Soul Cairn's pieces are an activator, a misc item and a furniture, never a static -
		// a static wearing one of their models is decor (a display)
		template <class T>
		std::size_t AddByModel(bool a_items, const Others& a_others)
		{
			std::size_t added = 0;
			auto*       dh = RE::TESDataHandler::GetSingleton();
			// the plain form list, never GetFormArray<T>(): that one reinterprets the game's TESForm pointers as T*, which is wrong
			// for a class whose form part does not sit at its start - a movable static's sits 0x20 in (BGSMovableStatic.h), and its
			// typed list crashed the game at data load (a call through a vtable read 0x20 off)
			for (auto* form : dh->GetFormArray(T::FORMTYPE)) {
				auto*       bound = form ? form->template As<RE::TESBoundObject>() : nullptr;
				const auto* model = bound ? form->template As<RE::TESModel>() : nullptr;
				const char* path = model ? model->GetModel() : nullptr;
				auto        look = path && *path ? Gems::LookOfModel(path, false) : std::nullopt;
				const bool  item = look && (look->family == Gems::Family::kNamed || look->family == Gems::Family::kParagon);
				if (!look || (look->family != Gems::Family::kSoulCairn && !(a_items && item))) {
					continue;
				}
				const auto tableRgb = look->rgb;
				if (const auto eye = look->kind == Gems::Kind::kCairn ? EyeColor(path, Gems::CairnEyeColorOf) : std::nullopt) {
					look->rgb = *eye;
				} else if (const auto seen = SeenColor(path)) {  // the color its lit-room picture shows
					look->rgb = *seen;
				}
				SetGlow(*look, GlowOf(path));
				// a set's colors are worn as given: the Cairn's pink, the Paragons' table (CS Light's until each is read off a still); a
				// color read off a picture is richened like every other gem's
				look->exact = look->rgb == Gems::kGameCairnRgb || (look->family == Gems::Family::kParagon && look->rgb == tableRgb);
				added += Take(bound, path, Gem{ *look, false, Gems::Owner::kThisMod, nullptr }, a_others) ? 1 : 0;
			}
			return added;
		}

		// displays (statics wearing a gem's or a Soul Cairn piece's model, or a copy RE::Light's keys reach) that RE::Light lights:
		// with RE::Light loaded their light is put out, since displays never get lit
		std::unordered_set<const RE::TESBoundObject*> gDisplays;
		std::atomic<std::size_t>                      gDisplaysDark{ 0 };
		constexpr const char*                         kReLightName = "RL";  // the name RE::Light gives every light it hangs

		template <class T>
		std::size_t AddDisplays()
		{
			std::size_t added = 0;
			for (auto* form : RE::TESDataHandler::GetSingleton()->GetFormArray(T::FORMTYPE)) {
				auto*       bound = form ? form->template As<RE::TESBoundObject>() : nullptr;
				const auto* model = bound ? form->template As<RE::TESModel>() : nullptr;
				const char* path = model ? model->GetModel() : nullptr;
				const bool  gemModel = path && *path && (Gems::LookOfModel(path, false) || Gems::ReLightKeyed(path));
				if (gemModel && !gGems.contains(bound)) {
					added += gDisplays.insert(bound).second ? 1 : 0;
				}
			}
			return added;
		}

		// RE::Light's light on a display's model goes out (culled, so nothing it would light is lit) - only RE::Light's: a light
		// another mod put there is that mod's; true when one was
		[[nodiscard]] bool DarkenDisplay(RE::NiAVObject* a_root)
		{
			bool dark = false;
			RE::BSVisit::TraverseScenegraphObjects(a_root, [&](RE::NiAVObject* a_object) {
				if (netimmerse_cast<RE::NiLight*>(a_object) && a_object->name == kReLightName) {
					if (!a_object->GetAppCulled()) {
						a_object->SetAppCulled(true);
					}
					dark = true;
				}
				return RE::BSVisit::BSVisitControl::kContinue;
			});
			return dark;
		}

		// ---------------------------------------------------------- the lights, main thread only
		// the soft pulse, run by the game itself: a dimmer controller on a light writes its fade, so nothing of ours runs per frame.
		// The game's calls as CommonLib-NG names them (pull request #477 by ItzIvy05, MIT; our pinned CommonLib has not got them) and
		// the controller set up as Ivy's Baked Goods sets up its own (GPL-3.0). Their address ids are SE / AE only: no pulse on VR
		namespace Dimmer
		{
			constexpr std::uint32_t kKeys = 9;  // straight lines along Gems::PulseAt's curve

			template <class T>
			[[nodiscard]] T* Made(REL::RelocationID a_id)
			{
				using func_t = T*();
				REL::Relocation<func_t> func{ a_id };
				return func();
			}

			// a looping dimmer on a_light, its keys still to be written; nullptr when the game could not make one
			[[nodiscard]] RE::NiPointer<RE::NiInterpController> Hang(RE::NiLight* a_light, float a_phase)
			{
				RE::NiPointer<RE::NiInterpController>  dimmer(Made<RE::NiInterpController>(RELOCATION_ID(72049, 73695)));
				RE::NiPointer<RE::NiFloatInterpolator> interpolator(Made<RE::NiFloatInterpolator>(RELOCATION_ID(71088, 72686)));
				RE::NiPointer<RE::NiFloatData>         data(Made<RE::NiFloatData>(RELOCATION_ID(71069, 72667)));
				if (!dimmer || !interpolator || !data) {
					return nullptr;
				}
				using keys_t = RE::NiFloatKey*(std::uint32_t);
				using replace_t = void(RE::NiFloatData*, RE::NiFloatKey*, std::uint32_t, RE::NiFloatData::KeyType);
				REL::Relocation<keys_t>    newKeys{ RELOCATION_ID(72540, 74222) };
				REL::Relocation<replace_t> replaceAnim{ RELOCATION_ID(71071, 72669) };
				replaceAnim(data.get(), newKeys(kKeys), kKeys, RE::NiFloatData::KeyType::kLink);
				interpolator->floatData = data;
				dimmer->SetInterpolator(interpolator.get(), 0);
				using Flag = RE::NiTimeController::Flag;
				dimmer->flags.reset(Flag::kCycleType_Mask);  // kCycleType_Loop is 0
				dimmer->flags.set(Flag::kAnimType_AppInit, Flag::kComputeScaledTime);
				dimmer->frequency = 1.0f;
				dimmer->phase = a_phase;
				dimmer->loKeyTime = 0.0f;
				dimmer->hiKeyTime = Gems::gTuning.pulseSeconds;
				dimmer->SetTarget(a_light);
				return dimmer;
			}
		}

		struct Kept
		{
			RE::NiPointer<RE::NiNode>             root;  // the gem's model
			RE::NiPointer<RE::NiPointLight>       light;
			RE::NiPointer<RE::BSLight>            bs;
			RE::NiPointer<RE::NiInterpController> dimmer;  // the soft pulse
			const Gem*                            gem{ nullptr };
			float                                 phase{ 0.0f };         // where its pulse starts, so gems side by side do not breathe as one
			float                                 wroteRadius{ -1.0f };  // Community Shaders rewrites the light's radius every frame
			bool                                  seen{ false };
		};
		std::unordered_map<RE::FormID, Kept> gKept;  // by the placed gem's form id
		std::atomic<std::size_t>             gCount{ 0 }, gMade{ 0 }, gPutOutNow{ 0 }, gWithGlow{ 0 };
		std::atomic<std::uint32_t>           gMainThread{ 0 };  // WatchGems', at data load
		std::atomic<std::uint32_t>           gChoices{ 0 };     // a bit per ColorChoice whose gem mod is loaded (the menu offers it)
		// a look has met another light no Light Placer file names, or a gem with only its model's own light: the menu offers their switches
		std::atomic<bool> gUnnamedLightSeen{ false }, gModelLightSeen{ false };
		// the gems near her left to another mod's light at the last look, for the menu (drawn on the render thread): by the mod
		// whose Light Placer file lights them, or by the look whose model carries its own light
		std::mutex                                       gLeftLock;
		std::vector<std::pair<std::string, std::size_t>> gLeftByMod, gLeftByModel;  // gLeftLock

		// a light of another mod taken out, with what gives it back as it was. Its place in the scene is never kept: a removed place something
		// still holds keeps lighting every floor it touched (measured). Light Placer writes a light's culled flag back itself, never the place
		struct PutOutLight
		{
			RE::NiPointer<RE::NiAVObject>            object;
			const RE::BSLight*                       queued{ nullptr };  // only compared: the place this took out, while its removal may still be queued
			bool                                     tookOut{ false };
			RE::ShadowSceneNode::LIGHT_CREATE_PARAMS made{};                 // the values its place was made with, read off that place
			const RE::NiAVObject*                    restricted{ nullptr };  // only compared: given back only while it is still above the light
			bool                                     wasOut{ false };
		};

		// what ShadowSceneNode::AddLight (106326) made a place from, read back off the place, so the light goes back as the same light:
		// a shadow light's kind comes from its fov (a spot below pi, a hemisphere below two pi, else all round), a spot keeps the tangent
		// of its half angle, its falloff and near distance, every shadow light its depth bias and scene graph index (Signatures sheet)
		[[nodiscard]] RE::ShadowSceneNode::LIGHT_CREATE_PARAMS MadeWith(RE::BSLight* a_place)
		{
			RE::ShadowSceneNode::LIGHT_CREATE_PARAMS params{};
			params.dynamic = a_place->dynamic;
			params.shadowLight = a_place->IsShadowLight();
			params.portalStrict = a_place->portalStrict;
			params.affectLand = a_place->affectLand;
			params.affectWater = a_place->affectWater;
			params.neverFades = a_place->lodFade;
			params.fov = 1.0f;
			params.falloff = 1.0f;
			params.nearDistance = 5.0f;
			params.depthBias = 1.0f;
			params.lensFlareData = a_place->lensFlareData;
			if (!params.shadowLight) {
				return params;  // a plain light's place reads none of the shadow values
			}
			auto* shadow = static_cast<RE::BSShadowLight*>(a_place);
			if (REL::Module::IsVR()) {
				params.depthBias = shadow->GetVRRuntimeData().shadowBiasScale;
				params.sceneGraphIndex = shadow->GetVRRuntimeData().sceneGraphIndex;
			} else {
				params.depthBias = shadow->GetRuntimeData().shadowBiasScale;
				params.sceneGraphIndex = shadow->GetRuntimeData().sceneGraphIndex;
			}
			if (shadow->GetIsFrustumLight()) {
				const auto& spot = static_cast<RE::BSShadowFrustumLight*>(shadow)->GetShadowFrustumLightRuntimeData();
				params.fov = 2.0f * std::atan(spot.semiWidth);
				params.falloff = spot.falloff;
				params.nearDistance = spot.nearDistance;
			} else {
				params.fov = shadow->GetIsOmniLight() ? RE::NI_TWO_PI : RE::NI_PI;
			}
			return params;
		}

		// a gem reference loaded in the world, known from its load event (or a walk). What other lights hang on it is read when it
		// loads and once more (kLooksAtLoad), then never again until its model is rebuilt
		struct TrackedGem
		{
			RE::NiPointer<RE::NiNode>                  root;
			std::vector<RE::NiPointer<RE::NiAVObject>> others;
			std::vector<PutOutLight>                   putOut;
			int                                        looks{ 0 };
			bool                                       keepOut{ false };
			bool                                       placed{ false };  // one of the others is a light a mod hung on it, not only its model's own
			bool                                       relit{ false };   // placed in a cell again: its owner may have put a light back in the place we took it from
			bool                                       hadModel{ false };
		};
		std::unordered_map<RE::FormID, TrackedGem> gNearGems;  // the main thread's
		// main thread: gems whose put-out light was still being removed at a pre-load - only those lights and the gem's 3D by address,
		// so no 3D of the old world is held past the load
		std::unordered_map<RE::FormID, std::pair<const RE::NiAVObject*, TrackedGem>> gGiveBackAfterLoad;
		constexpr int                                                                kLooksAtLoad = 2;
		// a gem whose load event came before its model is looked for this many looks more, then left to the next walk
		constexpr int kWaitLooks = 300;
		int           gWaitLooks = 0;
		// a light to go back whose removal is still queued: looked at this many looks more, and when a menu closes (the queue may wait out a pause)
		int               gGiveBackLooks = 0;
		std::atomic<bool> gGiveBackWaits{ false };

		// what happened since the last look, from the event sinks (any thread): an id and nothing else is kept
		struct Noted
		{
			RE::FormID id{ 0 };
			// relit: placed in a cell again with its model in - Light Placer puts its light back in the scene there
			bool loaded{ false }, display{ false }, relit{ false };
		};
		std::mutex                     gNotedLock;
		std::vector<Noted>             gNoted;  // gNotedLock
		std::atomic<bool>              gLookQueued{ false }, gWalkWanted{ false }, gAgainQueued{ false };
		std::atomic<std::size_t>       gLooks{ 0 }, gWalks{ 0 }, gNoModelYet{ 0 }, gTrackedNow{ 0 };
		std::vector<RE::FormID>        gDisplaysAgain;  // the main thread's: RE::Light hangs its light in its own load hook, before or after our look
		std::unordered_set<RE::FormID> gDarkDisplays;   // the main thread's

		void Drop(Kept& a_kept, RE::ShadowSceneNode* a_scene)
		{
			a_kept.dimmer.reset();
			SceneTakeOff::TakeOff(a_scene, a_kept.bs);
			if (a_kept.light && a_kept.light->parent) {
				a_kept.light->parent->DetachChild(a_kept.light.get());
			}
			a_kept = {};
		}

		void DropAll(RE::ShadowSceneNode* a_scene)
		{
			for (auto& [id, kept] : gKept) {
				Drop(kept, a_scene);
			}
			gKept.clear();
			gCount = 0;
		}

		// the main thread's, at a gem's release: our light goes with the model (Light Placer's lights leave in the game's removal call)
		// - left to the next look, a light Open Shaders made a shadow light shone those frames with no gem round it, a flash of its color
		void DropNow(RE::FormID a_id)
		{
			const auto it = gKept.find(a_id);
			if (it == gKept.end()) {
				return;
			}
			Drop(it->second, RE::BSShaderManager::State::GetSingleton().shadowSceneNode[0]);
			gKept.erase(it);
			gCount = gKept.size();
		}

		// the settings onto the light: its color, strength and reach, and the keys the game's dimmer moves its fade along
		void Follow(Kept& a_kept, const Gems::Settings& a_s)
		{
			const auto& look = a_kept.gem->look;
			const auto  shownAt = [&](float a_pulse) { return Gems::ShownAt(look.kind, InverseSquare(), LightingFound() == Lighting::kVanilla, a_s, a_pulse); };
			const auto  shown = shownAt(1.0f);
			auto&       data = a_kept.light->GetLightRuntimeData();
			const auto  rgb = Gems::ColorAt(look, a_s);
			data.diffuse = { rgb[0] / 255.0f, rgb[1] / 255.0f, rgb[2] / 255.0f };
			data.fade = shown.fade;
			if (a_kept.wroteRadius != shown.radius) {
				a_kept.wroteRadius = shown.radius;
				data.radius = { shown.radius, shown.radius, Gems::kGemSize };
				a_kept.light->SetLightAttenuation(shown.radius);
			}
			if (InverseSquare()) {
				Isl::SetOwn(a_kept.light.get(), shown.cutoff);  // after SetLightAttenuation, which writes the same words
			} else if (LightLimitFix()) {
				Isl::SetOwnLinear(a_kept.light.get());
			} else {
				data.ambient = { data.diffuse.red * kAmbient, data.diffuse.green * kAmbient, data.diffuse.blue * kAmbient };
			}
			if (!a_s.pulse || REL::Module::IsVR()) {
				if (a_kept.dimmer) {
					a_kept.dimmer->Stop();
				}
				return;
			}
			if (!a_kept.dimmer) {
				a_kept.dimmer = Dimmer::Hang(a_kept.light.get(), a_kept.phase);
			}
			auto* interpolator = a_kept.dimmer ? netimmerse_cast<RE::NiFloatInterpolator*>(a_kept.dimmer->GetInterpolator(0)) : nullptr;
			auto* keys = interpolator && interpolator->floatData ? interpolator->floatData->keys : nullptr;
			if (keys) {
				for (std::uint32_t i = 0; i < Dimmer::kKeys; ++i) {
					const float at = Gems::gTuning.pulseSeconds * static_cast<float>(i) / static_cast<float>(Dimmer::kKeys - 1);
					keys[i].SetTime(at);
					keys[i].SetValue(shownAt(Gems::PulseAt(at)).fade);
				}
				a_kept.dimmer->Start(0.0f);
			}
		}

		// a_light's front axis (its X column) kept straight down whatever way its gem lies, as Creatures turns its own. The game draws an omni
		// shadow as two halves that meet on the plane square to that axis (Signatures 231, 232): on a gem lying askew that plane runs over
		// the ground a few units under the light and leaves false shadows where the halves meet. Main thread
		void FaceDown(RE::NiLight* a_light)
		{
			static const RE::NiMatrix3 down{ RE::NiPoint3{ 0.0f, 0.0f, 1.0f }, RE::NiPoint3{ 0.0f, 1.0f, 0.0f }, RE::NiPoint3{ -1.0f, 0.0f, 0.0f } };
			const auto*                parent = a_light->parent;
			if (!parent) {
				return;
			}
			const auto local = parent->world.rotate.Transpose() * down;
			if (a_light->local.rotate != local) {
				a_light->local.rotate = local;
				a_light->world.rotate = down;
			}
		}

		[[nodiscard]] bool Make(Kept& a_kept, RE::NiNode* a_root, RE::ShadowSceneNode* a_scene, const Gems::Settings& a_s)
		{
			auto* light = CloneLight();
			if (!light) {
				return false;
			}
			light->name = kName;
			a_root->AttachChild(light, true);
			a_kept.light.reset(light);
			a_kept.root.reset(a_root);
			Follow(a_kept, a_s);
			FaceDown(light);
			RE::NiUpdateData update{};
			light->Update(update);
			auto* bs = AddToScene(a_scene, light, ShadowSystem());
			// a scene that refuses a shadow light (its shadow lights all taken) still takes the plain one: the gem stays lit
			if (!bs && ShadowSystem()) {
				bs = AddToScene(a_scene, light, false);
			}
			if (!bs) {
				a_kept.dimmer.reset();
				a_root->DetachChild(light);
				a_kept.light.reset();
				a_kept.root.reset();
				return false;
			}
			a_kept.bs.reset(bs);
			++gMade;
			return true;
		}

		// every other light on this placed gem: one another mod hung under it (Light Placer's, RE::Light's) and a shape whose texture
		// makes a light in this game - on ENB an ENB light texture (fxglowENB, glowsoft01_enbl ...; a shape only NAMED
		// "EnbParticleLight..." over a plain texture lights nothing there), on Community Shaders a texture a particle-light config
		// names. A claim alone is no light: a file may claim a gem it does not light here, so the node says
		[[nodiscard]] std::vector<RE::NiPointer<RE::NiAVObject>> OtherLights(RE::NiAVObject* a_root, Lighting a_lighting, bool a_ownLights)
		{
			std::vector<RE::NiPointer<RE::NiAVObject>> out;
			RE::BSVisit::TraverseScenegraphObjects(a_root, [&](RE::NiAVObject* a_object) {
				if (netimmerse_cast<RE::NiLight*>(a_object)) {
					if (a_object->name != kName) {
						out.emplace_back(a_object);
					}
					return RE::BSVisit::BSVisitControl::kContinue;
				}
				if (a_ownLights) {
					const auto texture = EffectTexture(a_object);
					const bool own = a_lighting == Lighting::kEnb ? std::ranges::find(kEnbLightTextures, texture) != kEnbLightTextures.end() :
					                                                !texture.empty() && gParticleTextures.contains(texture);
					if (own) {
						out.emplace_back(a_object);
					}
				}
				return RE::BSVisit::BSVisitControl::kContinue;
			});
			return out;
		}

		// the other lights on a gem out. A light's place in the scene goes with it, so a mod that writes its light's culled flag back
		// every frame (Light Placer, from its conditions) cannot show it again, and nothing of ours has to keep culling it. A light
		// out already is looked at again: Light Placer puts the same light back in the scene when the gem is placed in a cell
		void PutOut(TrackedGem& a_gem, RE::ShadowSceneNode* a_scene)
		{
			for (const auto& other : a_gem.others) {
				auto out = std::ranges::find(a_gem.putOut, other, &PutOutLight::object);
				if (out == a_gem.putOut.end()) {
					a_gem.putOut.emplace_back().object = other;
					out = a_gem.putOut.end() - 1;
					out->wasOut = other->GetAppCulled();
				}
				other->SetAppCulled(true);
				auto* light = netimmerse_cast<RE::NiLight*>(other.get());
				auto* bs = light ? a_scene->GetLight(light) : nullptr;
				// a removal of ours still queued is the same place: never removed twice, unless its owner has just put it back
				if (!bs) {
					out->queued = nullptr;  // its removal has run: a new place at the same address is not this one
				}
				if (bs && (a_gem.relit || bs != out->queued)) {
					out->queued = bs;
					out->tookOut = true;
					out->made = MadeWith(bs);
					out->restricted = bs->objectNode.get();
					SceneTakeOff::TakeOff(a_scene, RE::NiPointer<RE::BSLight>(bs));
					gGiveBackLooks = kWaitLooks;  // a light the scene keeps refusing may have used them up
				}
			}
			a_gem.relit = false;
		}

		// each as it was - only while the gem still wears that model: a light of an old model would come back as a ghost
		// true when one could not go back yet: its removal is still queued (a light added before that runs stays dark), or the scene refused it
		[[nodiscard]] bool GiveBack(TrackedGem& a_gem, RE::ShadowSceneNode* a_scene)
		{
			bool waiting = false;
			std::erase_if(a_gem.putOut, [&](const PutOutLight& out) {
				out.object->SetAppCulled(out.wasOut);
				auto*       light = netimmerse_cast<RE::NiLight*>(out.object.get());
				const auto* now = light ? a_scene->GetLight(light) : nullptr;
				if (now && now == out.queued) {
					waiting = true;
					return false;
				}
				// its owner may have put it back itself meanwhile (Light Placer, at the gem's placing): never a second place
				if (out.tookOut && light && !now) {
					auto params = out.made;
					// its restricted node is held by nothing of ours: passed again only while it is still one of the light's parents
					for (const RE::NiAVObject* up = light->parent; up && out.restricted; up = up->parent) {
						if (up == out.restricted) {
							params.restrictedNode = const_cast<RE::NiAVObject*>(up);
							break;
						}
					}
					// refused (a shadow light while every shadow place is taken): kept, and tried again once places are free
					if (!a_scene->AddLight(light, params)) {
						waiting = true;
						return false;
					}
				}
				return true;
			});
			return waiting;
		}

		// true when another look should try again what GiveBack could not give back yet
		[[nodiscard]] bool GiveBackAgain(bool a_waits)
		{
			if (!a_waits) {
				gGiveBackWaits.store(false, std::memory_order_relaxed);
				return false;
			}
			if (!gGiveBackWaits.exchange(true, std::memory_order_relaxed)) {
				gGiveBackLooks = kWaitLooks;
			}
			if (gGiveBackLooks <= 0) {
				return false;
			}
			--gGiveBackLooks;
			return true;
		}

		// a gem on show is never lit (displays never get lit): a placed gem wearing a display script - Legacy of the Dragonborn's
		// museum shows the real Azura's Star and Black Star through dbm_dynamicdisplayscript, enabled once donated. A gem left
		// lying about carries no such script (the College's carry defaultDisableHavokOnLoad). The same check runs on VR (Papyrus
		// Extender's VR build reads this table the same way); Legacy's own displays are also known by their place
		// (Gems::KnownDisplay), for the moment before their script is bound
		std::atomic<std::size_t> gOnShowNow{ 0 };

		[[nodiscard]] bool OnShow(const RE::TESObjectREFR* a_ref)
		{
			if (const auto* file = a_ref->GetFile(0); file && Gems::KnownDisplay(file->GetFilename(), a_ref->GetLocalFormID())) {
				return true;
			}
			auto* vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
			auto* policy = vm ? vm->GetObjectHandlePolicy() : nullptr;
			if (!policy) {
				return false;
			}
			const auto          handle = policy->GetHandleForObject(static_cast<RE::VMTypeID>(RE::FormType::Reference), a_ref);
			RE::BSSpinLockGuard locker(vm->attachedScriptsLock);
			const auto          found = vm->attachedScripts.find(handle);
			return found != vm->attachedScripts.end() && std::ranges::any_of(found->second, [](const auto& a_script) {
				const auto* type = a_script.get() ? a_script.get()->GetTypeInfo() : nullptr;
				return type && Gems::IsDisplayScript(type->GetName());
			});
		}

		// ours on the gem: made once, again when its model was rebuilt; false when it could not be made (the next look tries again)
		[[nodiscard]] bool Keep(RE::FormID a_id, RE::NiNode* a_root, const Gem& a_gem, RE::ShadowSceneNode* a_scene, const Gems::Settings& a_s)
		{
			auto& kept = gKept[a_id];
			if (kept.light && (kept.root.get() != a_root || kept.light->parent != a_root)) {
				Drop(kept, a_scene);  // the gem's model was rebuilt: a new one
			}
			kept.gem = &a_gem;
			if (!kept.light) {
				kept.phase = static_cast<float>(a_id % 997u) / 997.0f * Gems::gTuning.pulseSeconds;
				if (!Make(kept, a_root, a_scene, a_s)) {
					static bool warned = false;
					if (!std::exchange(warned, true)) {
						SKSE::log::warn("a soul gem light could not be made or registered; such a gem is tried again at the next look");
					}
					return false;
				}
			}
			kept.seen = true;
			return true;
		}

		// a display's RE::Light light out, once it is loaded (the set of dark ones is for the report)
		void DarkenOne(RE::FormID a_id)
		{
			auto* ref = RE::TESForm::LookupByID<RE::TESObjectREFR>(a_id);
			auto* shown = ref && ref->Is3DLoaded() ? ref->Get3D() : nullptr;
			if (shown && DarkenDisplay(shown)) {
				gDarkDisplays.insert(a_id);
			}
		}

		void LookAgainSoon();

		// What every gem wears now, from what the game has announced (Watch, below) - never on a clock. Which gems are the nearest
		// MaxLights() is judged here too, so it holds from one announcement to the next: a stash of more gems does not re-sort as she
		// walks inside one cell. a_walk: the references of the loaded cells are walked as well (a load, her cell, a setting)
		void Look(bool a_walk)
		{
			const FrameCost::Scope cost{ 0, "a look (a gem loaded or unloaded, her cell changed, a setting)" };
			++gLooks;
			std::vector<Noted> noted;
			{
				std::lock_guard lock(gNotedLock);
				noted.swap(gNoted);
			}
			for (const auto id : std::exchange(gDisplaysAgain, {})) {
				DarkenOne(id);
			}
			for (const auto& n : noted) {
				if (n.display) {
					if (n.loaded) {
						DarkenOne(n.id);
						gDisplaysAgain.push_back(n.id);
					} else {
						gDarkDisplays.erase(n.id);
					}
				} else if (n.loaded) {
					auto& tracked = gNearGems[n.id];
					if (n.relit) {
						tracked.looks = 0;  // its other lights are read and put out again
						tracked.relit = true;
					} else {
						tracked.hadModel = false;  // a new model is on its way: waited for, though this gem (or one of its id before it) had one
					}
					gWaitLooks = kWaitLooks;
				}
			}
			auto* player = RE::PlayerCharacter::GetSingleton();
			auto* tes = RE::TES::GetSingleton();
			if (a_walk && tes) {
				const FrameCost::Scope walk{ 1, "a walk of the loaded references" };
				++gWalks;
				gDarkDisplays.clear();
				std::erase_if(gNearGems, [](const auto& a_entry) {
					const auto* ref = RE::TESForm::LookupByID<RE::TESObjectREFR>(a_entry.first);
					return !ref || (a_entry.second.hadModel && !ref->Is3DLoaded());
				});
				tes->ForEachReference([](RE::TESObjectREFR* a_ref) {
					const auto* base = a_ref ? a_ref->GetBaseObject() : nullptr;
					if (base && gGems.contains(base)) {
						gNearGems.try_emplace(a_ref->GetFormID());
					} else if (base && gDisplays.contains(base)) {
						DarkenOne(a_ref->GetFormID());
					}
					return RE::BSContainer::ForEachResult::kContinue;
				});
			}
			gDisplaysDark = gDarkDisplays.size();
			gTrackedNow = gNearGems.size();
			auto* scene = RE::BSShaderManager::State::GetSingleton().shadowSceneNode[0];
			if (!scene) {
				return;  // no shadow scene to take our lights out of: they stay as they are until there is one
			}
			const auto s = SettingsNow();
			if (!s.on || !player || !tes || !player->GetParentCell()) {
				if (!s.on) {
					DropAll(scene);
					bool waits = false;
					for (auto& [id, gem] : gNearGems) {
						// a gem whose model has gone took its lights with it: none of an old model's goes back in the scene
						const auto* ref = RE::TESForm::LookupByID<RE::TESObjectREFR>(id);
						if (!ref || !ref->Is3DLoaded() || ref->Get3D() != gem.root.get()) {
							gem.putOut.clear();
							continue;
						}
						waits = GiveBack(gem, scene) || waits;
					}
					if (GiveBackAgain(waits) || !gDisplaysAgain.empty()) {
						LookAgainSoon();
					}
					gPutOutNow = 0;
					std::lock_guard lock(gLeftLock);
					gLeftByMod.clear();
					gLeftByModel.clear();
				}
				return;
			}
			for (auto& [id, kept] : gKept) {
				kept.seen = false;
			}
			const auto lighting = LightingFound();
			// a gem's own model light shines on an ENB (found running), or on Community Shaders when a particle-light config names it
			const bool ownLights = lighting == Lighting::kEnb || (lighting == Lighting::kShaders && !gParticleTextures.empty());
			struct Candidate
			{
				RE::TESObjectREFR* ref{ nullptr };  // read this look only, on the main thread
				RE::FormID         id{ 0 };
				RE::NiNode*        root{ nullptr };
				const Gem*         gem{ nullptr };
				TrackedGem*        tracked{ nullptr };
				float              distance{ 0.0f };  // squared, to the player
				bool               lit{ false };
			};
			std::vector<Candidate> candidates;
			candidates.reserve(gNearGems.size());
			const auto  here = player->GetPosition();
			const auto* space = player->GetWorldspace();
			std::size_t noModelYet = 0;
			for (auto& [id, gem] : gNearGems) {
				gem.keepOut = false;
				auto* ref = RE::TESForm::LookupByID<RE::TESObjectREFR>(id);
				if (!ref || !ref->Is3DLoaded()) {
					const bool had = gem.hadModel;
					noModelYet += ref && !had && !ref->IsDisabled() && !ref->IsDeleted() ? 1 : 0;
					gem = {};  // unloaded: every light of the old model went with it
					gem.hadModel = had;
					continue;
				}
				const auto* base = ref->GetBaseObject();
				const auto  it = base ? gGems.find(base) : gGems.end();
				auto*       model = ref->Get3D();
				auto*       root = model ? model->AsNode() : nullptr;
				// its model came, lit by us or not: one that unloads later is no longer waited for
				gem.hadModel = gem.hadModel || root;
				// another model than the one its lights were read on: what was put out on the old one went with it, also for a gem that takes no
				// light now - given back there it would shine where no gem is
				if (gem.root.get() != root) {
					const bool had = gem.hadModel;
					gem = {};
					gem.root.reset(root);
					gem.hadModel = had;
				}
				// a gem switched off in the menu takes no place among the nearest: a farther one gets the light. A door or a fast
				// travel leaves the old cell's references here for a moment
				if (it == gGems.end() || !root || !Gems::GemLit(it->second.look, s) || ref->IsDisabled() || ref->IsDeleted() ||
					(space ? ref->GetWorldspace() != space : ref->GetParentCell() != player->GetParentCell()) ||
					(it->second.needsSoul && ref->extraList.GetSoulLevel() == RE::SOUL_LEVEL::kNone)) {
					continue;
				}
				// a gem that holds our light already counts as a fifth nearer, so two gems at the MaxLights() edge do not swap lights
				const auto held = gKept.find(id);
				const bool lit = held != gKept.end() && held->second.light && held->second.root.get() == root;
				candidates.push_back({ ref, id, root, &it->second, &gem, ref->GetPosition().GetSquaredDistance(here) * (lit ? 0.64f : 1.0f), lit });
			}
			// the nearest MaxLights() gems keep a light: a shop, a stash or the Soul Cairn would otherwise hang one on every gem loaded;
			// a farther gem is let go below and takes a light again when it is among the nearest
			std::ranges::sort(candidates, {}, &Candidate::distance);
			using Gems::WhoLights;
			std::size_t                                      ours = 0, looked = 0, onShow = 0;
			bool                                             again = !gDisplaysAgain.empty();
			std::vector<std::pair<std::string, std::size_t>> byMod, byModel;  // the gems left to another mod's light, for the menu
			for (const auto& c : candidates) {
				if (++looked > MostLooked() || (s.who != WhoLights::kGame && ours >= MaxLights())) {
					break;
				}
				// asked only of the nearest MostLooked() gems, outside any reference walk: it takes the Papyrus VM's lock
				if (OnShow(c.ref)) {
					++onShow;
					continue;
				}
				auto& gem = *c.tracked;
				if (gem.looks < kLooksAtLoad) {
					gem.others = OtherLights(c.root, lighting, ownLights);
					gem.placed = std::ranges::any_of(gem.others, [](const auto& a_other) { return netimmerse_cast<RE::NiLight*>(a_other.get()) != nullptr; });
					++gem.looks;
					again = again || gem.looks < kLooksAtLoad;
				}
				const bool theirs = !gem.others.empty();
				const bool placed = gem.placed;
				const auto owner = c.gem->ownerName ? std::string_view(*c.gem->ownerName) : Gems::kUnnamedMod;
				if (theirs && !placed) {
					gModelLightSeen.store(true, std::memory_order_relaxed);
				} else if (placed && !c.gem->ownerName) {
					gUnnamedLightSeen.store(true, std::memory_order_relaxed);
				}
				// a gem with a light placed on it goes by that mod's switch; one with only its model's own light by the switch for those
				const bool handed = s.who == WhoLights::kOurs && (theirs && !placed ? s.modelLights : Gems::HandedBack(s, owner));
				// a claimed gem's light may hang a moment after its load event: the second look decides before ours is hung on it
				if ((s.who == WhoLights::kOthers || handed) && !theirs && !c.lit && c.gem->owner != Gems::Owner::kThisMod && gem.looks < kLooksAtLoad) {
					continue;
				}
				const bool hung = Gems::OursOn(s.who, theirs, handed) && Keep(c.id, c.root, *c.gem, scene, s);
				ours += hung ? 1 : 0;
				if (Gems::LeftToTheirs(s.who, theirs, handed)) {
					if (placed) {
						CountName(byMod, owner);
					} else {
						CountName(byModel, Gems::FamilyName(c.gem->look.family));
					}
				} else if (theirs && (hung || s.who == WhoLights::kGame)) {
					gem.keepOut = true;
					PutOut(gem, scene);
				}
			}
			std::size_t putOut = 0;
			bool        waits = false;
			for (auto& [id, gem] : gNearGems) {
				if (!gem.keepOut && !gem.putOut.empty()) {
					waits = GiveBack(gem, scene) || waits;
				}
				putOut += gem.putOut.empty() ? 0 : 1;
			}
			again = GiveBackAgain(waits) || again;
			std::erase_if(gKept, [&](auto& a_entry) {
				if (!a_entry.second.seen) {
					Drop(a_entry.second, scene);
					return true;
				}
				return false;
			});
			gCount = gKept.size();
			gOnShowNow = onShow;
			gPutOutNow = putOut;
			gNoModelYet = noModelYet;
			{
				std::lock_guard lock(gLeftLock);
				gLeftByMod = std::move(byMod);
				gLeftByModel = std::move(byModel);
			}
			if (noModelYet > 0 && gWaitLooks > 0) {
				--gWaitLooks;
				again = true;
			}
			if (again) {
				LookAgainSoon();
			}
		}

		// one look on the main thread for any number of announcements (one task, never a task that queues itself)
		void RequestLook(bool a_walk)
		{
			if (a_walk) {
				gWalkWanted = true;
			}
			if (!gLookQueued.exchange(true) && !Later("gem look", []() {
					gLookQueued = false;
					Look(gWalkWanted.exchange(false));
				})) {
				gLookQueued = false;
			}
		}

		// one more look a moment later. By way of the UI's queue: a main-thread task queued from a main-thread task can run in the
		// same pass over SKSE's queue, and one re-queuing itself held every save load for 90 s
		void LookAgainSoon()
		{
			if (gAgainQueued.exchange(true)) {
				return;
			}
			if (auto* tasks = SKSE::GetTaskInterface()) {
				tasks->AddUITask([]() {
					gAgainQueued = false;
					RequestLook(false);
				});
			} else {
				gAgainQueued = false;
			}
		}

		// the record types a gem or a display is, read off gGems and gDisplays once they are found (FindGems): every reference's load passes
		// the hooks below, and one of another type goes on after one read of its base's type, before any lookup. Displays are statics, so
		// with RE::Light loaded (the only time gDisplays holds any) every static passes this test and Note's own lookups judge it, as before
		std::array<std::atomic<bool>, 256> gNoteTypes{};

		// any thread, the hooks' first test: whether this reference's record type can be a gem or a display
		[[nodiscard]] bool MayNote(const RE::TESObjectREFR* a_ref) noexcept
		{
			const auto* base = a_ref ? a_ref->GetBaseObject() : nullptr;
			return base && gNoteTypes[static_cast<std::size_t>(base->GetFormType())].load(std::memory_order_relaxed);
		}

		// any thread: only a gem or a display is noted (a cell's load is thousands of references; gGems and gDisplays are fixed after
		// data load)
		void Note(const RE::TESObjectREFR* a_ref, bool a_loaded, bool a_relit = false)
		{
			const auto* base = a_ref ? a_ref->GetBaseObject() : nullptr;
			const bool  gem = base && gGems.contains(base), display = !gem && base && gDisplays.contains(base);
			if (gem || display) {
				{
					std::lock_guard lock(gNotedLock);
					gNoted.push_back({ a_ref->GetFormID(), a_loaded, display, a_relit });
				}
				RequestLook(false);
			}
		}

		// the game's own calls for a reference's 3D, once per load and per release, on whichever thread (the way RE::Light by Truman and
		// Light Placer by powerof3 hear of it, both credited on the page): the game's load event names no gem placed by a script, and none
		// disabled or picked up. Installed after theirs, so a light they hang is on the model by the time this one notes the gem
		struct Load3D
		{
			static RE::NiAVObject* thunk(RE::TESObjectREFR* a_this, bool a_backgroundLoading)
			{
				auto* object = func(a_this, a_backgroundLoading);
				if (object && MayNote(a_this)) {
					Guarded("gem load", [a_this]() { Note(a_this, true); });
				}
				return object;
			}
			static inline REL::Relocation<decltype(thunk)> func;
		};

		struct Release3D
		{
			static void thunk(RE::TESObjectREFR* a_this)
			{
				if (MayNote(a_this)) {
					Guarded("gem release", [a_this]() {
						if (REX::W32::GetCurrentThreadId() == gMainThread.load(std::memory_order_relaxed)) {
							DropNow(a_this->GetFormID());
						}
						Note(a_this, false);
					});
				}
				func(a_this);
			}
			static inline REL::Relocation<decltype(thunk)> func;
		};

		// the game placing a reference in a cell (a gem dropped or moved): it sets the cell, then attaches the reference's lights, where
		// Light Placer puts its light back in the scene - after our looks of the gem's load. A gem with its model in is noted again
		struct SetParentCell
		{
			static void thunk(RE::TESObjectREFR* a_this, RE::TESObjectCELL* a_cell)
			{
				func(a_this, a_cell);
				if (a_cell && MayNote(a_this)) {
					Guarded("gem placed", [a_this]() {
						if (a_this->Is3DLoaded()) {
							Note(a_this, true, true);
						}
					});
				}
			}
			static inline REL::Relocation<decltype(thunk)> func;
		};

		// the shader mod's shadows switched off: the lights it would now leave out are made again as plain ones. Its own window sends no event
		// of the game as it closes, so a menu's close, a cell's load and her own cell change each ask
		void AskShadows()
		{
			if (!ShadowSystem()) {
				return;
			}
			static_cast<void>(Later("shader settings", []() {
				if (ShadowSystemSwitchedOff()) {
					DropAll(RE::BSShaderManager::State::GetSingleton().shadowSceneNode[0]);
					RequestLook(false);
				}
			}));
		}

		// what the game announces, each only noted here - the main thread acts: a cell's load (a look) and her own cell change (a walk)
		class Watch final :
			public RE::BSTEventSink<RE::TESCellFullyLoadedEvent>,
			public RE::BSTEventSink<RE::BGSActorCellEvent>,
			public RE::BSTEventSink<RE::MenuOpenCloseEvent>
		{
		public:
			RE::BSEventNotifyControl ProcessEvent(const RE::TESCellFullyLoadedEvent*, RE::BSTEventSource<RE::TESCellFullyLoadedEvent>*) override
			{
				AskShadows();
				RequestLook(false);  // the nearest again; the Load3D hook has noted every gem it brought
				return RE::BSEventNotifyControl::kContinue;
			}

			RE::BSEventNotifyControl ProcessEvent(const RE::BGSActorCellEvent* a_event, RE::BSTEventSource<RE::BGSActorCellEvent>*) override
			{
				if (a_event && a_event->flags.get() == RE::BGSActorCellEvent::CellFlag::kEnter) {
					AskShadows();
					RequestLook(true);
				}
				return RE::BSEventNotifyControl::kContinue;
			}

			// Quit to Main Menu: the world our lights hang in is gone, so they are taken out when the Main Menu opens (on the main
			// thread; a game loading drops them too). A loading screen takes every light out of the scene's lists and ours are not put back:
			// when it closes each is let go, and the look makes it again
			RE::BSEventNotifyControl ProcessEvent(const RE::MenuOpenCloseEvent* a_event, RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override
			{
				const std::string_view menu = a_event ? a_event->menuName.c_str() : "";
				if (a_event && a_event->opening && menu == RE::MainMenu::MENU_NAME) {
					static_cast<void>(Later("main menu", []() { DropGemLights(false); }));
				} else if (a_event && !a_event->opening && menu == RE::LoadingMenu::MENU_NAME) {
					static_cast<void>(Later("loading screen", []() {
						static_cast<void>(ReadShadowSystemAgain());
						DropAll(RE::BSShaderManager::State::GetSingleton().shadowSceneNode[0]);
						// the scene's lists are empty: what hangs on a gem still loaded is read again, and a light its owner puts back goes out anew
						for (auto& [id, gem] : gNearGems) {
							gem.looks = 0;
							gem.relit = true;
						}
						RequestLook(true);
					}));
				} else if (a_event && !a_event->opening) {
					if (gGiveBackWaits.load(std::memory_order_relaxed)) {
						// the removal queue may have waited out the pause: a fresh set of looks, or one look at the close could miss it
						static_cast<void>(Later("menu closed", []() {
							gGiveBackLooks = kWaitLooks;
							RequestLook(false);
						}));
					}
					AskShadows();
				}
				return RE::BSEventNotifyControl::kContinue;
			}
		};
	}

	void FindGems()
	{
		gGems.clear();
		gFamilies.clear();
		gOtherLighters = {};
		gBlocked.clear();
		auto* dh = RE::TESDataHandler::GetSingleton();
		if (!dh) {
			SKSE::log::error("gems: no data handler - nothing is lit");
			return;
		}
		const bool sorted = Loaded(dh, "RUSTIC SOULGEMS - Sorted.esp"), unsorted = Loaded(dh, "RUSTIC SOULGEMS - Unsorted.esp");
		gRustic = sorted && unsorted ? "both" : sorted ? "Sorted" :
		                                    unsorted   ? "Unsorted" :
		                                                 "";
		// New Filled Soul Gems' pink goes where the menu puts it before any gem's look is read
		FindPink(dh);
		gPinkLooks.clear();
		gPinkSet.clear();
		if (gPink.found) {
			PlacePink(Gems::PinkOnEmpty(SettingsNow().pink, gPink.installedOnEmpty));
		}
		// the particle-light configs (Data\ParticleLights\<texture>.ini): a Community Shaders that draws particle lights (Bottled
		// Shaders, Community Shaders Expanded) lights every shape drawing such a texture itself
		gParticleTextures.clear();
		std::error_code ec;
		for (std::filesystem::directory_iterator it(std::filesystem::current_path() / "Data" / "ParticleLights", ec), end; !ec && it != end; it.increment(ec)) {
			if (LowerExtension(it->path()) == L".ini") {
				std::string stem;  // texture names are plain ASCII; path::string() throws on a name the ANSI code page cannot show
				for (const wchar_t c : it->path().stem().wstring()) {
					stem.push_back(c < 128 ? static_cast<char>(std::tolower(static_cast<unsigned char>(c))) : '?');
				}
				gParticleTextures.insert(std::move(stem));
			}
		}
		Others others;
		others.lightPlacer = REX::W32::GetModuleHandleA("po3_LightPlacer.dll") != nullptr;
		// RE::Light (ReLight) lights this mod's gems only through this mod's RE::Light files: without them we light those gems
		const bool reLightDll = REX::W32::GetModuleHandleA("Relight.dll") != nullptr;
		const auto ourConfigs = std::filesystem::current_path() / "Data" / "SKSE" / "Plugins" / "ReLight" / "Configs" / "Illuminated - Soul Gem Hub";
		others.reLight = reLightDll && std::filesystem::is_directory(ourConfigs, ec);
		if (others.lightPlacer) {
			others.claims = ReadLightPlacerClaims();
		}
		const auto*                                               azurasStar = dh->LookupForm(kAzurasStar, "Skyrim.esm");
		const auto*                                               blackStar = dh->LookupForm(kBlackStar, "Skyrim.esm");
		std::size_t                                               records = 0, lit = 0, fromModel = 0, fromPicture = 0, fromSwap = 0, withGlow = 0;
		std::array<bool, Gems::kColorChoices + 1>                 choicesFound{};  // ColorChoice order, kNone first
		std::vector<std::pair<const RE::TESForm*, std::uint32_t>> named;
		for (const auto& n : Gems::kNamedGems) {
			if (const auto* form = dh->LookupForm(n.id, n.plugin)) {
				named.emplace_back(form, n.id);
			}
		}
		const auto namedId = [&](const RE::TESForm* a_form) {
			const auto it = std::ranges::find(named, a_form, &std::pair<const RE::TESForm*, std::uint32_t>::first);
			return it == named.end() ? 0u : it->second;
		};
		// a gem wears the color its lit-room picture shows (stars keep their own; a named quest gem its own row), else a look its
		// model colors the one read off the model; a blocked mod's model is never read here
		const auto readColor = [&](Gems::Look& a_look, std::string_view a_model, bool a_star, std::uint32_t a_named) {
			if (BlockedBy(a_model)) {
				return;
			}
			const bool packed = !a_star && PackOnTop(a_model);
			if (!a_star && !packed && (!a_named || a_look.family == Gems::Family::kNamed)) {
				SetGlow(a_look, GlowOf(a_model));
				if (!a_look.glow && a_look.family == Gems::Family::kGame) {
					a_look.glow = GameGlow(a_model);
				}
			}
			// the color the game shows for this gem, measured off its own pictures, before the color a picture of its files shows
			const auto measured = a_star || a_named ? std::nullopt : MeasuredColor(a_model);
			const auto seen = measured || a_star || packed ? std::nullopt : SeenColor(a_model, a_named);
			if (Gems::WearPictureColor(a_look, measured, seen)) {
				++fromPicture;
			} else if (const auto eye = a_star ? EyeColor(a_model, Gems::StarEyeColorOf) : std::nullopt) {
				a_look.rgb = *eye;
				++fromPicture;
			} else if (Gems::ColorFromModel(a_look.family) || packed) {
				if (const auto own = ModelColor(a_model, a_star)) {
					a_look.rgb = *own;
					++fromModel;
				}
			}
			if (a_star) {
				a_look.gemRgb = Gems::StarGemColor(ModelColor(a_model, true, true), a_look.blackStar);
				return;
			}
			// the game's own gems wear the set's colors, a named quest gem on a game model too; a gem mod measured or pictured keeps its own
			if (!packed && a_look.family == Gems::Family::kGame && !MeasuredColor(a_model) && GameGlow(a_model)) {
				Gems::WearGameSetColor(a_look, LightLimitFix());
			}
			// his color calls by the gem's own model (its fingerprint is the last of its files) stand over everything read above; a
			// named quest gem keeps its own color
			const auto& prints = PrintsOf(a_model);
			if (const auto* his = a_named || prints.empty() || packed ? nullptr : Gems::HisColorOf(prints.back())) {
				Gems::ApplyHisColor(a_look, *his);
				choicesFound[static_cast<std::size_t>(his->choice)] = true;
			}
		};
		// a gem in textures of its own (its record swaps them onto the model): their color and glow, never the game model's
		const auto dress = [&](Gems::Look& a_look, std::string_view a_model, const std::vector<std::string>& a_swapped) {
			SetGlow(a_look, SwapGlow(a_swapped));
			a_look.exact = false;
			if (const auto measured = SwapMeasured(a_model, a_swapped)) {
				Gems::WearFixedColor(a_look, *measured);
				return true;
			}
			if (const auto own = SwapColor(a_swapped)) {
				a_look.rgb = *own;
				return true;
			}
			return false;
		};
		for (auto* gem : dh->GetFormArray<RE::TESSoulGem>()) {
			if (!gem) {
				continue;
			}
			++records;
			const bool  holds = gem->GetContainedSoul() != RE::SOUL_LEVEL::kNone;
			const char* path = gem->GetModel();
			const auto  model = std::string_view(path ? path : "");
			// a star by its record, or by the star model it wears (a gem mod's own star records)
			const auto starModel = Gems::StarOf(model);
			const bool black = gem == blackStar || (gem != azurasStar && starModel == Gems::StarModel::kBlack);
			const bool star = black || gem == azurasStar || starModel == Gems::StarModel::kAzura;
			auto       look = model.empty() ? std::nullopt : Gems::LookOfModel(model, !gRustic.empty());
			if (star) {
				look = Gems::Look{ Gems::Family::kStar, Gems::Kind::kStar, black ? Gems::kBlackStarRgb : Gems::kAzurasStarRgb };
				look->blackStar = black;
			} else if (!look || look->family == Gems::Family::kSoulCairn) {
				look = Gems::GameLook(KindOfCapacity(gem->GetMaximumCapacity()), gem->CanHoldNPCSoul());
			}
			// a star's picture rows were keyed by the other star's model, so both stars read their own textures (readColor)
			readColor(*look, model, star, namedId(gem));
			look->named = namedId(gem) != 0;  // on a plain model too (a kGame look): its own light switch
			const auto* pink = star ? nullptr : PinkOf(gem);
			const auto  bare = *look;
			if (const auto swapped = star ? std::vector<std::string>{} : SwappedDiffuses(gem); !swapped.empty()) {
				if (const auto mod = BlockedSwap(swapped)) {
					CountName(gBlocked, *mod);
					continue;
				}
				fromSwap += dress(*look, model, swapped) ? 1 : 0;
			}
			const bool always = star || holds || look->family == Gems::Family::kNamed;
			const bool taken = Take(gem, model, Gem{ *look, !always, Gems::Owner::kThisMod, nullptr }, others);
			if (pink && taken && gPinkSet.contains(gem->GetFormID())) {
				auto dressed = bare;
				static_cast<void>(dress(dressed, model, PinkDiffuses(*pink)));
				gPinkLooks.insert_or_assign(gem, PinkLooks{ bare, dressed, pink->empty });
			}
			withGlow += taken && look->glow ? 1 : 0;
			if (taken && always) {
				++lit;
				CountName(gFamilies, Gems::FamilyName(look->family));
			}
		}
		std::size_t pieces = AddByModel<RE::TESObjectMISC>(true, others) + AddByModel<RE::IngredientItem>(true, others) +
		                     AddByModel<RE::TESObjectACTI>(false, others) + AddByModel<RE::TESFurniture>(false, others);
		// the named quest gems are lit always, on any look: with no model of their own they wear a plain gem's, in their own
		// lit-room color where a picture read it (kNamedSeenColors), else the plain gem's
		for (const auto& n : Gems::kNamedGems) {
			auto*       form = dh->LookupForm(n.id, n.plugin);
			auto*       bound = form ? form->As<RE::TESBoundObject>() : nullptr;
			const auto* has = bound ? form->As<RE::TESModel>() : nullptr;
			const char* path = has ? has->GetModel() : nullptr;
			if (!path || !*path) {
				continue;
			}
			if (const auto it = gGems.find(bound); it != gGems.end()) {
				if (it->second.needsSoul) {
					it->second.needsSoul = false;
					++lit;
					CountName(gFamilies, Gems::FamilyName(it->second.look.family));
				}
				continue;
			}
			if (form->Is(RE::FormType::SoulGem)) {
				continue;  // left to RE::Light, or waiting on its author's permission, by the soul gem pass
			}
			auto look = Gems::LookOfModel(path, !gRustic.empty()).value_or(Gems::GameLook(n.kind, false));
			readColor(look, path, false, n.id);
			look.named = true;
			pieces += Take(bound, path, Gem{ look, false, Gems::Owner::kThisMod, nullptr }, others) ? 1 : 0;
		}
		gDisplays.clear();
		if (others.reLight) {
			const auto displays = AddDisplays<RE::TESObjectSTAT>() + AddDisplays<RE::BGSMovableStatic>();
			SKSE::log::info("gems: {} display(s) wearing a gem's model - an RE::Light light on one is put out (displays never get lit)", displays);
		}
		std::array<bool, 256> types{};
		for (const auto& [form, gem] : gGems) {
			types[static_cast<std::size_t>(form->GetFormType())] = true;
		}
		for (const auto* form : gDisplays) {
			types[static_cast<std::size_t>(form->GetFormType())] = true;
		}
		for (std::size_t i = 0; i < types.size(); ++i) {
			gNoteTypes[i].store(types[i], std::memory_order_relaxed);
		}
		std::string list;
		for (const auto& [name, n] : gFamilies) {
			list += std::format("{}{} {}", list.empty() ? "" : ", ", n, name);
		}
		using enum Gems::Owner;
		SKSE::log::info(
			"gems: {} soul gem record(s), {} lit always ({}), the rest when a placed gem holds a soul; {} other piece(s) by their "
			"model; Rustic Soul Gems {}; claimed by Emissive Soul Gems {}, by other Light Placer files {} (the menu's Whose Light decides), left to "
			"RE::Light {} (Light Placer {}, RE::Light {}); {} particle-light config(s)",
			records, lit, list.empty() ? "none" : list, pieces, gRustic.empty() ? "not loaded" : gRustic,
			gOtherLighters[static_cast<std::size_t>(kEmissive)], gOtherLighters[static_cast<std::size_t>(kLightPlacer)],
			gOtherLighters[static_cast<std::size_t>(kReLight)], others.lightPlacer ? "loaded" : "not loaded",
			others.reLight ? "loaded with this mod's files" : reLightDll ? "loaded without this mod's files" :
																		   "not loaded",
			gParticleTextures.size());
		SKSE::log::info(
			"gems: {} soul gem record(s) wear the color their picture shows, {} the color read off their own model, {} the color of "
			"their own swapped textures; {} have an own glow of another color (the Light color default)",
			fromPicture, fromModel, fromSwap, withGlow);
		// a glow worn on both choices (ASGO's Solar gems) gives the menu's Light color nothing to switch
		const auto ownGlow = [](const Gem& a_gem) { return a_gem.look.glow.has_value() && !a_gem.look.glowAlways; };
		gWithGlow = static_cast<std::size_t>(std::ranges::count_if(gGems, [&](const auto& a_entry) { return ownGlow(a_entry.second); }));
		std::uint32_t choices = 0;
		for (std::size_t i = 1; i < choicesFound.size(); ++i) {
			choices |= choicesFound[i] ? 1u << i : 0u;
		}
		gChoices = choices;
		gRusticLit = std::ranges::any_of(gGems, [](const auto& a_entry) { return a_entry.second.look.family == Gems::Family::kRustic; });
		for (const auto& [mod, n] : gBlocked) {
			SKSE::log::info("gems: {} record(s) wear {}'s files - not lit, at its author's request", n, mod);
		}
		for (const auto& [form, gem] : gGems) {
			if (const auto* soulGem = form->As<RE::TESModel>(); soulGem && form->Is(RE::FormType::SoulGem) && Gems::ColorFromModel(gem.look.family)) {
				const char* model = soulGem->GetModel();
				// the color its light wears on the default settings, then the color found for it
				const auto worn = Gems::ColorAt(gem.look, Gems::Settings{});
				const auto id = Po3Tweaks::EditorID(form);  // a soul gem's only with powerofthree's Tweaks keeping editor IDs
				SKSE::log::info("  {:08X} {}{} | {} | {},{},{} (on the default settings)", form->GetFormID(), form->GetName(), id.empty() ? "" : " [" + id + "]",
					model ? model : "", worn[0], worn[1], worn[2]);
				SKSE::log::info("    found: {},{},{}", gem.look.rgb[0], gem.look.rgb[1], gem.look.rgb[2]);
				if (const auto& g = gem.look.gemRgb) {
					SKSE::log::info("    its gem (Star light on Gem): {},{},{}", (*g)[0], (*g)[1], (*g)[2]);
				}
			}
		}
	}

	void WatchGems()
	{
		// a gem glows over its whole body: its own light's shadow leaves the gem out, and what stands around it casts. A gem that rolled
		// since its last shadow is turned down again here, for the next one
		ShadowCut::Install([](const RE::BSLight* a_light) {
			static const RE::BSFixedString name{ kName };
			auto*                          light = a_light->light.get();
			if (!light || light->name != name) {
				return ShadowCut::Parts{};
			}
			FaceDown(light);
			return ShadowCut::OwnerOf(light);
		});
		gMainThread = REX::W32::GetCurrentThreadId();
		static Watch watch;
		if (auto* ui = RE::UI::GetSingleton()) {
			ui->AddEventSink<RE::MenuOpenCloseEvent>(&watch);
		}
		if (auto* events = RE::ScriptEventSourceHolder::GetSingleton()) {
			events->AddEventSink<RE::TESCellFullyLoadedEvent>(&watch);
		}
		if (auto* player = RE::PlayerCharacter::GetSingleton()) {
			player->AsBGSActorCellEventSource()->AddEventSink(&watch);
		}
		REL::Relocation<std::uintptr_t> vtbl{ RE::TESObjectREFR::VTABLE[0] };
		Load3D::func = vtbl.write_vfunc(0x6A, Load3D::thunk);
		Release3D::func = vtbl.write_vfunc(0x6B, Release3D::thunk);
		SetParentCell::func = vtbl.write_vfunc(REL::Relocate(0x98, 0x98, 0x99), SetParentCell::thunk);
		SKSE::log::info("the lights follow the game's own calls and events (a gem placed in a cell too); the soft pulse is run by the game");
	}

	void LookAfterLoad()
	{
		RequestLook(true);
	}

	void SaveLoadEnded(bool a_loaded)
	{
		// the save did not load: the old world stays, and a light whose removal was queued at the pre-load has gone by now
		auto* scene = a_loaded ? nullptr : RE::BSShaderManager::State::GetSingleton().shadowSceneNode[0];
		for (auto& [id, waiting] : gGiveBackAfterLoad) {
			auto& [seen, gem] = waiting;
			const auto* ref = scene ? RE::TESForm::LookupByID<RE::TESObjectREFR>(id) : nullptr;
			if (ref && ref->Is3DLoaded() && ref->Get3D() == seen) {
				static_cast<void>(GiveBack(gem, scene));
			}
		}
		gGiveBackAfterLoad.clear();
	}

	void DropGemLights(bool a_saveLoading)
	{
		auto* scene = RE::BSShaderManager::State::GetSingleton().shadowSceneNode[0];
		DropAll(scene);
		gGiveBackAfterLoad.clear();
		// a save loading: the old world still stands here, so another mod's lights we put out go back to their gems first, and a save
		// that then fails to load (the old world stays) leaves none of them dark; on a load that works they go with their gems. A light
		// whose removal is still queued cannot be added again this frame: its gem waits for the load's end (SaveLoadEnded). At the main
		// menu or a new game the old world is going: nothing is given back
		for (auto& [id, gem] : gNearGems) {
			const auto* ref = a_saveLoading ? RE::TESForm::LookupByID<RE::TESObjectREFR>(id) : nullptr;
			if (scene && ref && ref->Is3DLoaded() && ref->Get3D() == gem.root.get() && GiveBack(gem, scene)) {
				const RE::NiAVObject* seen = gem.root.get();
				gem.root.reset();
				gem.others.clear();
				gGiveBackAfterLoad.emplace(id, std::pair{ seen, std::move(gem) });
			}
		}
		gNearGems.clear();
		gDisplaysAgain.clear();
		gDarkDisplays.clear();
		gTrackedNow = 0;
		gNoModelYet = 0;
		gPutOutNow = 0;
		{
			std::lock_guard lock(gNotedLock);
			gNoted.clear();
		}
		{
			std::lock_guard lock(gLeftLock);
			gLeftByMod.clear();
			gLeftByModel.clear();
		}
	}

	void ApplyNow()
	{
		// New Filled Soul Gems' pink where the menu puts it, then a look now, walking the loaded references (a gem moved by a script
		// sends no load event), and the settings onto every light
		ApplyPink();
		Look(true);
		RefreshLights();
	}

	void RefreshLights()
	{
		const auto s = SettingsNow();
		for (auto& [id, kept] : gKept) {
			if (kept.light && kept.gem) {
				Follow(kept, s);
			}
		}
	}

	std::size_t GemLightCount() { return gCount.load(); }

	std::vector<std::pair<std::string, std::size_t>> GemFamilies() { return gFamilies; }
	std::vector<std::pair<std::string, std::size_t>> GemsBlocked() { return gBlocked; }
	std::array<std::size_t, 4>                       GemsOtherLighters() { return gOtherLighters; }
	std::size_t                                      GemsOtherLightsPutOut() { return gPutOutNow.load(); }
	std::vector<std::pair<std::string, std::size_t>> GemsLitBy() { return gLitBy; }
	GemsLeft                                         GemsLeftNear()
	{
		std::lock_guard lock(gLeftLock);
		return { gLeftByMod, gLeftByModel };
	}
	bool        GemsUnnamedLightSeen() { return gUnnamedLightSeen.load(std::memory_order_relaxed); }
	bool        GemsModelLightSeen() { return gModelLightSeen.load(std::memory_order_relaxed); }
	bool        LightColorMatters() { return gWithGlow.load() > 0; }
	bool        ColorChoiceFound(Gems::ColorChoice a_choice) { return (gChoices.load() >> static_cast<std::uint32_t>(a_choice)) & 1u; }
	std::string RusticFound() { return gRusticLit ? gRustic : std::string(); }
	bool        PinkFound() { return gPink.found; }
	bool        PinkOnEmptyNow() { return gPink.onEmpty.load(); }

	std::string GlowNow(RE::FormID a_ref)
	{
		auto*          ref = RE::TESForm::LookupByID<RE::TESObjectREFR>(a_ref);
		auto*          root = ref ? ref->Get3D() : nullptr;
		nlohmann::json shapes = nlohmann::json::array();
		if (root) {
			RE::BSVisit::TraverseScenegraphGeometries(root, [&](RE::BSGeometry* a_geometry) {
				auto* lit = netimmerse_cast<RE::BSLightingShaderProperty*>(a_geometry->GetGeometryRuntimeData().shaderProperty.get());
				if (lit && lit->emissiveColor) {
					const auto& e = *lit->emissiveColor;
					shapes.push_back({ { "shape", a_geometry->name.c_str() }, { "emissive", { e.red, e.green, e.blue } }, { "mult", lit->emissiveMult },
						{ "ownEmit", lit->flags.any(RE::BSShaderProperty::EShaderPropertyFlag::kOwnEmit) },
						{ "glowMap", lit->flags.any(RE::BSShaderProperty::EShaderPropertyFlag::kGlowMap) } });
				}
				return RE::BSVisit::BSVisitControl::kContinue;
			});
		}
		// a shape name that is not valid UTF-8 is written with replacement characters, never thrown on
		const nlohmann::json out{ { "ref", std::format("0x{:08X}", a_ref) }, { "loaded", root != nullptr }, { "shapes", shapes } };
		return out.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
	}

	std::string GemsReport()
	{
		// built as JSON, not by text: a mod or family name holding a quote or a non-UTF-8 byte stays a valid reply
		const auto     s = SettingsNow();
		nlohmann::json lights = nlohmann::json::array();
		for (const auto& [id, kept] : gKept) {
			if (!kept.light || !kept.gem) {
				continue;
			}
			const auto& d = kept.light->GetLightRuntimeData();
			const auto& p = kept.light->world.translate;
			const auto  rgb = Gems::ColorAt(kept.gem->look, s);  // the color it wears now (the menu's color choices)
			lights.push_back({ { "ref", std::format("0x{:08X}", id) }, { "family", std::string(Gems::FamilyName(kept.gem->look.family)) },
				{ "kind", static_cast<int>(kept.gem->look.kind) }, { "rgb", { rgb[0], rgb[1], rgb[2] } }, { "fade", d.fade }, { "radius", d.radius.x }, { "pulseRun", kept.dimmer != nullptr && s.pulse },
				{ "at", { std::round(p.x), std::round(p.y), std::round(p.z) } } });
		}
		nlohmann::json families = nlohmann::json::object(), blocked = nlohmann::json::object();
		for (const auto& [name, n] : gFamilies) {
			families[name] = n;
		}
		for (const auto& [name, n] : gBlocked) {
			blocked[std::string(name)] = n;
		}
		nlohmann::json litBy = nlohmann::json::object(), nearByMod = nlohmann::json::object(), nearByModel = nlohmann::json::object();
		for (const auto& [name, n] : gLitBy) {
			litBy[name] = n;
		}
		const auto left = GemsLeftNear();
		for (const auto& [name, n] : left.byMod) {
			nearByMod[name] = n;
		}
		for (const auto& [name, n] : left.byModel) {
			nearByModel[name] = n;
		}
		const nlohmann::json out{ { "gemForms", gGems.size() }, { "litByLook", families }, { "waitingOnPermission", blocked }, { "rustic", gRustic },
			{ "claimedBy", { { "emissiveSoulGems", gOtherLighters[1] }, { "lightPlacer", gOtherLighters[2] } } },
			{ "leftTo", { { "reLight", gOtherLighters[3] } } }, { "litBy", litBy }, { "leftNearYou", { { "byMod", nearByMod }, { "byModel", nearByModel } } }, { "unnamedLightSeen", gUnnamedLightSeen.load() }, { "modelLightSeen", gModelLightSeen.load() }, { "otherLightsPutOutNearYou", gPutOutNow.load() }, { "onShowNearYou", gOnShowNow.load() },
			{ "particleLightConfigs", gParticleTextures.size() }, { "displays", gDisplays.size() }, { "displaysDark", gDisplaysDark.load() },
			{ "lightsNow", gKept.size() }, { "lightsMade", gMade.load() }, { "looks", gLooks.load() }, { "walks", gWalks.load() },
			{ "tracked", gTrackedNow.load() }, { "noModelYet", gNoModelYet.load() }, { "lights", lights } };
		return out.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
	}
}
