#include "pch.h"

#include "game/BodyReader.h"

#include <atomic>
#include <chrono>
#include <map>
#include <mutex>
#include <thread>

namespace hs::BodyReader
{
	namespace
	{
		using Clock = std::chrono::steady_clock;
		constexpr float kUnit = 0.0142875f;     // metres in a game unit
		constexpr float kShare = 0.3f;          // a point belongs to every bone that moves it this much
		constexpr auto  kEvery = std::chrono::seconds(2);

		std::mutex                   g_lock;
		std::shared_ptr<const Ready> g_ready;    // swapped on the main thread only, so old nodes are let go there
		std::shared_ptr<const Ready> g_pending;  // fresh from the helper
		std::atomic<bool>            g_busy{ false };
		std::atomic<bool>            g_forget{ true };
		std::atomic<std::uint32_t>   g_serial{ 0 };

		// Main thread only.
		Clock::time_point g_last{};
		std::uint64_t     g_signature = 0;

		std::string Lower(const char* a_text)
		{
			std::string s = a_text ? a_text : "";
			for (char& c : s) {
				c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
			}
			return s;
		}

		// Skin and clothes that can be seen. Not hair, eyes, painted-on layers or hidden helper shapes.
		bool Counts(RE::BSGeometry* a_geom, const RE::BSGeometry* a_ours)
		{
			if (a_geom == a_ours || a_geom->GetFlags().any(RE::NiAVObject::Flag::kHidden)) {
				return false;
			}
			auto& data = a_geom->GetGeometryRuntimeData();
			auto* skin = data.skinInstance.get();
			if (!skin || !skin->skinData || !skin->skinPartition || !skin->bones || skin->skinPartition->numPartitions == 0) {
				return false;
			}
			auto* prop = netimmerse_cast<RE::BSLightingShaderProperty*>(data.shaderProperty.get());
			if (!prop || !prop->material || prop->alpha < 0.05f) {
				return false;
			}
			using Feature = RE::BSShaderMaterial::Feature;
			const auto feature = prop->material->GetFeature();
			if (feature == Feature::kHairTint || feature == Feature::kEye ||
				static_cast<RE::BSLightingShaderMaterialBase*>(prop->material)->materialAlpha < 0.05f) {
				return false;
			}
			const auto name = Lower(a_geom->name.c_str());
			for (const char* word : { "ovl", "collision", "virtual", "hdt", "hair", "brow", "lash", "teeth", "tongue", "maw", "sheen", "fluid", "anus" }) {
				if (name.find(word) != std::string::npos) {
					return false;
				}
			}
			for (const RE::NiAVObject* up = a_geom->parent; up; up = up->parent) {
				if (up->GetFlags().any(RE::NiAVObject::Flag::kHidden)) {
					return false;
				}
			}
			return true;
		}

		float Half(std::uint16_t a_h)
		{
			const int   e = (a_h >> 10) & 31;
			const float m = static_cast<float>(a_h & 1023) / 1024.0f;
			const float v = e == 0 ? std::ldexp(m, -14) : std::ldexp(1.0f + m, e - 15);
			return (a_h & 0x8000) ? -v : v;
		}

		struct Gathered
		{
			std::map<std::string, BoneSkin>                      skin;
			std::map<std::string, RE::NiPointer<RE::NiAVObject>> nodes;
			std::size_t                                          points = 0;
			int                                                  pieces = 0;
		};

		BonePose RestPose(const RE::NiTransform& a_skinToBone)
		{
			BonePose p;
			const float s = a_skinToBone.scale > 1e-4f ? a_skinToBone.scale : 1.0f;
			for (int i = 0; i < 3; ++i) {
				for (int j = 0; j < 3; ++j) {
					p.turn.m[i][j] = a_skinToBone.rotate.entry[j][i];
				}
			}
			const auto& t = a_skinToBone.translate;
			p.scale = 1 / s;
			p.at = (p.turn * Vec3{ t.x, t.y, t.z }) * (-kUnit / s);
			return p;
		}

