// A standing figure for the offline tests, made of rounded rods with joints. Hand-made numbers.
#pragma once

#include "core/BodyShape.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <map>
#include <string>
#include <vector>

namespace hs
{
	inline BodySource Mannequin()
	{
		struct Rod
		{
			const char* name;
			Vec3        a, b;
			float       ra, rb;
		};
		const Rod rods[] = {
			{ "Head", { 0, 0.03f, 1.62f }, { 0, 0.03f, 1.72f }, 0.085f, 0.09f },
			{ "Neck", { 0, 0, 1.48f }, { 0, 0.01f, 1.60f }, 0.06f, 0.055f },
			{ "Spine2", { -0.08f, 0, 1.36f }, { 0.08f, 0, 1.36f }, 0.13f, 0.13f },
			{ "Spine1", { 0, 0, 1.05f }, { 0, 0, 1.28f }, 0.13f, 0.14f },
			{ "Pelvis", { -0.06f, 0, 0.95f }, { 0.06f, 0, 0.95f }, 0.12f, 0.12f },
			{ "R Clavicle", { 0.06f, -0.02f, 1.44f }, { 0.17f, -0.03f, 1.43f }, 0.06f, 0.06f },
			{ "L Clavicle", { -0.06f, -0.02f, 1.44f }, { -0.17f, -0.03f, 1.43f }, 0.06f, 0.06f },
			{ "R UpperArm", { 0.20f, -0.03f, 1.42f }, { 0.34f, -0.03f, 1.16f }, 0.06f, 0.045f },
			{ "L UpperArm", { -0.20f, -0.03f, 1.42f }, { -0.34f, -0.03f, 1.16f }, 0.06f, 0.045f },
			{ "R Forearm", { 0.34f, -0.03f, 1.16f }, { 0.44f, 0.04f, 0.94f }, 0.042f, 0.032f },
			{ "L Forearm", { -0.34f, -0.03f, 1.16f }, { -0.44f, 0.04f, 0.94f }, 0.042f, 0.032f },
			{ "R Hand", { 0.45f, 0.05f, 0.92f }, { 0.47f, 0.08f, 0.82f }, 0.03f, 0.025f },
			{ "L Hand", { -0.45f, 0.05f, 0.92f }, { -0.47f, 0.08f, 0.82f }, 0.03f, 0.025f },
			{ "R Thigh", { 0.10f, 0, 0.90f }, { 0.13f, 0, 0.50f }, 0.09f, 0.06f },
			{ "L Thigh", { -0.10f, 0, 0.90f }, { -0.13f, 0, 0.50f }, 0.09f, 0.06f },
			{ "R Calf", { 0.13f, 0, 0.50f }, { 0.15f, -0.03f, 0.10f }, 0.058f, 0.04f },
			{ "L Calf", { -0.13f, 0, 0.50f }, { -0.15f, -0.03f, 0.10f }, 0.058f, 0.04f },
			{ "Genitals", { 0, 0.13f, 0.90f }, { 0, 0.25f, 0.90f }, 0.02f, 0.02f },
		};
		BodySource out;
		for (const auto& r : rods) {
			BodySource::Bone bone;
			bone.name = r.name;
			bone.rest.at = r.a;
			BodySource::Link link;
			link.bone = static_cast<std::uint32_t>(out.bones.size());
			link.toBone.at = r.a * -1.0f;
			BodySource::Mesh mesh;
			const auto       id = static_cast<std::uint16_t>(out.links.size());
			out.bones.push_back(bone);
			out.links.push_back(link);

			const Vec3 d = r.b - r.a;
			const Vec3 z = d * (1 / Length(d));
			Vec3       x = std::abs(z.x) < 0.7f ? Cross(z, { 1, 0, 0 }) : Cross(z, { 0, 1, 0 });
			x = x * (1 / Length(x));
			const Vec3        y = Cross(z, x);
			constexpr int     rings = 33, turns = 24;
			for (int i = 0; i < rings; ++i) {
				const float t = static_cast<float>(i - 6) / 20, u = std::clamp(t, 0.0f, 1.0f);
				const float R = r.ra + (r.rb - r.ra) * u;
				const float past = t < 0 ? -t / 0.3f : t > 1 ? (t - 1) / 0.3f : 0;  // the round ends
				const float ring = R * std::sqrt((std::max)(0.0f, 1 - past * past));
				const Vec3  c = r.a + d * u + z * (past * R * (t < 0 ? -1.0f : 1.0f));
				for (int k = 0; k < turns; ++k) {
					const float a = 6.2831853f * static_cast<float>(k) / turns;
					mesh.points.push_back(c + (x * std::cos(a) + y * std::sin(a)) * ring);
					mesh.link.push_back({ id, id, id, id });
					mesh.weight.push_back({ 1, 0, 0, 0 });
				}
			}
			for (int i = 0; i + 1 < rings; ++i) {
				for (int k = 0; k < turns; ++k) {
					const auto at = [&](int p, int q) { return static_cast<std::uint32_t>(p * turns + q % turns); };
					for (const auto v : { at(i, k), at(i, k + 1), at(i + 1, k + 1), at(i, k), at(i + 1, k + 1), at(i + 1, k) }) {
						mesh.tris.push_back(v);
					}
				}
			}
			out.meshes.push_back(std::move(mesh));
		}
		return out;
	}

