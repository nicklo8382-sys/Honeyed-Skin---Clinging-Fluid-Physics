#include "pch.h"

#include "game/BodyReader.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <functional>
#include <map>
#include <mutex>
#include <thread>

namespace hs::BodyReader
{
	namespace
	{
		using Clock = std::chrono::steady_clock;
		constexpr float kUnit = 0.0142875f;     // metres in a game unit
		constexpr auto  kEvery = std::chrono::milliseconds(500);

		std::mutex                   g_lock;
		std::shared_ptr<Ready>       g_ready;    // swapped on the main thread only, so old nodes are let go there
		std::shared_ptr<Ready>       g_making;   // the helper is at work on it while busy; main thread only
		std::atomic<bool>            g_busy{ false };
		std::atomic<bool>            g_forget{ true };
		std::atomic<bool>            g_keptClear{ false };  // the skin kept of each person is to be thrown away
		std::atomic<int>             g_madeLast{ 0 };
		// The skin kept of each person, by who they are and what they look like. A person can be kept
		// more than once: small loose pieces come and go, and each way they look is its own skin.
		struct Kept
		{
			std::uint32_t               id = 0;
			std::uint64_t               looks = 0;
			std::shared_ptr<const Body> body;
			std::uint64_t               used = 0;
			std::vector<std::uint64_t>  meshes;  // the meshes it was made from, in their order
			std::vector<std::string>    bones;   // and the bones: a body is only used again for the very same ones in the same order
		};
		std::vector<Kept> g_kept;
		std::mutex        g_keptLock;
		std::uint64_t     g_keptTurn = 0;
		constexpr std::size_t kKeptMost = 16;

		std::vector<std::uint64_t> MeshIds(const BodySource& a_source)
		{
			std::vector<std::uint64_t> ids;
			for (const auto& mesh : a_source.meshes) {
				ids.push_back(mesh.id);
			}
			return ids;
		}
		std::vector<std::string> BoneNames(const BodySource& a_source)
		{
			std::vector<std::string> names;
			for (const auto& bone : a_source.bones) {
				names.push_back(bone.name);
			}
			return names;
		}
		// The body kept for this person as they are now, or null. Any thread.
		std::shared_ptr<const Body> KeptFor(std::uint32_t a_id, std::uint64_t a_looks, const BodySource& a_source)
		{
			const std::scoped_lock lock(g_keptLock);
			for (auto& k : g_kept) {
				if (k.id == a_id && k.looks == a_looks && k.meshes == MeshIds(a_source) && k.bones == BoneNames(a_source)) {
					k.used = ++g_keptTurn;
					return k.body;
				}
			}
			return nullptr;
		}
		bool IsKept(std::uint32_t a_id, std::uint64_t a_looks)
		{
			const std::scoped_lock lock(g_keptLock);
			return std::any_of(g_kept.begin(), g_kept.end(), [&](const Kept& a_k) { return a_k.id == a_id && a_k.looks == a_looks; });
		}
		void Keep(std::uint32_t a_id, std::uint64_t a_looks, const BodySource& a_source, std::shared_ptr<const Body> a_body)
		{
			const std::scoped_lock lock(g_keptLock);
			std::erase_if(g_kept, [&](const Kept& a_k) { return a_k.id == a_id && a_k.looks == a_looks; });
			if (g_kept.size() >= kKeptMost) {  // the one not used for longest goes
				g_kept.erase(std::min_element(g_kept.begin(), g_kept.end(), [](const Kept& a_a, const Kept& a_b) { return a_a.used < a_b.used; }));
			}
			g_kept.push_back({ a_id, a_looks, std::move(a_body), ++g_keptTurn, MeshIds(a_source), BoneNames(a_source) });
		}
		std::atomic<std::uint32_t>   g_serial{ 0 };

		// Main thread only.
		Clock::time_point g_last{};
		std::uint64_t     g_signature = 0;
		std::uint64_t     g_seen = 0;  // the last one, whether read or not
		Clock::time_point g_searched{};
		bool              g_missing = false;  // something he wore is gone: read him again soon

		std::string Lower(const char* a_text)
		{
			std::string s = a_text ? a_text : "";
			for (char& c : s) {
				c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
			}
			return s;
		}