		// Takes a copy of everything the fit needs, so the fit itself can run elsewhere.
		void Read(RE::BSGeometry* a_geom, Gathered& a_out)
		{
			auto*       skin = a_geom->GetGeometryRuntimeData().skinInstance.get();
			auto*       data = skin->skinData.get();
			auto*       parts = skin->skinPartition.get();
			const auto  boneCount = data->GetBoneCount();
			const auto  vertexCount = parts->vertexCount;
			if (boneCount == 0 || vertexCount == 0) {
				return;
			}

			// Faces keep their points somewhere else, because expressions move them.
			std::vector<Vec3> moving;
			if (auto* face = a_geom->AsDynamicTriShape()) {
				auto&      run = face->GetDynamicTrishapeRuntimeData();
				run.lock.Lock();
				if (run.dynamicData && run.dataSize >= vertexCount * 16) {
					const auto* v = static_cast<const float*>(run.dynamicData);
					moving.reserve(vertexCount);
					for (std::uint32_t i = 0; i < vertexCount; ++i) {
						moving.push_back({ v[i * 4], v[i * 4 + 1], v[i * 4 + 2] });
					}
				}
				run.lock.Unlock();
				if (moving.empty()) {
					return;
				}
			}

			std::vector<BoneSkin*> slots(boneCount, nullptr);
			bool                   used = false;
			for (std::uint32_t q = 0; q < parts->numPartitions; ++q) {
				const auto& part = parts->partitions[q];
				const auto* buffer = part.buffData;
				if (!buffer || !buffer->rawVertexData) {
					continue;
				}
				std::uint64_t desc = 0;
				std::memcpy(&desc, &buffer->vertexDesc, sizeof(desc));
				const std::uint32_t stride = (desc & 0xF) * 4;
				const std::uint32_t uv = buffer->vertexDesc.GetAttributeOffset(RE::BSGraphics::Vertex::VA_TEXCOORD0);
				const std::uint32_t weights = buffer->vertexDesc.GetAttributeOffset(RE::BSGraphics::Vertex::VA_SKINNING);
				if (stride < 12 || weights + 12 > stride || !buffer->vertexDesc.HasFlag(RE::BSGraphics::Vertex::VF_SKINNED)) {
					continue;
				}

				// Which points this part draws.
				std::vector<bool>    mine(vertexCount, false);
				const std::uint16_t* tris = part.triList ? part.triList : buffer->rawIndexData;
				if (tris && part.triangles) {
					for (std::uint32_t i = 0; i < part.triangles * 3u; ++i) {
						if (tris[i] < vertexCount) {
							mine[tris[i]] = true;
						}
					}
				} else if (parts->numPartitions == 1) {
					mine.assign(vertexCount, true);
				} else {
					continue;
				}

				const auto point = [&](std::uint32_t i) {
					if (!moving.empty()) {
						return moving[i];
					}
					const auto* at = buffer->rawVertexData + static_cast<std::size_t>(i) * stride;
					Vec3        p;
					// Full precision goes by the room there is, not by the flag, which is not always right.
					if (uv >= 16 || uv == 0) {
						std::memcpy(&p, at, 12);
					} else {
						std::uint16_t h[3];
						std::memcpy(h, at, 6);
						p = { Half(h[0]), Half(h[1]), Half(h[2]) };
					}
					return p;
				};
				const auto toBone = [&](std::uint32_t a_bone, const Vec3& p) {
					const auto r = data->GetBoneDataSkinToBone(a_bone) * RE::NiPoint3{ p.x, p.y, p.z };
					return Vec3{ r.x, r.y, r.z };
				};
				// Bone numbers may count within this part or over the whole mesh. The right way round
				// puts the points close to their bones.
				double      near_[2] = { 0, 0 };
				bool        fits[2] = { part.bones != nullptr, true };
				const auto  bone = [&](int a_way, std::uint8_t a_index) -> std::uint32_t {
					return a_way == 0 ? (a_index < part.numBones ? part.bones[a_index] : 0xFFFFu) : a_index;
				};
				const std::uint32_t skip = (std::max)(1u, vertexCount / 300u);
				for (std::uint32_t i = 0; i < vertexCount; i += 1) {
					if (!mine[i] || i % skip) {
						continue;
					}
					const auto*   at = buffer->rawVertexData + static_cast<std::size_t>(i) * stride + weights;
					std::uint16_t w0;
					std::memcpy(&w0, at, 2);
					if (Half(w0) < 0.3f) {
						continue;
					}
					for (int way = 0; way < 2; ++way) {
						if (!fits[way]) {
							continue;
						}
						const auto b = bone(way, at[8]);
						if (b >= boneCount) {
							fits[way] = false;
							continue;
						}
						near_[way] += Length(toBone(b, point(i)));
					}
				}
				if (!fits[0] && !fits[1]) {
					continue;
				}
				const int way = !fits[1] || (fits[0] && near_[0] <= near_[1]) ? 0 : 1;

				for (std::uint32_t i = 0; i < vertexCount; ++i) {
					if (!mine[i]) {
						continue;
					}
					const auto*   at = buffer->rawVertexData + static_cast<std::size_t>(i) * stride + weights;
					std::uint16_t w[4];
					std::memcpy(w, at, 8);
					const Vec3 p = point(i);
					if (!std::isfinite(p.x + p.y + p.z)) {
						continue;
					}
					for (int k = 0; k < 4; ++k) {
						if (Half(w[k]) < kShare) {
							continue;
						}
						const auto b = bone(way, at[8 + k]);
						if (b >= boneCount || !skin->bones[b]) {
							continue;
						}
						if (!slots[b]) {
							auto*             node = skin->bones[b];
							const std::string name = node->name.c_str() ? node->name.c_str() : "";
							if (name.empty()) {
								continue;
							}
							auto [it, added] = a_out.skin.try_emplace(name);
							if (added) {
								it->second.name = name;
								it->second.rest = RestPose(data->GetBoneDataSkinToBone(b));
								a_out.nodes[name].reset(node);
							}
							slots[b] = &it->second;
						}
						slots[b]->points.push_back(toBone(b, p) * kUnit);
						++a_out.points;
						used = true;
					}
				}
			}
			a_out.pieces += used;
		}
	}

