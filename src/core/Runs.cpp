#include "core/Runs.h"

#include <algorithm>
#include <cmath>

namespace hs
{
	namespace
	{
		float Wide(float volume) { return std::clamp(0.55f * std::cbrt(volume), 0.003f, 0.022f); }  // m, half across
		Vec3  DownOn(const Vec3& n) { return Vec3{ 0, 0, -1 } + n * n.z; }                          // the way down, along a face
	}

	bool Runs::Add(const Scene& scene, const Vec3& at, float volume)
	{
		Scene::Hit hit;
		if (!(volume > 0) || !scene.Beside(at, 0.04f, hit) || hit.normal.z >= Scene::kFlat) {
			return false;
		}
		// Into one that is right there already
		const float reach = Wide(volume);
		for (auto& r : runs) {
			if (Length(r.at - hit.at) < reach + Wide(r.volume)) {
				r.volume += volume;
				++joined;
				return true;
			}
		}
		if (runs.size() >= kMost) {
			return false;
		}
		Run r;
		r.at = hit.at;
		r.normal = hit.normal;
		r.volume = volume;
		runs.push_back(r);
		return true;
	}

	void Runs::Release()
	{
		for (const auto& r : runs) {
			off.push_back({ r.at + r.normal * 0.01f, {}, r.volume, true });
		}
		runs.clear();
	}

	void Runs::Clear()
	{
		marks.clear();
		runs.clear();
		off.clear();
	}

	float Runs::Volume() const
	{
		float all = 0;
		for (const auto& r : runs) {
			all += r.volume;
		}
		return all;
	}

	void Runs::Update(const Scene& scene, const Fluid& f, float dt)
	{
		const float slides = 0.5f * 20.0f / (20.0f + f.viscosity);  // m/s down a wall, as a string stuck to one does
		for (auto& m : marks) {
			m.age += dt;
		}
		std::erase_if(marks, [&](const Mark& m) { return m.age > 2 * stay; });
		for (auto& r : runs) {
			if (r.volume <= 0) {
				continue;
			}
			const Vec3  down = DownOn(r.normal);
			const float steep = Length(down);
			if (r.normal.z >= Scene::kFlat || steep < 0.05f) {
				off.push_back({ r.at, {}, r.volume, false });  // it lies on something
				r.volume = 0;
				++landed;
				continue;
			}
			if (r.normal.z < -0.35f) {
				off.push_back({ r.at + r.normal * 0.006f, {}, r.volume, true });  // under something: it drips
				r.volume = 0;
				++fell;
				continue;
			}
			// The more of it the faster, as a big drop on a window overtakes the small ones.
			const float speed = slides * steep * std::clamp(std::cbrt(r.volume / 0.3e-6f), 0.35f, 1.6f);
			const Vec3  way = down * (1.0f / steep);
			const Vec3  next = r.at + way * (speed * dt);
			Scene::Hit  hit;
			// Something in its way a little off the face: the floor at the foot, a ledge, a shelf.
			if (scene.Through(r.at + r.normal * 0.004f, next + r.normal * 0.004f + way * 0.004f, hit, true)) {
				r.at = hit.at;
				r.normal = hit.normal;
				if (hit.normal.z >= Scene::kFlat) {
					off.push_back({ hit.at, {}, r.volume, false });
					r.volume = 0;
					++landed;
				}
				continue;
			}
			if (!scene.Beside(next + r.normal * 0.008f, 0.03f, hit)) {
				off.push_back({ next + r.normal * 0.006f, way * speed, r.volume, true });  // the face ends: off the edge
				r.volume = 0;
				++fell;
				continue;
			}
			if (Length(hit.at - r.at) < 0.2f * speed * dt) {
				r.still += dt;
				if (r.still > 1.5f) {
					off.push_back({ r.at + r.normal * 0.006f, {}, r.volume, true });  // caught in a corner: it drips
					r.volume = 0;
					++fell;
				}
				continue;
			}
			r.still = 0;
			// A place it has been, every centimetre and a half
			if (r.count == 0 || Length(r.tail[0] - r.at) > 0.015f) {
				if (r.count > 0) {
					if (marks.size() >= kMarks) {
						marks.erase(marks.begin(), marks.begin() + kMarks / 8);  // the oldest make room
					}
					marks.push_back({ r.tail[0], r.at, r.normal, 0.75f * Wide(r.volume), 0.0f });
				}
				for (int k = (std::min)(r.count, kTail - 1); k > 0; --k) {
					r.tail[k] = r.tail[k - 1];
					r.tailNormal[k] = r.tailNormal[k - 1];
				}
				r.tail[0] = r.at;
				r.tailNormal[0] = r.normal;
				r.count = (std::min)(r.count + 1, kTail);
			}
			r.at = hit.at;
			r.normal = hit.normal;
		}
		// Two that meet go on as one
		for (std::size_t i = 0; i < runs.size(); ++i) {
			for (std::size_t j = i + 1; j < runs.size() && runs[i].volume > 0; ++j) {
				if (runs[j].volume > 0 && Length(runs[i].at - runs[j].at) < 0.7f * (Wide(runs[i].volume) + Wide(runs[j].volume))) {
					auto& keep = runs[i].at.z <= runs[j].at.z ? runs[i] : runs[j];
					auto& go = &keep == &runs[i] ? runs[j] : runs[i];
					keep.volume += go.volume;
					go.volume = 0;
					++joined;
				}
			}
		}
		std::erase_if(runs, [](const Run& r) { return !(r.volume > 0); });
	}