	// Private check against real bodies, which are not part of this project: meshes with their weights, in game units.
	inline BodySource LoadBody(const char* a_path)
	{
		std::ifstream f(a_path, std::ios::binary);
		const auto    number = [&] {
			std::uint32_t n = 0;
			f.read(reinterpret_cast<char*>(&n), 4);
			return n;
		};
		constexpr float                      unit = 0.0142875f;
		BodySource                           out;
		std::map<std::string, std::uint32_t> known;
		for (auto left = number(); left > 0; --left) {
			const auto                 points = number(), tris = number(), bones = number();
			BodySource::Mesh           mesh;
			std::vector<std::uint32_t> index(points * 4);
			mesh.points.resize(points);
			mesh.weight.resize(points);
			mesh.link.resize(points);
			mesh.tris.resize(tris * 3);
			f.read(reinterpret_cast<char*>(mesh.points.data()), static_cast<std::streamsize>(points * 12));
			f.read(reinterpret_cast<char*>(mesh.weight.data()), static_cast<std::streamsize>(points * 16));
			f.read(reinterpret_cast<char*>(index.data()), static_cast<std::streamsize>(points * 16));
			f.read(reinterpret_cast<char*>(mesh.tris.data()), static_cast<std::streamsize>(tris * 12));
			mesh.id = out.meshes.size() + 1;
			const auto first = static_cast<std::uint32_t>(out.links.size());
			for (std::uint32_t i = 0; i < points; ++i) {
				mesh.points[i] = mesh.points[i] * unit;
				for (std::uint32_t k = 0; k < 4; ++k) {
					mesh.link[i][k] = static_cast<std::uint16_t>(first + index[i * 4 + k]);
				}
			}
			for (std::uint32_t b = 0; b < bones; ++b) {
				char  name[65]{};
				float x[13];
				f.read(name, 64);
				f.read(reinterpret_cast<char*>(x), 52);
				BodySource::Link link;
				std::memcpy(link.toBone.turn.m, x, 36);
				link.toBone.at = Vec3{ x[9], x[10], x[11] } * unit;
				link.toBone.scale = x[12];
				const auto [it, fresh] = known.try_emplace(name, static_cast<std::uint32_t>(out.bones.size()));
				if (fresh) {
					BodySource::Bone bone;
					bone.name = name;
					for (int i = 0; i < 3; ++i) {
						for (int j = 0; j < 3; ++j) {
							bone.rest.turn.m[i][j] = link.toBone.turn.m[j][i];
						}
					}
					bone.rest.scale = 1 / link.toBone.scale;
					bone.rest.at = (bone.rest.turn * link.toBone.at) * -bone.rest.scale;
					out.bones.push_back(bone);
				}
				link.bone = it->second;
				out.links.push_back(link);
			}
			out.meshes.push_back(std::move(mesh));
		}
		return out;
	}

	// How he stands. Angles in radians.
	struct Stance
	{
		Vec3  shift;
		float turn = 0;                          // the whole body
		float arms = 0, bend = 0, nod = 0, look = 0;  // arms down (below 0: up), forward at the hips, head
	};