	void Forget() { g_forget = true; }

	std::shared_ptr<const Ready> Latest()
	{
		const std::scoped_lock lock(g_lock);
		return g_ready;
	}

	void Check(RE::NiAVObject* a_root, const RE::BSGeometry* a_ours)
	{
		const auto now = Clock::now();
		const bool forget = g_forget.load();
		std::shared_ptr<const Ready> old;
		{
			const std::scoped_lock lock(g_lock);
			if (g_pending) {
				old = std::exchange(g_ready, std::exchange(g_pending, nullptr));
			}
		}
		if (g_busy || !a_root || (!forget && now - g_last < kEvery)) {
			return;
		}
		g_last = now;

		std::vector<RE::BSGeometry*> found;
		std::uint64_t                signature = reinterpret_cast<std::uintptr_t>(a_root);
		RE::BSVisit::TraverseScenegraphGeometries(a_root, [&](RE::BSGeometry* a_geom) {
			if (a_geom && Counts(a_geom, a_ours)) {
				found.push_back(a_geom);
				// By name and size, not by address: some mods replace the same body many times a minute.
				const auto count = a_geom->GetGeometryRuntimeData().skinInstance->skinPartition->vertexCount;
				signature += (std::hash<std::string>{}(a_geom->name.c_str() ? a_geom->name.c_str() : "") ^ count) * 1099511628211ull;
			}
			return RE::BSVisit::BSVisitControl::kContinue;
		});
		if (found.empty() || (!forget && signature == g_signature)) {
			return;
		}
		g_signature = signature;
		g_forget = false;

		auto gathered = std::make_shared<Gathered>();
		for (auto* geom : found) {
			Read(geom, *gathered);
		}
		const double ms = std::chrono::duration<double, std::milli>(Clock::now() - now).count();
		if (gathered->skin.empty()) {
			SKSE::log::error("body: no skin could be read from {} meshes", found.size());
			return;
		}

		// The nodes must be let go of on this thread, so only the points go to the helper.
		auto ready = std::make_shared<Ready>();
		auto skin = std::make_shared<std::vector<BoneSkin>>();
		for (auto& [name, s] : gathered->skin) {
			skin->push_back(std::move(s));
		}
		static std::map<std::string, RE::NiPointer<RE::NiAVObject>> nodes;  // main thread, and the helper while busy
		nodes = std::move(gathered->nodes);
		const auto points = gathered->points;
		const auto pieces = gathered->pieces;
		g_busy = true;
		std::thread([ready, skin, points, pieces, ms] {
			const auto t0 = Clock::now();
			ready->forms = FitBody(*skin);
			for (const auto& f : ready->forms) {
				ready->nodes.push_back(nodes[f.name]);
			}
			ready->serial = ++g_serial;
			SKSE::log::info("body: {} shapes from {} meshes and {} skin points, read in {:.1f} ms, fitted in {:.1f} ms beside the game",
				ready->forms.size(), pieces, points, ms, std::chrono::duration<double, std::milli>(Clock::now() - t0).count());
			{
				const std::scoped_lock lock(g_lock);
				if (!ready->forms.empty()) {
					g_pending = ready;
				}
			}
			g_busy = false;
		}).detach();
	}
}