		// Skin and clothes that can be seen. Not hair, painted-on layers or hidden helper shapes.
		bool g_inner = false;

		// 1 the rim of his bottom, 2 the passage behind it, 3 the lining of his mouth, 4 his tongue, 0 none of them.
		std::uint8_t Inside(const std::string& a_lower)
		{
			if (a_lower.find("tongue") != std::string::npos) {
				return 4;
			}
			if (a_lower.find("anus") != std::string::npos) {
				return a_lower.find("rim") != std::string::npos ? 1 : 2;
			}
			return a_lower.find("maw") != std::string::npos ? 3 : 0;
		}

		// a_own: the root of the player's body, when the mesh is his. The game hides that root in first person
		// (all of him at once); he is still there for the liquid, so that does not count as hidden. What is
		// hidden below it (something taken off, a part a mod switched off) still does. Until 0.9.37 a body
		// read while he looked through his own eyes, as happens when someone near him comes or goes, was
		// the others' only, with nothing of him in it.
		bool Counts(RE::BSGeometry* a_geom, const RE::BSGeometry* a_ours, const RE::NiAVObject* a_own = nullptr)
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
			if (feature == Feature::kHairTint ||
				static_cast<RE::BSLightingShaderMaterialBase*>(prop->material)->materialAlpha < 0.05f) {
				return false;
			}
			const auto name = Lower(a_geom->name.c_str());
			if (name == "strand") {
				return false;  // liquid of another mod
			}
			for (const char* word : { "ovl", "collision", "virtual", "hdt", "hair", "brow", "lash", "teeth", "sheen", "fluid" }) {
				if (name.find(word) != std::string::npos) {
					return false;
				}
			}
			// What is inside him: only for the tests that start there.
			if (const auto in = Inside(name); in != 0 && !(g_inner && in == 4)) {  // only his tongue, and only when asked
				return false;
			}
			for (const RE::NiAVObject* up = a_geom->parent; up && up != a_own; up = up->parent) {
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
			BodySource                                 source;
			std::map<std::string, std::uint32_t>       known;  // bones by name
			std::vector<RE::NiPointer<RE::NiAVObject>> nodes;  // one for each bone
			std::vector<Ready::Mesh>                   meshes;
			std::vector<Ready::Face>                   faces;
			std::size_t                                points = 0;
		};

		BonePose ToBone(const RE::NiTransform& a_t)
		{
			BonePose p;
			for (int i = 0; i < 3; ++i) {
				for (int j = 0; j < 3; ++j) {
					p.turn.m[i][j] = a_t.rotate.entry[i][j];
				}
			}
			p.at = Vec3{ a_t.translate.x, a_t.translate.y, a_t.translate.z } * kUnit;
			p.scale = a_t.scale > 1e-4f ? a_t.scale : 1.0f;
			return p;
		}

		// Where a face's points are now, in game units. False if it can't be read.
		bool Moving(RE::BSGeometry* a_geom, std::uint32_t a_count, const std::function<void(const float*)>& a_use)
		{
			auto* face = a_geom->AsDynamicTriShape();
			if (!face) {
				return false;
			}
			auto& run = face->GetDynamicTrishapeRuntimeData();
			run.lock.Lock();
			const bool good = run.dynamicData && run.dataSize >= a_count * 16;
			if (good) {
				a_use(static_cast<const float*>(run.dynamicData));
			}
			run.lock.Unlock();
			return good;
		}

		// Where a bone was when the mesh was made.
		BonePose RestPose(const BonePose& a_toBone)
		{
			BonePose p;
			for (int i = 0; i < 3; ++i) {
				for (int j = 0; j < 3; ++j) {
					p.turn.m[i][j] = a_toBone.turn.m[j][i];
				}
			}
			p.scale = 1 / a_toBone.scale;
			p.at = (p.turn * a_toBone.at) * -p.scale;
			return p;
		}

