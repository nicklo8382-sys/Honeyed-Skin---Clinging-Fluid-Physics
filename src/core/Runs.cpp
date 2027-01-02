#include "core/Runs.h"

#include <algorithm>
#include <cmath>

namespace hs
{
	namespace
	{
		float Wide(float volume) { return std::clamp(0.55f * std::cbrt(volume), 0.0025f, 0.03f); }  // m, half across
		Vec3  DownOn(const Vec3& n) { return Vec3{ 0, 0, -1 } + n * n.z; }                          // the way down, along a face
	}

	namespace
	{
		// A number from 0 to 1 that goes with a place, the same every time.
		float Stain(float volume) { return std::clamp(1.7f * std::cbrt(volume), 0.012f, 0.07f); }  // m, half across, of what has soaked into cloth
		float Chance(const Vec3& at, float salt)
		{
			const float v = std::sin(at.x * 127.1f + at.y * 311.7f + at.z * 74.7f + salt) * 43758.5453f;
			return v - std::floor(v);
		}
	}

	bool Runs::Add(const Scene& scene, const Vec3& at, float volume)
	{
		Scene::Hit hit;
		// A face to run down, or anything that can be picked up (on that it sits as a drop, on top as well).
		if (!(volume > 0) || !scene.Beside(at, 0.04f, hit) || (hit.normal.z >= Scene::kFlat && !hit.loose)) {
			return false;
		}
		// Into one that is right there already
		// How far it reaches for one that is there already differs from place to place: some drops gather
		// much, some stay small.
		const float reach = Wide(volume) * (0.5f + 2.2f * Chance(hit.at, 6.0f));
		for (auto& r : runs) {
			if (r.ghost > 0 || r.soft != hit.soft || (!r.soft && r.old > (r.loose ? 2 : 4) * stay)) {
				continue;  // what is left of one that has gone, or one that has had its time
			}
			// A stain takes what comes down anywhere on it: it grows and gets thicker, it is not a second stain.
			const float within = r.soft ? 0.8f * Stain(r.volume) * r.size : reach + Wide(r.volume) * r.size;
			if (Length(r.at - hit.at) < within) {
				r.hue = Hue::Mixed(r.hue, r.volume, adding, volume);
				r.volume += volume;
				r.rests = r.soft;
				r.age = 0;
				r.life = 0;
				++joined;
				return true;
			}
		}
		// Each has its own room: drops, and stains. A stain too many takes the place of the oldest one,
		// which was nearly gone: what has just come down always shows.
		std::size_t stains = 0, oldest = runs.size();
		for (std::size_t i = 0; i < runs.size(); ++i) {
			if (runs[i].soft && runs[i].ghost <= 0) {
				++stains;
				if (oldest == runs.size() || runs[i].age > runs[oldest].age) {
					oldest = i;
				}
			}
		}
		if (hit.soft && stains >= (std::max<std::size_t>)(1, mostStains)) {
			runs.erase(runs.begin() + static_cast<std::ptrdiff_t>(oldest));
		} else if (!hit.soft && runs.size() - stains >= kMost) {
			return false;
		}
		Run r;
		r.at = hit.at;
		r.normal = hit.normal;
		r.volume = volume;
		r.loose = hit.loose;
		r.soft = hit.soft;
		r.rests = hit.soft;  // into cloth: it does not run
		r.size = 0.7f + 0.7f * Chance(hit.at, 7.0f);
		r.hue = adding;
		std::copy(addingStain, addingStain + 3, r.stain);
		runs.push_back(r);
		return true;
	}

	float Runs::Sit(const Vec3& at, float volume)
	{
		const float most = 1.2e-6f;  // more than this does not stay on so small a top
		if (!(volume > 0)) {
			return 0;
		}
		std::size_t drops = 0;
		for (auto& r : runs) {
			drops += !r.soft;
			if (!r.soft && r.ghost <= 0 && r.rests && r.normal.z > 0.9f && Length(r.at - at) < 0.02f) {
				const float takes = std::clamp(most - r.volume, 0.0f, volume);
				r.volume += takes;
				r.age = takes > 0 ? 0.0f : r.age;
				return takes;
			}
		}
		if (drops >= kMost) {
			return 0;
		}
		Run r;
		r.at = at;
		r.normal = { 0, 0, 1 };
		r.volume = (std::min)(volume, most);
		r.rests = true;
		r.size = 0.8f + 0.5f * Chance(at, 7.0f);
		r.hue = adding;
		std::copy(addingStain, addingStain + 3, r.stain);
		runs.push_back(r);
		return r.volume;
	}