	inline void Stand(const std::vector<BodySource::Bone>& a_bones, const Stance& s, std::vector<BonePose>& out)
	{
		const auto lower = [](std::string n) {
			std::transform(n.begin(), n.end(), n.begin(), [](char c) { return static_cast<char>(c >= 'A' && c <= 'Z' ? c + 32 : c); });
			return n;
		};
		const auto find = [&](const char* what, Vec3 otherwise) {
			for (const auto& b : a_bones) {
				if (lower(b.name).find(what) != std::string::npos) {
					return b.rest.at;
				}
			}
			return otherwise;
		};
		const Vec3 right = find("r upperarm", {}), left = find("l upperarm", {}), hip = find("pelvis", {}), neck = find("neck", { 0, -0.03f, 1.60f });
		const auto about = [](BonePose& p, const Vec3& c, const Vec3& axis, float a) {
			const auto round = [&](const Vec3& v) { return v * std::cos(a) + Cross(axis, v) * std::sin(a) + axis * (Dot(axis, v) * (1 - std::cos(a))); };
			p.at = c + round(p.at - c);
			for (int j = 0; j < 3; ++j) {
				const Vec3 v = round({ p.turn.m[0][j], p.turn.m[1][j], p.turn.m[2][j] });
				p.turn.m[0][j] = v.x;
				p.turn.m[1][j] = v.y;
				p.turn.m[2][j] = v.z;
			}
		};
		out.clear();
		for (const auto& b : a_bones) {
			BonePose   p = b.rest;
			const auto n = lower(b.name);
			const auto has = [&](const char* w) { return n.find(w) != std::string::npos; };
			if (has("upperarm") || has("forearm") || has("hand") || has("finger")) {
				const bool r = b.rest.at.x > 0;
				about(p, r ? right : left, { 0, 1, 0 }, r ? s.arms : -s.arms);
			}
			if ((RegionOf(b.name) == Region::kHead && !has("neck")) || has("nose") || has("brow") || has("cheek")) {
				about(p, neck, { 1, 0, 0 }, -s.nod);
				about(p, neck, { 0, 0, 1 }, s.look);
			}
			if (!has("pelvis") && !has("thigh") && !has("calf") && !has("foot") && !has("toe") && !has("genital") && !has("butt") && !has("anus")) {
				about(p, hip, { 1, 0, 0 }, -s.bend);
			}
			about(p, {}, { 0, 0, 1 }, s.turn);
			p.at += s.shift;
			out.push_back(p);
		}
	}

	// The whole skin, worked out the slow and simple way, to check the quick one against.
	struct SlowSkin
	{
		const Body*       body = nullptr;
		std::vector<Vec3> at;
		std::vector<Vec3> lo, hi;  // around every sixteen triangles

		void Set(const Body& a_body, const std::vector<BonePose>& a_bones)
		{
			body = &a_body;
			at.assign(a_body.points.size(), {});
			for (std::size_t i = 0; i < at.size(); ++i) {
				for (std::size_t k = 0; k < 4; ++k) {
					const auto& p = a_body.points[i];
					const auto& l = a_body.links[p.link[k]];
					at[i] += a_bones[l.bone].Out(l.toBone.Out(a_body.rest[i])) * p.weight[k];
				}
			}
			lo.assign(a_body.tris.size() / 16 + 1, { 1e9f, 1e9f, 1e9f });
			hi.assign(lo.size(), { -1e9f, -1e9f, -1e9f });
			for (std::size_t i = 0; i < a_body.tris.size(); ++i) {
				for (const auto p : a_body.tris[i].p) {
					lo[i / 16] = { (std::min)(lo[i / 16].x, at[p].x), (std::min)(lo[i / 16].y, at[p].y), (std::min)(lo[i / 16].z, at[p].z) };
					hi[i / 16] = { (std::max)(hi[i / 16].x, at[p].x), (std::max)(hi[i / 16].y, at[p].y), (std::max)(hi[i / 16].z, at[p].z) };
				}
			}
		}
		// Below 0: inside.
		float Distance(const Vec3& p, int* a_tri = nullptr) const
		{
			float best = 1e9f, sign = 1;
			for (std::size_t b = 0; b < lo.size(); ++b) {
				const Vec3 off{ (std::max)({ lo[b].x - p.x, 0.0f, p.x - hi[b].x }), (std::max)({ lo[b].y - p.y, 0.0f, p.y - hi[b].y }), (std::max)({ lo[b].z - p.z, 0.0f, p.z - hi[b].z }) };
				if (Dot(off, off) > best * best) {
					continue;
				}
				for (std::size_t i = b * 16; i < (std::min)(body->tris.size(), b * 16 + 16); ++i) {
					const auto& t = body->tris[i];
					float       w[3];
					const Vec3  q = ClosestOn(p, at[t.p[0]], at[t.p[1]], at[t.p[2]], w);
					const float l = Length(p - q);
					Vec3        n = Cross(at[t.p[1]] - at[t.p[0]], at[t.p[2]] - at[t.p[0]]);
					n = n * (1 / (std::max)(1e-12f, Length(n)));
					const float side = Dot(p - q, n);
					// Where two meet at an edge, the one that faces the point most says which side it is on.
					if (l < best - 1e-6f || (l < best + 1e-6f && std::abs(side) > std::abs(sign))) {
						best = (std::min)(best, l);
						sign = side;
						if (a_tri) {
							*a_tri = static_cast<int>(i);
						}
					}
				}
			}
			return sign < 0 ? -best : best;
		}
	};
}