		// Takes a copy of everything that is needed, so the rest of the work can run elsewhere.
		// a_nth: which of the people it is. Each one's skin is moved a long way aside in its own space, and
		// its bones with it, so that it bends just as before but two people never count as one skin.
		void Read(RE::BSGeometry* a_geom, Gathered& a_out, std::size_t a_nth, std::uint32_t a_id)
		{
			const Vec3 shift{ 10.0f * static_cast<float>(a_nth), 0, 0 };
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
			if (a_geom->AsDynamicTriShape()) {
				moving.reserve(vertexCount);
				if (!Moving(a_geom, vertexCount, [&](const float* v) {
						for (std::uint32_t i = 0; i < vertexCount; ++i) {
							moving.push_back({ v[i * 4], v[i * 4 + 1], v[i * 4 + 2] });
						}
					})) {
					return;
				}
			}

			BodySource::Mesh mesh;
			mesh.points.resize(vertexCount);
			mesh.link.resize(vertexCount);
			mesh.weight.resize(vertexCount);
			std::vector<std::uint32_t> slots(boneCount, 0xFFFFFFFF);  // links of this mesh
			std::vector<bool>          taken(vertexCount, false);
			Ready::Mesh                from;
			from.geom.reset(a_geom);
			from.name = a_geom->name.c_str() ? a_geom->name.c_str() : "";
			from.count = vertexCount;
			from.who = a_id;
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
					if (!mine[i] || taken[i]) {
						continue;
					}
					const auto*   at = buffer->rawVertexData + static_cast<std::size_t>(i) * stride + weights;
					std::uint16_t w[4];
					std::memcpy(w, at, 8);
					const Vec3 p = point(i);
					if (!std::isfinite(p.x + p.y + p.z)) {
						continue;
					}
					mesh.points[i] = p * kUnit + shift;
					for (std::size_t k = 0; k < 4; ++k) {
						const float share = Half(w[k]);
						const auto  b = bone(way, at[8 + k]);
						if (!(share > 0.001f) || share > 1.5f || b >= boneCount || !skin->bones[b]) {
							continue;
						}
						if (slots[b] == 0xFFFFFFFF) {
							auto*             node = skin->bones[b];
							const std::string name = node->name.c_str() ? node->name.c_str() : "";
							auto              toBone_ = ToBone(data->GetBoneDataSkinToBone(b));
							toBone_.at = toBone_.at - toBone_.turn * (shift * toBone_.scale);
							// Bones without a name are told apart by where they are.
							const auto [it, added] = a_out.known.try_emplace(std::to_string(a_nth) + ":" + (name.empty() ? std::to_string(reinterpret_cast<std::uintptr_t>(node)) : name), static_cast<std::uint32_t>(a_out.nodes.size()));
							if (added) {
								from.bones.push_back({ static_cast<std::uint32_t>(a_out.nodes.size()), b });
								a_out.nodes.emplace_back(node);
								a_out.source.bones.push_back({ name, RestPose(toBone_) });
							}
							slots[b] = static_cast<std::uint32_t>(a_out.source.links.size());
							a_out.source.links.push_back({ it->second, toBone_ });
						}
						mesh.link[i][k] = static_cast<std::uint16_t>(slots[b]);
						mesh.weight[i][k] = share;
					}
					taken[i] = true;
					++a_out.points;
				}
				if (tris) {
					for (std::uint32_t i = 0; i < part.triangles * 3u; ++i) {
						mesh.tris.push_back(tris[i]);
					}
				}
			}
			if (mesh.tris.empty()) {
				return;
			}
			mesh.inner = Inside(Lower(from.name.c_str()));
			if (auto* prop = netimmerse_cast<RE::BSLightingShaderProperty*>(a_geom->GetGeometryRuntimeData().shaderProperty.get()); prop && prop->material) {
				using Feature = RE::BSShaderMaterial::Feature;
				const auto feature = prop->material->GetFeature();
				mesh.worn = mesh.inner == 0 && feature != Feature::kFaceGen && feature != Feature::kFaceGenRGBTint && feature != Feature::kEye;
			}
			mesh.id = std::hash<std::string>{}(from.name) ^ (static_cast<std::uint64_t>(vertexCount) << 40) ^ (a_id * 0x9E3779B97F4A7C15ull);
			if (!moving.empty()) {
				Ready::Face face;
				face.geom.reset(a_geom);
				face.mesh = static_cast<std::uint32_t>(a_out.source.meshes.size());
				face.count = vertexCount;
				face.shift = shift;
				a_out.faces.push_back(std::move(face));
			}
			a_out.meshes.push_back(std::move(from));
			a_out.source.meshes.push_back(std::move(mesh));
		}
	}

	void Follow(Ready& a_ready, const std::vector<Who>& a_who, const RE::BSGeometry* a_ours, std::vector<std::uint32_t>& a_new)
	{
		a_new.clear();
		const auto rootOf = [&](std::uint32_t a_id) -> RE::NiAVObject* {
			for (const auto& w : a_who) {
				if (w.id == a_id) {
					return w.root;
				}
			}
			return nullptr;
		};
		const auto current = [&](const Ready::Mesh& m) {
			const RE::NiAVObject* up = m.geom.get();
			const auto*           root = rootOf(m.who);
			while (up && up != root) {
				up = up->parent;
			}
			up = root ? up : nullptr;
			const auto* skin = up ? m.geom->GetGeometryRuntimeData().skinInstance.get() : nullptr;
			if (!skin || !skin->skinData || !skin->bones) {
				return false;
			}
			const auto count = skin->skinData->GetBoneCount();
			return std::all_of(m.bones.begin(), m.bones.end(), [&](const auto& b) { return b[1] < count && skin->bones[b[1]] == a_ready.nodes[b[0]].get(); });
		};
		std::vector<Ready::Mesh*> lost;
		const auto                nowMs = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()).count();
		a_ready.gone.assign(a_ready.meshes.size(), 0);
		for (std::size_t i = 0; i < a_ready.meshes.size(); ++i) {
			auto& m = a_ready.meshes[i];
			if (current(m)) {
				m.lostMs = 0;
				continue;
			}
			lost.push_back(&m);
			if (!m.lostMs) {
				m.lostMs = nowMs;
			}
			// The game swaps meshes for new copies within a frame or two. This one he has taken off.
			a_ready.gone[i] = nowMs - m.lostMs > 120;
		}
		g_missing = std::any_of(a_ready.gone.begin(), a_ready.gone.end(), [](char c) { return c != 0; });
		if (lost.empty() || Clock::now() - g_searched < std::chrono::milliseconds(50)) {
			return;
		}
		g_searched = Clock::now();
		for (const auto& who : a_who) {
		if (!who.root) {
			continue;
		}
		RE::BSVisit::TraverseScenegraphGeometries(who.root, [&](RE::BSGeometry* a_geom) {
			if (!a_geom || !Counts(a_geom, a_ours, who.id == 0 ? who.root : nullptr)) {
				return RE::BSVisit::BSVisitControl::kContinue;
			}
			auto*      skin = a_geom->GetGeometryRuntimeData().skinInstance.get();
			const auto count = skin->skinPartition->vertexCount;
			const auto bones = skin->skinData->GetBoneCount();
			const auto it = std::find_if(lost.begin(), lost.end(), [&](const Ready::Mesh* m) { return m && m->who == who.id && m->count == count && m->name == (a_geom->name.c_str() ? a_geom->name.c_str() : ""); });
			if (it == lost.end()) {
				return RE::BSVisit::BSVisitControl::kContinue;
			}
			auto& m = **it;
			// All of its bones or none: half a set would tear the skin.
			if (std::any_of(m.bones.begin(), m.bones.end(), [&](const auto& b) { return b[1] >= bones || !skin->bones[b[1]]; })) {
				return RE::BSVisit::BSVisitControl::kContinue;
			}
			for (const auto& b : m.bones) {
				if (a_ready.nodes[b[0]].get() != skin->bones[b[1]]) {
					a_ready.nodes[b[0]].reset(skin->bones[b[1]]);
					a_new.push_back(b[0]);
				}
			}
			for (auto& f : a_ready.faces) {
				if (f.geom == m.geom && f.count == count) {
					f.geom.reset(a_geom);
				}
			}
			m.geom.reset(a_geom);
			*it = nullptr;
			return RE::BSVisit::BSVisitControl::kContinue;
		});
		}
		static int said = 0;
		if (!a_new.empty() && ++said <= 40) {
			SKSE::log::info("body: the game made parts of him anew: {} bones found again", a_new.size());
		}
	}

	void FollowFaces(const Ready& a_ready, std::vector<Vec3>& a_rest)
	{
		for (const auto& f : a_ready.faces) {
			Moving(f.geom.get(), f.count, [&](const float* v) {
				for (const auto& [mine, theirs] : f.points) {
					const Vec3 p = Vec3{ v[theirs * 4], v[theirs * 4 + 1], v[theirs * 4 + 2] } * kUnit + f.shift;
					if (std::isfinite(p.x + p.y + p.z)) {
						a_rest[mine] = p;
					}
				}
			});
		}
	}

	void Forget() { g_forget = true; }

	void Warm(const std::vector<Who>& a_ahead, const RE::BSGeometry* a_ours)
	{
		static Clock::time_point last;
		const auto               now = Clock::now();
		if (g_busy || g_making || g_forget.load() || now - last < std::chrono::milliseconds(300)) {
			return;
		}
		last = now;
		for (const auto& who : a_ahead) {
			if (!who.root || who.id == 0) {
				continue;
			}
			std::vector<RE::BSGeometry*> found;
			std::uint64_t                looks = 0;
			RE::BSVisit::TraverseScenegraphGeometries(who.root, [&](RE::BSGeometry* a_geom) {
				if (a_geom && Counts(a_geom, a_ours, nullptr)) {
					found.push_back(a_geom);
					const auto count = a_geom->GetGeometryRuntimeData().skinInstance->skinPartition->vertexCount;
					looks += (std::hash<std::string>{}(a_geom->name.c_str() ? a_geom->name.c_str() : "") ^ count) * 1099511628211ull + 1;
				}
				return RE::BSVisit::BSVisitControl::kContinue;
			});
			if (found.empty() || IsKept(who.id, looks)) {
				continue;
			}
			auto got = std::make_shared<Gathered>();
			for (auto* geom : found) {
				Read(geom, *got, 0, who.id);
			}
			// Only the plain numbers go to the helper: nodes and meshes are let go of here.
			got->nodes.clear();
			got->meshes.clear();
			got->faces.clear();
			if (got->source.meshes.empty()) {
				continue;
			}
			g_busy = true;
			std::thread([got, id = who.id, looks] {
				const auto t0 = Clock::now();
				auto       body = std::make_shared<const Body>(MakeBody(got->source));
				Keep(id, looks, got->source, body);
				SKSE::log::info("body: the skin of {:08X}, who is not near enough yet, made ahead in {:.0f} ms ({} triangles)", id, std::chrono::duration<double, std::milli>(Clock::now() - t0).count(), body->tris.size());
				g_busy = false;
			}).detach();
			return;  // one at a time
		}
	}

	void Inner(bool a_on)
	{
		if (g_inner != a_on) {
			g_inner = a_on;
			g_forget = true;
		}
	}

	std::shared_ptr<Ready> Latest()
	{
		const std::scoped_lock lock(g_lock);
		return g_ready;
	}

	namespace
	{
		constexpr std::uint32_t kSmallPiece = 400;  // points
	}

	void Check(const std::vector<Who>& a_who, const RE::BSGeometry* a_ours)
	{
		auto* a_root = a_who.empty() ? nullptr : a_who[0].root;
		const auto now = Clock::now();
		const bool forget = g_forget.load();
		std::shared_ptr<Ready>       old;
		{
			const std::scoped_lock lock(g_lock);
			if (g_making && !g_busy) {
				if (!g_making->body.tris.empty()) {
					old = std::exchange(g_ready, g_making);
				}
				g_making = nullptr;
			}
		}
		// When who is in it has just changed (someone came near or went), it is looked at five times as often
		// for two seconds: the new body is wanted soon, or liquid goes through the one who came.
		static std::uint64_t   whoBefore = 0;
		static Clock::time_point hurry;
		std::uint64_t          whoNow = 0;
		for (std::size_t nth = 0; nth < a_who.size(); ++nth) {
			whoNow += reinterpret_cast<std::uintptr_t>(a_who[nth].root) * (2 * nth + 1) + a_who[nth].id;
		}
		if (whoNow != std::exchange(whoBefore, whoNow)) {
			hurry = now + std::chrono::seconds(2);
		}
		if (g_busy || !a_root || (!forget && now - g_last < (g_missing || now < hurry ? kEvery / 5 : kEvery))) {
			return;
		}
		g_last = now;

		struct Found
		{
			RE::BSGeometry* geom;
			std::size_t     nth;
			std::uint32_t   id;
		};
		std::vector<Found> found;
		std::uint64_t      signature = 0, big = 0;
		std::vector<std::uint64_t> own(a_who.size(), 0);  // what each person looks like, for the skin kept of them
		for (std::size_t nth = 0; nth < a_who.size(); ++nth) {
		if (!a_who[nth].root) {
			continue;
		}
		const std::uint64_t whose = reinterpret_cast<std::uintptr_t>(a_who[nth].root) * (2 * nth + 1) + a_who[nth].id;
		signature += whose;
		big += whose;
		RE::BSVisit::TraverseScenegraphGeometries(a_who[nth].root, [&](RE::BSGeometry* a_geom) {
			if (a_geom && Counts(a_geom, a_ours, a_who[nth].id == 0 ? a_who[nth].root : nullptr)) {
				found.push_back({ a_geom, nth, a_who[nth].id });
				// By name and size, not by address: some mods replace the same body many times a minute.
				const auto count = a_geom->GetGeometryRuntimeData().skinInstance->skinPartition->vertexCount;
				const auto part = (std::hash<std::string>{}(a_geom->name.c_str() ? a_geom->name.c_str() : "") ^ count) * 1099511628211ull;
				signature += part;
				own[nth] += part + 1;
				if (count >= kSmallPiece) {
					big += part;
				}
			}
			return RE::BSVisit::BSVisitControl::kContinue;
		});
		}
		// While the game is putting him together again pieces are missing for a moment: wait until
		// he looks the same twice.
		// Small loose bits can come and go all the time in a scene: those get a little longer.
		static int           same = 0;
		static std::uint64_t bigBefore = 0;
		same = signature == std::exchange(g_seen, signature) ? same + 1 : 0;
		const bool steady = same >= (big == bigBefore ? 3 : 1);
		if (found.empty() || (!forget && (signature == g_signature || !steady))) {
			return;
		}
		bigBefore = big;
		g_signature = signature;
		g_forget = false;
		std::string names;
		for (const auto& f : found) {
			names += std::format("{}{}{} ({})", names.empty() ? "" : ", ", f.nth ? std::format("[person {}] ", f.nth + 1) : "", f.geom->name.c_str() ? f.geom->name.c_str() : "?", f.geom->GetGeometryRuntimeData().skinInstance->skinPartition->vertexCount);
		}
		SKSE::log::info("body: reading {}", names);
		// The bones of each head, by name: the tests at his mouth look for those of his lips.
		for (const auto& f : found) {
			if (Lower(f.geom->name.c_str()).find("head") == std::string::npos) {
				continue;
			}
			auto*       skin = f.geom->GetGeometryRuntimeData().skinInstance.get();
			const auto  count = skin->skinData->GetBoneCount();
			std::string list;
			int         none = 0;
			for (std::uint32_t b = 0; b < count && b < 80; ++b) {
				auto* node = skin->bones[b];
				none += node ? 0 : 1;
				list += std::format("{}{}", list.empty() ? "" : ", ", !node ? "(none)" : node->name.c_str() ? node->name.c_str() : "(no name)");
			}
			SKSE::log::info("body: {} has {} bones, {} of them not there: {}", f.geom->name.c_str() ? f.geom->name.c_str() : "?", count, none, list);
		}

		// Each person by themselves: their skin is made once and kept (see Kept), so that someone coming or
		// going costs their own skin only and not everybody's again.
		struct Part
		{
			std::shared_ptr<Gathered> got;
			std::uint32_t             id = 0;
			std::uint64_t             looks = 0;
		};
		auto parts = std::make_shared<std::vector<Part>>();
		for (std::size_t nth = 0; nth < a_who.size(); ++nth) {
			Part part{ std::make_shared<Gathered>(), a_who[nth].id, own[nth] };
			for (const auto& f : found) {
				if (f.nth == nth) {
					Read(f.geom, *part.got, 0, f.id);
				}
			}
			if (!part.got->source.meshes.empty()) {
				parts->push_back(std::move(part));
			}
		}
		const double ms = std::chrono::duration<double, std::milli>(Clock::now() - now).count();
		if (parts->empty()) {
			SKSE::log::error("body: no skin could be read from {} meshes", found.size());
			return;
		}

		// Nodes and faces may only be let go of on this thread. The helper gets the plain numbers; what
		// it hands back is taken over at a later check, on this thread again.
		auto          ready = std::make_shared<Ready>();
		std::uint32_t bonesBefore = 0, meshesBefore = 0;
		std::size_t   meshCount = 0;
		for (auto& part : *parts) {
			auto& got = *part.got;
			for (auto& mesh : got.meshes) {
				for (auto& b : mesh.bones) {
					b[0] += bonesBefore;
				}
			}
			for (auto& face : got.faces) {
				face.mesh += meshesBefore;
			}
			ready->nodes.insert(ready->nodes.end(), std::make_move_iterator(got.nodes.begin()), std::make_move_iterator(got.nodes.end()));
			ready->meshes.insert(ready->meshes.end(), std::make_move_iterator(got.meshes.begin()), std::make_move_iterator(got.meshes.end()));
			ready->faces.insert(ready->faces.end(), std::make_move_iterator(got.faces.begin()), std::make_move_iterator(got.faces.end()));
			bonesBefore += static_cast<std::uint32_t>(got.source.bones.size());
			meshesBefore += static_cast<std::uint32_t>(got.source.meshes.size());
			meshCount += got.source.meshes.size();
		}
		if (forget) {
			g_keptClear = true;  // asked to read again: nothing kept is trusted
		}
		g_making = ready;
		g_busy = true;
		std::thread([ready = ready.get(), parts, ms, meshCount] {
			const auto t0 = Clock::now();
			if (g_keptClear.exchange(false)) {
				const std::scoped_lock lock(g_keptLock);
				g_kept.clear();
			}
			int           made = 0;
			std::uint32_t meshes = 0;
			bool          first = true;
			for (const auto& part : *parts) {
				std::shared_ptr<const Body> body = KeptFor(part.id, part.looks, part.got->source);
				if (!body) {
					body = std::make_shared<const Body>(MakeBody(part.got->source));
					++made;
					Keep(part.id, part.looks, part.got->source, body);
				}
				ready->people.push_back({ part.id, static_cast<std::uint32_t>(first ? 0 : ready->body.tris.size()), 0 });
				if (first) {
					ready->body = *body;
					first = false;
				} else {
					Join(ready->body, *body, meshes);
				}
				meshes += static_cast<std::uint32_t>(part.got->source.meshes.size());
				ready->people.back()[2] = static_cast<std::uint32_t>(ready->body.tris.size());
			}
			g_madeLast = made;
			for (std::uint32_t i = 0; i < ready->body.points.size(); ++i) {
				for (auto& f : ready->faces) {
					if (ready->body.points[i].mesh == f.mesh) {
						f.points.push_back({ i, ready->body.points[i].index });
					}
				}
			}
			ready->serial = ++g_serial;
			const auto& b = ready->body;
			SKSE::log::info("body: {} points and {} triangles from {} meshes and {} bones ({} triangles under another layer left out, {} meshes that move by themselves), read in {:.1f} ms, sorted in {:.1f} ms beside the game (placing {:.0f}, seams {:.0f}, covered and patches {:.0f}, finer skin {:.0f})",
				b.points.size(), b.tris.size(), meshCount, b.bones.size(), b.hidden, ready->faces.size(), ms, std::chrono::duration<double, std::milli>(Clock::now() - t0).count(), b.took[0], b.took[1], b.took[2], b.took[3]);
			SKSE::log::info("body: {} people, the skin of {} made anew, of {} kept from before", parts->size(), g_madeLast.load(), parts->size() - static_cast<std::size_t>(g_madeLast.load()));
			g_busy = false;
		}).detach();
	}
}