	void Runs::Release()
	{
		for (const auto& r : runs) {
			off.push_back({ r.at + r.normal * 0.01f, {}, r.volume, true, r.hue });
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
			all += r.ghost > 0 ? 0.0f : r.volume;
		}
		return all;
	}

	void Runs::Update(const Scene& scene, const Fluid& f, float dt)
	{
		// Down a wall a drop goes far slower than a string slides, and in stops and starts.
		const float slides = 0.35f * 0.5f * 20.0f / (20.0f + f.viscosity);
		const float thick = f.viscosity / (f.viscosity + 20.0f);
		const float drop = DropVolume(f), most = (std::max)(1.5e-6f, 40.0f * drop);  // what falls from an edge as one drop, and the most that runs down a face as one
		for (auto& m : marks) {
			m.age += dt;
		}
		std::erase_if(marks, [&](const Mark& m) { return m.age > 2 * stay; });
		// A streak on something that has been moved or taken does not stay in the air: some of them are
		// looked at each time.
		for (int k = 0; k < 80 && !marks.empty(); ++k) {
			auto& m = marks[markTurn++ % marks.size()];
			Scene::Hit hit;
			if (m.loose && !scene.Beyond((m.a + m.b) * 0.5f, 1.0f) && !scene.Beside((m.a + m.b) * 0.5f + m.normal * 0.004f, 0.012f, hit)) {
				m.age = 3 * stay;  // gone at the next turn
			}
		}
		for (auto& r : runs) {
			if (r.volume <= 0) {
				continue;
			}
			if (r.ghost > 0) {
				r.ghost -= dt;
				if (r.ghost <= 0) {
					r.volume = 0;
				}
				continue;
			}
			r.old += dt;
			if (oldest > 0 && r.old > oldest) {
				r.volume = 0;  // the safety net: a stain in cloth goes this way too
				continue;
			}
			if (scene.Beyond(r.at, 1.0f)) {
				continue;  // too far off to know whether its face is still there: it stays as it is
			}
			Scene::Hit hit;
			// None lasts for ever, whatever it does: one that goes round and round in the rim of a basket
			// comes to rest after a while, like any other.
			r.life += dt;
			if ((r.life > 4 * stay || r.old > (r.loose ? 2 : 4) * stay) && !r.rests && !r.soft) {
				r.rests = true;
				r.hang = 0;
			}
			if (r.soft) {
				// A stain in cloth: wide and thin, it follows the folds. Its outline is laid on the cloth
				// once for what is in it (the places are kept where a moving drop keeps its tail), it dries
				// a third as fast as a drop, and it goes with what it is on.
				if (r.ringFor != r.volume) {
					r.ringFor = r.volume;
					const float w = Stain(r.volume) * r.size;
					Vec3 side = Cross(r.normal, std::abs(r.normal.z) < 0.9f ? Vec3{ 0, 0, 1 } : Vec3{ 1, 0, 0 });
					side = side * (1.0f / (std::max)(1e-6f, Length(side)));
					const Vec3 up = Cross(side, r.normal);
					for (int k = 0; k < kTail; ++k) {
						const float a = 6.2832f * static_cast<float>(k) / static_cast<float>(kTail);
						const Vec3  out = r.at + side * (w * std::cos(a) * (0.8f + 0.4f * Chance(r.at, 10.0f + static_cast<float>(k)))) + up * (w * std::sin(a) * (0.8f + 0.4f * Chance(r.at, 20.0f + static_cast<float>(k))));
						const bool  on = scene.Beside(out + r.normal * 0.01f, 0.04f, hit);
						r.tail[k] = on ? hit.at : out;
						r.tailNormal[k] = on ? hit.normal : r.normal;
						// And half way out, a little turned: laid on the cloth as well, so that the stain goes
						// over a fold between its middle and its outline, and not through it.
						const float a2 = a + 6.2832f * 0.5f / static_cast<float>(kTail);
						const Vec3  half = r.at + side * (0.5f * w * std::cos(a2)) + up * (0.5f * w * std::sin(a2));
						const bool  on2 = scene.Beside(half + r.normal * 0.01f, 0.04f, hit);
						r.inner[k] = on2 ? hit.at : half;
						r.innerNormal[k] = on2 ? hit.normal : r.normal;
					}
					r.count = kTail;
				}
				r.age += dt / 3;
				if (r.age > 2 * stay || (static_cast<int>(r.life * 4) != static_cast<int>((r.life - dt) * 4) && !scene.Beside(r.at + r.normal * 0.006f, 0.02f, hit))) {
					r.volume = 0;
				}
				continue;
			}
			if (r.rests) {
				// A bead: it stays, dries, and is gone. If what it sat on is taken away it falls.
				r.age += dt;
				if (r.age > 2 * stay) {
					r.volume = 0;
				} else if (r.loose && !scene.Beside(r.at + r.normal * 0.006f, 0.02f, hit)) {
					off.push_back({ r.at + r.normal * 0.006f, {}, r.volume, true, r.hue });
					r.volume = 0;
					++fell;
				}
				continue;
			}
			if (r.hang > 0) {
				// At the lower edge of a ledge, a shelf, the side of a table: it gathers there a moment, and
				// falls. Sooner when more has run into it.
				// How soon goes by how much hangs there against what this liquid lets hang: a full drop goes
				// at once, less waits, and too little for a drop stays at the edge as a bead and dries.
				r.hang -= dt * (r.volume >= drop ? 4.0f : r.volume >= 0.4f * drop ? 1.0f : 0.3f);
				if (r.hang <= 0 && r.volume < 0.4f * drop) {
					r.hang = 0;
					r.rests = true;
				} else if (r.hang <= 0) {
					off.push_back({ r.at + r.normal * 0.006f + Vec3{ 0, 0, -0.004f }, {}, r.volume, true, r.hue });
					r.volume = 0;
					++fell;
				}
				continue;
			}
			const Vec3  down = DownOn(r.normal);
			const float steep = Length(down);
			if (!r.loose && (r.normal.z >= Scene::kFlat || steep < 0.05f)) {
				off.push_back({ r.at, {}, r.volume, false, r.hue });  // it lies on something a puddle can lie on
				r.volume = 0;
				++landed;
				continue;
			}
			if (r.normal.z < -0.35f) {
				off.push_back({ r.at + r.normal * 0.006f, {}, r.volume, true, r.hue });  // under something: it drips
				r.volume = 0;
				++fell;
				continue;
			}
			// More than a drop can be: the rest of it runs off and falls.
			if (r.volume > most) {
				const Vec3 side = Cross(r.normal, Vec3{ 0.3f, 0.9f, 0.3f });
				off.push_back({ r.at + r.normal * 0.01f + side * (0.02f / (std::max)(1e-4f, Length(side))), {}, r.volume - 0.66f * most, true, r.hue });
				r.volume = 0.66f * most;
				++fell;
			}
			if (steep < 0.05f) {
				// On the level top of a loaf or a book, or in the bottom of a bucket: it sits there, dries, and
				// is gone. Is that still under it
				r.age += dt;
				if (r.age > 2 * stay) {
					r.volume = 0;
				} else if (!scene.Beside(r.at + r.normal * 0.006f, 0.02f, hit)) {
					off.push_back({ r.at + r.normal * 0.006f, {}, r.volume, true, r.hue });
					r.volume = 0;
					++fell;
				} else {
					r.at = hit.at;
				}
				continue;
			}
			if (r.wait > 0) {
				r.wait -= dt;
				continue;
			}
			// The more of it the faster, as a big drop on a window overtakes the small ones.
			float speed = slides * steep * std::clamp(std::cbrt(r.volume / 0.3e-6f), 0.35f, 1.6f);
			// On a streak that is still wet it goes faster and leaves nothing more, as rain on a window
			// follows the tracks of the drops before it. The streak is wet again.
			bool track = false;
			for (auto& m : marks) {
				if (m.age < stay && std::abs(m.a.z - r.at.z) < 0.012f && Dot(m.a - r.at, m.a - r.at) < 0.012f * 0.012f) {
					track = true;
					m.age = 0;
				}
			}
			speed *= track ? 1.8f : 1.0f;
			const Vec3  way = down * (1.0f / steep);
			const Vec3  next = r.at + way * (speed * dt);
			// Something in its way a little off the face: the floor at the foot, a ledge, a table under a mug.
			if (scene.Through(r.at + r.normal * 0.004f, next + r.normal * 0.004f + way * 0.004f, hit, true)) {
				r.at = hit.at;
				r.normal = hit.normal;
				r.loose = hit.loose;
				if (hit.normal.z >= Scene::kFlat && !hit.loose) {
					off.push_back({ hit.at, {}, r.volume, false, r.hue });
					r.volume = 0;
					++landed;
				} else if ((r.still += dt) > 1.0f) {
					r.rests = true;  // against the same thing over and over: it stays there and dries
				}
				continue;
			}
			if (!scene.Beside(next + r.normal * 0.008f, 0.03f, hit)) {
				r.hang = 0.25f + (0.4f + 1.5f * thick) * Chance(r.at, 5.0f);  // the face ends: it hangs at the edge, then falls
				continue;
			}
			if (Length(hit.at - r.at) < 0.2f * speed * dt) {
				r.still += dt;
				if (r.still > 1.0f) {
					r.rests = true;  // caught in a corner or a rim: it stays there and dries (it was thrown off as a drop, came
					                 // down in the same place, and went round like that for ever)
				}
				continue;
			}
			r.still = 0;
			r.age = 0;
			r.hop += Length(hit.at - r.at);
			// A place it has been, every centimetre and a half. It leaves a little of itself there.
			if (r.count == 0 || Length(r.tail[0] - r.at) > 0.015f) {
				if (r.count > 0 && !track) {
					if (marks.size() >= kMarks + kMarks / 4) {
						marks.erase(marks.begin(), marks.begin() + kMarks / 8);
					} else if (marks.size() >= kMarks) {
						for (std::size_t k = 0; k < kMarks / 8; ++k) {
							marks[k].age = (std::max)(marks[k].age, 2 * stay - 1.5f);  // the oldest make room: faded out over a second and a half, not gone at once
						}
					}
					const float w = Wide(r.volume);
					Mark        m;
					m.a = r.tail[0];
					m.b = r.at;
					m.normal = r.normal;
					m.half0 = r.lastHalf;
					m.half = Chance(r.at, 2.0f) < 0.1f ? 0.0f : w * r.size * (0.35f + 0.45f * Chance(r.at, 1.0f));  // now and then it stops, and starts again
					m.loose = r.loose;
					r.lastHalf = m.half;
					m.hue = r.hue;
					marks.push_back(m);
					r.volume -= (std::min)(0.5f * r.volume, Length(r.at - r.tail[0]) * 1.5f * w * 0.00004f);
				}
				for (int k = (std::min)(r.count, kTail - 1); k > 0; --k) {
					r.tail[k] = r.tail[k - 1];
					r.tailNormal[k] = r.tailNormal[k - 1];
				}
				r.tail[0] = r.at;
				r.tailNormal[0] = r.normal;
				r.count = (std::min)(r.count + 1, 7);  // what is further back is the streak
			}
			r.at = hit.at;
			r.normal = hit.normal;
			r.loose = hit.loose;
			if (r.volume < 0.03e-6f) {
				r.rests = true;  // too little left to go on
			} else if (!track && r.hop > 0.02f + 0.05f * Chance(r.at, 3.0f)) {
				r.hop = 0;
				r.wait = 0.1f + (0.3f + 1.2f * thick) * Chance(r.at, 4.0f);
			}
		}
		// Two that meet go on as one
		for (std::size_t i = 0; i < runs.size(); ++i) {
			for (std::size_t j = i + 1; j < runs.size() && runs[i].volume > 0; ++j) {
				if (runs[j].volume > 0 && runs[i].soft == runs[j].soft && runs[i].ghost <= 0 && runs[j].ghost <= 0 && (runs[i].soft || (runs[i].old <= 4 * stay && runs[j].old <= 4 * stay)) && Length(runs[i].at - runs[j].at) < 0.7f * (Wide(runs[i].volume) * runs[i].size + Wide(runs[j].volume) * runs[j].size)) {
					auto& keep = runs[i].at.z <= runs[j].at.z ? runs[i] : runs[j];
					auto& go = &keep == &runs[i] ? runs[j] : runs[i];
					keep.hue = Hue::Mixed(keep.hue, keep.volume, go.hue, go.volume);
					keep.volume += go.volume;
					keep.rests = keep.soft;
					keep.age = keep.soft ? keep.age * 0.5f : 0.0f;
					keep.life = (std::min)(keep.life, go.life);
					keep.old = (std::max)(keep.old, go.old);
					go.volume = 0;
					++joined;
				}
			}
		}
		// One that has gone on (into the puddle at the foot, off an edge) leaves the streak it drew behind it
		// for a moment: that fades out. Gone at once with the drop, it looked cut off.
		for (auto& r : runs) {
			if (!(r.volume > 0) && r.ghost == 0 && !r.soft && r.count > 0 && r.shown > 0) {
				r.ghost = 1.2f;
				r.volume = 1e-13f;
			} else if (r.volume > 0 && r.ghost <= 0) {
				r.shown = r.volume;
			}
		}
		std::erase_if(runs, [](const Run& r) { return !(r.volume > 0); });
	}