	void Runs::Draw(std::vector<Ground::Spot>& spots, std::vector<std::uint16_t>& corners, std::size_t most, float lift) const
	{
		const auto spot = [&](const Vec3& at, const Vec3& n, float deep) {
			Ground::Spot s;
			s.at = at + n * lift;
			s.normal = n;
			s.deep = deep;
			spots.push_back(s);
			return static_cast<std::uint16_t>(spots.size() - 1);
		};
		const auto three = [&](std::uint16_t a, std::uint16_t b, std::uint16_t c, const Vec3& n) {
			// Facing out of the face it lies on
			const bool out = Dot(Cross(spots[b].at - spots[a].at, spots[c].at - spots[a].at), n) >= 0;
			corners.push_back(a);
			corners.push_back(out ? b : c);
			corners.push_back(out ? c : b);
		};
		// The streaks first: what is left of them, drier with time
		for (const auto& m : marks) {
			if (spots.size() + 4 > most * 6 / 10) {
				break;
			}
			Vec3        along = m.b - m.a;
			const float l = Length(along);
			if (l < 1e-5f) {
				continue;
			}
			Vec3 across = Cross(m.normal, along * (1.0f / l));
			across = across * (m.half / (std::max)(1e-6f, Length(across)));
			const float gone = m.age > stay ? 1.0f - (m.age - stay) / stay : 1.0f;
			const auto  put = [&](const Vec3& at) {
				Ground::Spot s;
				s.at = at + m.normal * (lift * 0.6f);
				s.normal = m.normal;
				s.deep = 0.0006f * (std::max)(0.0f, gone);
				s.dry = std::clamp(m.age / stay, 0.0f, 1.0f);
				spots.push_back(s);
				return static_cast<std::uint16_t>(spots.size() - 1);
			};
			const std::uint16_t q[4] = { put(m.a - across), put(m.a + across), put(m.b + across), put(m.b - across) };
			three(q[0], q[1], q[2], m.normal);
			three(q[0], q[2], q[3], m.normal);
		}
		for (const auto& r : runs) {
			if (spots.size() + 10 + 3 * static_cast<std::size_t>(r.count) > most) {
				break;
			}
			const float w = Wide(r.volume), deep = (std::min)(0.6f * w, r.volume / (3.14f * w * w));
			// The drop: round, on the face
			Vec3 side = Cross(r.normal, std::abs(r.normal.z) < 0.9f ? Vec3{ 0, 0, 1 } : Vec3{ 1, 0, 0 });
			side = side * (1.0f / (std::max)(1e-6f, Length(side)));
			const Vec3 up = Cross(side, r.normal);
			const auto middle = spot(r.at, r.normal, deep);
			std::uint16_t ring[7];
			for (int k = 0; k < 7; ++k) {
				const float a = 6.2832f * static_cast<float>(k) / 7.0f;
				ring[k] = spot(r.at + side * (w * std::cos(a)) + up * (w * 1.15f * std::sin(a)), r.normal, 0.0f);
			}
			for (int k = 0; k < 7; ++k) {
				three(middle, ring[k], ring[(k + 1) % 7], r.normal);
			}
			// The streak behind it: thinner and narrower the further back
			std::uint16_t before[3] = { 0, 0, 0 };
			Vec3          from = r.at;
			for (int k = 0; k < r.count; ++k) {
				const Vec3& n = r.tailNormal[k];
				Vec3        along = from - r.tail[k];
				const float l = Length(along);
				if (l < 1e-5f) {
					continue;
				}
				along = along * (1.0f / l);
				Vec3        across = Cross(n, along);
				across = across * (1.0f / (std::max)(1e-6f, Length(across)));
				const float fade = 1.0f - static_cast<float>(k + 1) / static_cast<float>(r.count + 1);
				const float half = w * (0.35f + 0.5f * fade);
				const std::uint16_t row[3] = { spot(r.tail[k] - across * half, n, 0.0f), spot(r.tail[k], n, deep * 0.5f * fade), spot(r.tail[k] + across * half, n, 0.0f) };
				if (k == 0) {
					before[0] = spot(r.at - across * (0.85f * w), r.normal, 0.0f);
					before[1] = middle;
					before[2] = spot(r.at + across * (0.85f * w), r.normal, 0.0f);
				}
				three(before[0], before[1], row[1], n);
				three(before[0], row[1], row[0], n);
				three(before[1], before[2], row[2], n);
				three(before[1], row[2], row[1], n);
				before[0] = row[0];
				before[1] = row[1];
				before[2] = row[2];
				from = r.tail[k];
			}
		}
	}
}