	void Runs::Draw(std::vector<Ground::Spot>& spots, std::vector<std::uint16_t>& corners, std::size_t most, float lift) const
	{
		Hue        now;  // the colour of the one being drawn
		const auto spot = [&](const Vec3& at, const Vec3& n, float deep) {
			Ground::Spot s;
			s.hue = now;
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
		// The streaks first: what is left of them, drier with time, broken up into beads. The newest first,
		// so that it is the oldest that go undrawn when there is no room.
		for (auto it = marks.rbegin(); it != marks.rend(); ++it) {
			const Mark& m = *it;
			if (spots.size() + 6 > (std::min<std::size_t>)(most * 6 / 10, 5400)) {
				break;
			}
			if (m.half0 <= 0 && m.half <= 0) {
				continue;
			}
			Vec3        along = m.b - m.a;
			const float l = Length(along);
			if (l < 1e-5f) {
				continue;
			}
			along = along * (1.0f / l);
			Vec3 across = Cross(m.normal, along);
			across = across * (1.0f / (std::max)(1e-6f, Length(across)));
			// Thinner from the first moment, evenly, to nothing: no sudden end. Never thick: a film one can
			// see through, thinning to nothing at its sides over its whole width, so that it has no outline.
			const float left = (std::max)(0.0f, 1.0f - m.age / (2 * stay));
			const float gone = left * (0.35f + 0.65f * left);
			const auto  put = [&](const Vec3& at, float deep) {
				Ground::Spot s;
				s.at = at + m.normal * (lift * 0.6f);
				s.normal = m.normal;
				s.deep = deep * gone;
				s.dry = std::clamp(m.age / stay, 0.0f, 1.0f);
				s.hue = m.hue;
				spots.push_back(s);
				return static_cast<std::uint16_t>(spots.size() - 1);
			};
			const float         thin = 0.00042f;
			const std::uint16_t q[6] = { put(m.a - across * (1.6f * m.half0), 0.0f), put(m.a, m.half0 > 0 ? thin : 0.0f), put(m.a + across * (1.6f * m.half0), 0.0f),
				                         put(m.b - across * (1.6f * m.half), 0.0f), put(m.b, m.half > 0 ? thin : 0.0f), put(m.b + across * (1.6f * m.half), 0.0f) };
			three(q[0], q[1], q[4], m.normal);
			three(q[0], q[4], q[3], m.normal);
			three(q[1], q[2], q[5], m.normal);
			three(q[1], q[5], q[4], m.normal);
		}
		for (const auto& r : runs) {
			if (spots.size() + 18 + 3 * static_cast<std::size_t>(r.count) > most) {
				break;
			}
			const std::size_t first = spots.size();
			now = r.hue;
			if (r.soft) {
				std::copy(r.stain, r.stain + 3, now.dry);  // in cloth it is the stain's colour (see BuildSpot)
			}
			if (r.soft) {
				// A stain: thin in the middle, to nothing at its outline on the cloth
				if (r.count == kTail) {
					const float left = (std::max)(0.0f, 1.0f - r.age / (2 * stay));
					const float w = Stain(r.volume) * r.size;  // the more has soaked in there, the more of it shows
						const auto  middle = spot(r.at, r.normal, std::clamp(0.5f * r.volume / (3.14f * w * w), 0.0003f, 0.0011f) * left);
					const float   full = spots[middle].deep;
					std::uint16_t ring[kTail], within[kTail];
					const bool    fine = w >= 0.02f;  // a small one is its middle and its outline: half the corners, and there are many of them
					for (int k = 0; k < kTail; ++k) {
						within[k] = fine ? spot(r.inner[k], r.innerNormal[k], 0.7f * full) : middle;
						ring[k] = spot(r.tail[k], r.tailNormal[k], 0.0f);
					}
					for (int k = 0; k < kTail; ++k) {
						const int next = (k + 1) % kTail;
						if (!fine) {
							three(middle, ring[k], ring[next], r.normal);
							continue;
						}
						three(middle, within[k], within[next], r.normal);
						three(within[k], ring[next], within[next], r.innerNormal[k]);  // (the inner places are half a step on from the outer)
						three(within[k], ring[k], ring[next], r.innerNormal[k]);
					}
					// A little further off the cloth than a drop is off a wall: cloth is all small folds
					for (std::size_t k = first; k < spots.size(); ++k) {
						spots[k].at = spots[k].at + spots[k].normal * 0.003f;
					}
					for (std::size_t k = first; k < spots.size(); ++k) {
						spots[k].dry = 2.0f + std::clamp(r.age / (0.5f * stay), 0.0f, 1.0f);  // a stain: soaked and dark at first, its own dull colour once it has dried (see BuildSpot)
					}
				}
				continue;
			}
			const float holds = r.ghost > 0 ? r.shown : r.volume, going = r.ghost > 0 ? r.ghost / 1.2f : 1.0f;
			const float w = Wide(holds) * r.size, deep = (std::min)(0.6f * w, holds / (3.14f * w * w)) * going * going;
			// The drop: round, on the face
			Vec3 side = Cross(r.normal, std::abs(r.normal.z) < 0.9f ? Vec3{ 0, 0, 1 } : Vec3{ 1, 0, 0 });
			side = side * (1.0f / (std::max)(1e-6f, Length(side)));
			const Vec3 up = Cross(side, r.normal);
			const auto middle = spot(r.at, r.normal, r.ghost > 0 ? 0.0f : deep);
			std::uint16_t ring[7];
			for (int k = 0; k < 7; ++k) {
				const float a = 6.2832f * static_cast<float>(k) / 7.0f;
				ring[k] = spot(r.at + side * (w * std::cos(a)) + up * (w * 1.15f * std::sin(a)), r.normal, 0.0f);
			}
			for (int k = 0; k < 7; ++k) {
				three(middle, ring[k], ring[(k + 1) % 7], r.normal);
			}
			// The streak behind it: thinner and narrower the further back, to nothing at a set length behind
			// the drop. By how far back it is, not by which of its places it is: counted by place, the whole
			// streak changed width and lost its end piece every centimetre and a half, and looked as if it
			// crept along in jerks.
			const float   length = 0.075f;
			std::uint16_t before[3] = { 0, 0, 0 };
			Vec3          from = r.at;
			float         back = 0;
			bool          start = true;
			for (int k = 0; k < r.count && back < length; ++k) {
				const Vec3& n = r.tailNormal[k];
				Vec3        along = from - r.tail[k];
				const float l = Length(along);
				if (l < 1e-5f) {
					continue;
				}
				along = along * (1.0f / l);
				Vec3        across = Cross(n, along);
				across = across * (1.0f / (std::max)(1e-6f, Length(across)));
				const float step = (std::min)(l, length - back);
				back += step;
				const Vec3  here = from - along * step;  // the last piece ends where the length does
				const float fade = 1.0f - back / length;
				const float half = w * (0.35f + 0.5f * fade);
				const std::uint16_t row[3] = { spot(here - across * half, n, 0.0f), spot(here, n, deep * 0.5f * fade), spot(here + across * half, n, 0.0f) };
				if (start) {
					before[0] = spot(r.at - across * (0.85f * w), r.normal, 0.0f);
					before[1] = middle;
					before[2] = spot(r.at + across * (0.85f * w), r.normal, 0.0f);
					start = false;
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
			if (r.age > 0) {
				// One that has come to rest dries where it is, and fades
				const float left = (std::max)(0.0f, 1.0f - r.age / (2 * stay));
				const float gone = left * (0.35f + 0.65f * left);
				for (std::size_t k = first; k < spots.size(); ++k) {
					spots[k].dry = std::clamp(r.age / stay, 0.0f, 1.0f);
					spots[k].deep *= gone;
				}
			}
		}
	}
}
