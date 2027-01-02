#include "core/Contact.h"

#include "core/BodyShape.h"
#include "core/Jobs.h"

#include <algorithm>
#include <cmath>
#include <utility>
#include <xmmintrin.h>

namespace hs
{
	namespace
	{
		constexpr float kSit = 0.2f;      // a point rests this much of its radius above the skin
		constexpr float kSitBead = 0.05f;  // a drop is a dome: its middle is at the skin
		constexpr float kFastest = 1.0f;  // m/s over skin
		constexpr float kJump = 6.0f;     // m/s: skin faster than this has jumped, not moved
		constexpr float kLump = 4e-6f;    // m3: more than this does not hang from a single point
		constexpr float kWetEase = 1.7f;  // how much quicker it runs over wet skin
		constexpr int   kPatience = 12;   // steps before liquid that let go may stick again
		constexpr float kThrown = 0.6f;   // of what holds it: a swing of the limb stronger than this throws liquid off, a weaker one does nothing

		// How easily quick movement throws liquid off each part. Torso and head: never.
		float Fling(Region r)
		{
			switch (r) {
			case Region::kFinger:
				return 1.0f;
			case Region::kShaft:
				return 0.8f;
			case Region::kHand:
			case Region::kFoot:
				return 0.5f;
			case Region::kArm:
				return 0.2f;
			case Region::kLeg:
				return 0.1f;
			default:
				return 0.0f;
			}
		}

		// Cheap, repeatable randomness.
		float Noise(std::uint32_t& s)
		{
			s ^= s << 13;
			s ^= s >> 17;
			s ^= s << 5;
			return static_cast<float>(s & 0xFFFFFF) / 8388608.0f - 1.0f;
		}
	}

	Figure::Figure() = default;
	Figure::~Figure() = default;

	namespace
	{
		struct Box
		{
			Vec3 lo, hi;

			bool Meets(const Vec3& c, float r) const
			{
				const float x = (std::max)({ lo.x - c.x, 0.0f, c.x - hi.x });
				const float y = (std::max)({ lo.y - c.y, 0.0f, c.y - hi.y });
				const float z = (std::max)({ lo.z - c.z, 0.0f, c.z - hi.z });
				return x * x + y * y + z * z < r * r;
			}
		};

		// A box around every few points of a strand, and one around all of it. A single box round a
		// long strand would take in half the body.
		Box Boxes(const Thread& t, std::vector<Box>& out)
		{
			constexpr std::size_t run = 4;
			out.clear();
			Box all{ t.pos[0], t.pos[0] };
			for (std::size_t i = 0; i == 0 || i + 1 < t.pos.size(); i += run) {
				Box b{ t.pos[i], t.pos[i] };
				for (std::size_t k = i; k <= i + run && k < t.pos.size(); ++k) {
					const Vec3& p = t.pos[k];
					b.lo = { (std::min)(b.lo.x, p.x), (std::min)(b.lo.y, p.y), (std::min)(b.lo.z, p.z) };
					b.hi = { (std::max)(b.hi.x, p.x), (std::max)(b.hi.y, p.y), (std::max)(b.hi.z, p.z) };
				}
				all.lo = { (std::min)(b.lo.x, all.lo.x), (std::min)(b.lo.y, all.lo.y), (std::min)(b.lo.z, all.lo.z) };
				all.hi = { (std::max)(b.hi.x, all.hi.x), (std::max)(b.hi.y, all.hi.y), (std::max)(b.hi.z, all.hi.z) };
				out.push_back(b);
			}
			return all;
		}

		template <class T>
		void Empty(T& a_list)
		{
			a_list.patch.clear();
			for (auto* v : { &a_list.x, &a_list.y, &a_list.z, &a_list.r, &a_list.far_ }) {
				v->clear();
			}
		}

		struct Matrix  // a turn, a size and a move, by columns
		{
			__m128 x, y, z, at;
		};

		Matrix From(const BonePose& bone, const BonePose& link)
		{
			const auto turned = [&](const Vec3& v) {
				const Vec3 r = bone.turn * (link.turn * (v * link.scale)) * bone.scale;
				return _mm_setr_ps(r.x, r.y, r.z, 0);
			};
			const Vec3 at = bone.Out(link.at);
			return { turned({ 1, 0, 0 }), turned({ 0, 1, 0 }), turned({ 0, 0, 1 }), _mm_setr_ps(at.x, at.y, at.z, 0) };
		}

		__m128 Turn(const Matrix& m, const Vec3& v)
		{
			return _mm_add_ps(_mm_add_ps(_mm_mul_ps(m.x, _mm_set1_ps(v.x)), _mm_mul_ps(m.y, _mm_set1_ps(v.y))), _mm_mul_ps(m.z, _mm_set1_ps(v.z)));
		}

		Vec3 Get(__m128 v)
		{
			alignas(16) float f[4];
			_mm_store_ps(f, v);
			return { f[0], f[1], f[2] };
		}

		Matrix Mix(const Body::Point& p, const std::vector<Matrix>& links)
		{
			Matrix m{ _mm_setzero_ps(), _mm_setzero_ps(), _mm_setzero_ps(), _mm_setzero_ps() };
			for (std::size_t k = 0; k < 4; ++k) {
				if (p.weight[k] <= 0) {
					continue;
				}
				const auto&  l = links[p.link[k]];
				const __m128 w = _mm_set1_ps(p.weight[k]);
				m.x = _mm_add_ps(m.x, _mm_mul_ps(l.x, w));
				m.y = _mm_add_ps(m.y, _mm_mul_ps(l.y, w));
				m.z = _mm_add_ps(m.z, _mm_mul_ps(l.z, w));
				m.at = _mm_add_ps(m.at, _mm_mul_ps(l.at, w));
			}
			return m;
		}
	}

	namespace
	{
		std::vector<Matrix> oldLinks, nowLinks, poseLinks;  // of the body in use
	}

	void Bodies::Clear()
	{
		figure_ = nullptr;
		body = nullptr;
		live.clear();
		quickest = 0;
		start = 0;
		bentPoints = 0;
	}

	void Bodies::Begin(const Figure& figure, const std::vector<Thread>& liquid, const Vec3* spot, float dt)
	{
		if (!figure.body || figure.body->tris.empty() || figure.now.size() != figure.body->bones.size() || figure.before.size() != figure.now.size() || figure.rest.size() != figure.body->points.size()) {
			return Clear();
		}
		if (body != figure.body || was.x.size() != figure.rest.size()) {
			body = figure.body;
			for (auto* s : { &was, &is, &out }) {
				s->Size(figure.rest.size());
			}
			bent.assign(body->groups.size(), 0);
			around.assign(body->groups.size(), {});
			patches.assign(body->patches.size(), {});
			frame = 1;
		}
		++frame;
		figure_ = &figure;
		start = 0;
		steps = 1;
		std::swap(was, is);

		// By reference: a helper thread would otherwise see its own, empty lists.
		auto &old = oldLinks, &now = nowLinks;
		old.clear();
		now.clear();
		for (const auto& l : body->links) {
			old.push_back(From(figure.before[l.bone], l.toBone));
			now.push_back(From(figure.now[l.bone], l.toBone));
		}

		// Around each group, wherever its bones take it.
		quickest = 0;
		for (std::size_t g = 0; g < around.size(); ++g) {
			const auto& balls = body->groups[g].balls;
			Ball        all;
			bool        first = true;
			for (const auto& b : balls) {
				const Vec3  p = Get(_mm_add_ps(Turn(old[b.link], b.c), old[b.link].at)), q = Get(_mm_add_ps(Turn(now[b.link], b.c), now[b.link].at));
				const float size = Length(Get(now[b.link].x)), move = Length(q - p);
				quickest = (std::max)(quickest, move);
				const Ball  here{ (p + q) * 0.5f, 0.5f * move + b.r * size };
				const Vec3  off = here.c - all.c;
				const float l = Length(off);
				if (first) {
					all = here;
					first = false;
				} else if (l + here.r > all.r) {
					if (l + all.r <= here.r) {
						all = here;
					} else {
						const float r = 0.5f * (l + here.r + all.r);
						all.c += off * ((r - all.r) / (std::max)(1e-9f, l));
						all.r = r;
					}
				}
			}
			all.r += 0.005f;
			around[g] = all;
		}

		live.clear();
		static thread_local std::vector<std::uint8_t> want;
		want.assign(around.size(), 0);
		static thread_local std::vector<Box> boxes;
		const auto mark = [&](const Box& all, float room) {
			for (std::size_t g = 0; g < around.size(); ++g) {
				const auto& b = around[g];
				if (want[g] || !all.Meets(b.c, b.r + room)) {
					continue;
				}
				for (const auto& box : boxes) {
					if (box.Meets(b.c, b.r + room)) {
						want[g] = 1;
						break;
					}
				}
			}
		};
		for (const auto& t : liquid) {
			float fast = 0;
			for (std::size_t i = 0; i < t.pos.size(); ++i) {
				fast = (std::max)(fast, Dot(t.vel[i], t.vel[i]));
				if (const int s = t.touch[i].shape; s >= 0 && s < static_cast<int>(body->tris.size())) {
					want[body->tris[static_cast<std::size_t>(s)].group] = 1;
				}
			}
			const Box all = Boxes(t, boxes);
			mark(all, 0.025f + (std::min)(0.02f, t.BallRadius()) + std::sqrt(fast) * dt);
		}
		if (spot) {
			boxes.assign(1, { *spot, *spot });
			mark(boxes[0], 0.2f);
		}
		for (std::size_t g = 0; g < want.size(); ++g) {
			if (want[g]) {
				live.push_back(static_cast<std::uint32_t>(g));
			}
		}

		const auto bend = [&](std::uint32_t i, bool past) {
			const auto& p = body->points[i];
			const auto  put = [&](Spots& s, const Vec3& v) { s.x[i] = v.x, s.y[i] = v.y, s.z[i] = v.z; };
			const auto  m = Mix(p, now);
			put(is, Get(_mm_add_ps(Turn(m, figure.rest[i]), m.at)));
			put(out, Get(Turn(m, p.normal)));
			if (past) {
				const auto o = Mix(p, old);
				put(was, Get(_mm_add_ps(Turn(o, figure.rest[i]), o.at)));
			}
		};
		Jobs::Run(static_cast<int>(live.size()), [&](int a_i) {
			const auto  g = live[static_cast<std::size_t>(a_i)];
			const auto& group = body->groups[g];
			const bool  past = bent[g] != frame - 1;  // otherwise the last frame's are still there
			for (auto i = group.first; i < group.last; ++i) {
				bend(i, past);
			}
			for (auto k = group.firstPatch; k < group.lastPatch; ++k) {
				Vec3 lo{ 1e9f, 1e9f, 1e9f }, hi = lo * -1.0f;
				for (auto i = body->patches[k].first; i < body->patches[k].last; ++i) {
					for (const auto* s : { &was, &is }) {
						lo = { (std::min)(lo.x, s->x[i]), (std::min)(lo.y, s->y[i]), (std::min)(lo.z, s->z[i]) };
						hi = { (std::max)(hi.x, s->x[i]), (std::max)(hi.y, s->y[i]), (std::max)(hi.z, s->z[i]) };
					}
				}
				patches[k] = { (lo + hi) * 0.5f, 0.5f * Length(hi - lo) };
			}
		});
		bentPoints = 0;
		for (const auto g : live) {
			bent[g] = frame;
			bentPoints += static_cast<int>(body->groups[g].last - body->groups[g].first);
		}
		for (const auto g : live) {
			for (const auto& [i, owner] : body->groups[g].beyond) {
				if (bent[owner] != frame) {
					bend(i, true);
				}
			}
		}
	}

	Vec3 Bodies::Pull(int tri, const Vec3& g) const
	{
		if (!figure_ || figure_->lean.empty() || tri < 0 || static_cast<std::size_t>(tri) >= figure_->leanOf.size()) {
			return g;
		}
		const int part = figure_->leanOf[static_cast<std::size_t>(tri)];
		if (part < 0 || static_cast<std::size_t>(part) * 9 + 9 > figure_->lean.size()) {
			return g;
		}
		const float* m = figure_->lean.data() + static_cast<std::size_t>(part) * 9;
		return { m[0] * g.x + m[1] * g.y + m[2] * g.z, m[3] * g.x + m[4] * g.y + m[5] * g.z, m[6] * g.x + m[7] * g.y + m[8] * g.z };
	}

	Vec3 Bodies::PullOn(const Thread& t, const Vec3& g) const
	{
		if (!figure_ || figure_->lean.empty()) {
			return g;
		}
		for (const auto& k : t.touch) {
			if (k.shape >= 0) {
				return Pull(k.shape, g);
			}
		}
		for (const int e : { 0, 1 }) {
			if (t.Rooted(e)) {
				return Pull(t.root[e].tri, g);
			}
		}
		return g;
	}

	Vec3 Bodies::Moved(int tri) const
	{
		const auto i = body->tris[static_cast<std::size_t>(tri)].p[0];
		const auto a = Mix(body->points[i], oldLinks), b = Mix(body->points[i], nowLinks);
		return Get(_mm_sub_ps(_mm_add_ps(Turn(b, figure_->rest[i]), b.at), _mm_add_ps(Turn(a, figure_->rest[i]), a.at))) * (1 - start);
	}

	std::size_t Bodies::Triangles() const { return body ? body->tris.size() : 0; }

	bool Bodies::Stick(const Vec3& p, Anchor& a, float within) const
	{
		float     d;
		Vec3      n;
		const int tri = Nearest(p, 1, Found(), d, n, nullptr, within);
		if (tri < 0) {
			return false;
		}
		On(tri, p, a);
		return true;
	}

	bool Bodies::Facing(const Vec3& p, const Vec3& way, float within, Anchor& found, int from) const
	{
		if (!body || !figure_) {
			return false;
		}
		const auto spot = [&](std::uint32_t i) {
			const auto m = Mix(body->points[i], nowLinks);
			return Get(_mm_add_ps(Turn(m, figure_->rest[i]), m.at));
		};
		const float   wide = within + 0.006f;  // its triangles reach further than its points
		float         best = wide;
		std::uint32_t at = 0xFFFFFFFF;
		for (std::size_t g = 0; g < around.size(); ++g) {
			if (Length(around[g].c - p) > around[g].r + within) {
				continue;
			}
			const auto& group = body->groups[g];
			const bool  now = bent[g] == frame;
			for (auto i = group.first; i < group.last; ++i) {
				const float d = Length((now ? Vec3{ is.x[i], is.y[i], is.z[i] } : spot(i)) - p);
				if (d < best) {
					const Vec3 n = now ? Out(i) : Get(Turn(Mix(body->points[i], nowLinks), body->points[i].normal));
					if (Dot(n, way) < -0.3f * Length(n)) {
						best = d;
						at = i;
					}
				}
			}
		}
		if (at == 0xFFFFFFFF) {
			return false;
		}
		best = within;
		found.tri = -1;
		for (auto k = body->aroundAt[at]; k < body->aroundAt[at + 1]; ++k) {
			const auto  t = body->around[k];
			const auto& c = body->tris[t].p;
			float       w[3];
			const Vec3  d = ClosestOn(p, spot(c[0]), spot(c[1]), spot(c[2]), w) - p;
			// In front of it, not behind: the two sides of an ear do not count.
			if (const float l = Length(d); l < best && Dot(d, way) > -0.002f && !Gone(static_cast<int>(t))) {
				best = l;
				found.tri = static_cast<int>(t);
				std::copy(w, w + 3, found.w);
			}
		}
		// The other side of the same thin sheet is not skin that faces it: a cloak has an inside and an
		// outside that lie on each other. Told by where the two are as modelled, in the same mesh.
		if (found.tri >= 0 && from >= 0 && static_cast<std::size_t>(from) < body->tris.size()) {
			const auto& a = body->tris[static_cast<std::size_t>(from)].p;
			const auto& b = body->tris[static_cast<std::size_t>(found.tri)].p;
			if (body->points[a[0]].mesh == body->points[b[0]].mesh) {
				const Vec3 there = body->rest[b[0]] * found.w[0] + body->rest[b[1]] * found.w[1] + body->rest[b[2]] * found.w[2];
				float      w[3];
				if (Length(ClosestOn(there, body->rest[a[0]], body->rest[a[1]], body->rest[a[2]], w) - there) < 0.001f) {
					found.tri = -1;
				}
			}
		}
		return found.tri >= 0;
	}

	void Bodies::On(int tri, const Vec3& p, Anchor& a) const
	{
		a.tri = tri;
		const auto& t = body->tris[static_cast<std::size_t>(tri)];
		ClosestOn(p, Spot(t.p[0], 1), Spot(t.p[1], 1), Spot(t.p[2], 1), a.w);
	}

	void Bodies::Where(const Anchor& a, Vec3& at, Vec3& out_) const
	{
		at = out_ = {};
		if (!body || !figure_ || static_cast<std::size_t>(a.tri) >= body->tris.size()) {
			return;
		}
		const auto& t = body->tris[static_cast<std::size_t>(a.tri)];
		const bool  known = bent[t.group] == frame;
		for (int k = 0; k < 3; ++k) {
			const auto i = t.p[k];
			if (known) {
				at += Vec3{ is.x[i], is.y[i], is.z[i] } * a.w[k];
				out_ += Out(i) * a.w[k];
			} else if (a.w[k] > 0) {
				const auto m = Mix(body->points[i], nowLinks);
				at += Get(_mm_add_ps(Turn(m, figure_->rest[i]), m.at)) * a.w[k];
				out_ += Get(Turn(m, body->points[i].normal)) * a.w[k];
			}
		}
		out_ = out_ * (1 / (std::max)(1e-9f, Length(out_)));
	}

	bool Bodies::Known(int tri) const
	{
		return body && tri >= 0 && tri < static_cast<int>(body->tris.size()) && bent[body->tris[static_cast<std::size_t>(tri)].group] == frame;
	}

	Pose Bodies::Frame(int tri, float f) const
	{
		const auto& t = body->tris[static_cast<std::size_t>(tri)];
		return Make(Spot(t.p[0], f), Spot(t.p[1], f), Spot(t.p[2], f));
	}

	void Bodies::Repose(const Figure& figure)
	{
		poseLinks.clear();
		if (body && figure.body == body) {
			for (const auto& l : body->links) {
				poseLinks.push_back(From(figure.now[l.bone], l.toBone));
			}
		}
	}

	Pose Bodies::Settled(int tri) const
	{
		const auto& t = body->tris[static_cast<std::size_t>(tri)];
		if (bent[t.group] == frame) {
			return Frame(tri, 1);
		}
		Vec3 p[3];
		for (int k = 0; k < 3; ++k) {
			const auto m = Mix(body->points[t.p[k]], nowLinks);
			p[k] = Get(_mm_add_ps(Turn(m, figure_->rest[t.p[k]]), m.at));
		}
		return Make(p[0], p[1], p[2]);
	}

	void Bodies::Late(const Body& a_body, const std::vector<BonePose>& now)
	{
		poseLinks.clear();
		for (const auto& l : a_body.links) {
			if (l.bone >= now.size()) {
				poseLinks.clear();
				return;
			}
			poseLinks.push_back(From(now[l.bone], l.toBone));
		}
	}

	bool Bodies::LatePlaced(const Body& a_body, const std::vector<Vec3>& rest, int tri, Pose& out_)
	{
		if (poseLinks.size() != a_body.links.size() || tri < 0 || static_cast<std::size_t>(tri) >= a_body.tris.size()) {
			return false;
		}
		const auto& t = a_body.tris[static_cast<std::size_t>(tri)];
		Vec3        p[3];
		for (int k = 0; k < 3; ++k) {
			if (t.p[k] >= rest.size()) {
				return false;
			}
			const auto m = Mix(a_body.points[t.p[k]], poseLinks);
			p[k] = Get(_mm_add_ps(Turn(m, rest[t.p[k]]), m.at));
		}
		out_ = Make(p[0], p[1], p[2]);
		return true;
	}

	Pose Bodies::Placed(int tri) const
	{
		if (poseLinks.empty()) {
			return Settled(tri);
		}
		const auto& t = body->tris[static_cast<std::size_t>(tri)];
		Vec3        p[3];
		for (int k = 0; k < 3; ++k) {
			const auto m = Mix(body->points[t.p[k]], poseLinks);
			p[k] = Get(_mm_add_ps(Turn(m, figure_->rest[t.p[k]]), m.at));
		}
		return Make(p[0], p[1], p[2]);
	}

	Pose Bodies::Make(const Vec3& a, const Vec3& b, const Vec3& c)
	{
		Pose        p;
		p.a = (a + b + c) * (1 / 3.0f);
		Vec3        x = b - a;
		Vec3        z = Cross(x, c - a);
		const float lx = Length(x), lz = Length(z);
		if (lx < 1e-7f || lz < 1e-11f) {  // pinched flat: any steady direction will do
			p.axes[0] = { 1, 0, 0 };
			p.axes[1] = { 0, 1, 0 };
			p.axes[2] = { 0, 0, 1 };
			return p;
		}
		p.axes[0] = x * (1 / lx);
		p.axes[2] = z * (1 / lz);
		p.axes[1] = Cross(p.axes[2], p.axes[0]);
		return p;
	}

	void Bodies::Ride(Thread& t, float part) const
	{
		const auto on = [&](std::size_t i) { return Known(t.touch[i].shape); };
		// Points in the air go with the nearest one along the strand that sits on something.
		const auto n = t.pos.size();
		int        last = -1;
		static thread_local std::vector<int> with;
		with.assign(n, -1);
		for (std::size_t i = 0; i < n; ++i) {
			last = on(i) ? static_cast<int>(i) : last;
			with[i] = last;
		}
		last = -1;
		for (std::size_t i = n; i-- > 0;) {
			last = on(i) ? static_cast<int>(i) : last;
			if (last >= 0 && (with[i] < 0 || last - static_cast<int>(i) < static_cast<int>(i) - with[i])) {
				with[i] = last;
			}
		}
		for (std::size_t i = 0; i < n; ++i) {
			if (with[i] < 0 || (i == 0 && t.held[0])) {
				continue;
			}
			const int tri = t.touch[static_cast<std::size_t>(with[i])].shape;
			t.pos[i] = Frame(tri, part).ToWorld(Frame(tri, 0).ToLocal(t.pos[i]));
		}
		for (std::size_t s = 0; s < t.Segments(); ++s) {
			t.len[s] = (std::max)(1e-4f, Length(t.pos[s + 1] - t.pos[s]));
		}
		t.Straighten();
	}

	bool Bodies::Gone(int tri) const
	{
		if (!figure_ || !body || tri < 0 || static_cast<std::size_t>(tri) >= body->tris.size()) {
			return false;
		}
		const auto mesh = body->points[body->tris[static_cast<std::size_t>(tri)].p[0]].mesh;
		return mesh < figure_->gone.size() && figure_->gone[mesh];
	}

	void Bodies::Add(Beside& out, std::uint32_t k) const
	{
		if (figure_ && !figure_->gone.empty()) {
			if (const auto mesh = body->points[body->patches[k].first].mesh; mesh < figure_->gone.size() && figure_->gone[mesh]) {
				return;
			}
		}
		out.patch.push_back(static_cast<int>(k));
		out.x.push_back(patches[k].c.x);
		out.y.push_back(patches[k].c.y);
		out.z.push_back(patches[k].c.z);
		out.r.push_back(patches[k].r);
		out.far_.push_back(0.6f * body->patches[k].span);
	}

	void Bodies::Around(const Thread& t, float room, Beside& some) const
	{
		Empty(some);
		if (!body) {
			return;
		}
		static thread_local std::vector<Box> boxes;
		const Box  all = Boxes(t, boxes);
		const auto close = [&](const Ball& b, float span) {
			const float reach = b.r + room + 0.6f * span;  // the nearest spot may be in the middle of a triangle
			if (!all.Meets(b.c, reach)) {
				return false;
			}
			return boxes.size() == 1 || std::any_of(boxes.begin(), boxes.end(), [&](const Box& x) { return x.Meets(b.c, reach); });
		};
		for (const auto g : live) {
			if (!close(around[g], 0.02f)) {
				continue;
			}
			for (auto k = body->groups[g].firstPatch; k < body->groups[g].lastPatch; ++k) {
				if (close(patches[k], body->patches[k].span)) {
					Add(some, k);
				}
			}
		}
	}

	Bodies::Beside& Bodies::Found()
	{
		static thread_local Beside found;
		return found;
	}

	void Bodies::Look(const Thread& t, float dt) const
	{
		float fast = 0;
		for (const auto& v : t.vel) {
			fast = (std::max)(fast, Dot(v, v));
		}
		Around(t, 0.02f + (std::min)(0.02f, t.BallRadius()) + (std::sqrt(fast) + 0.5f) * dt, Found());
	}

	int Bodies::Nearest(const Vec3& p, float f, const Beside& some, float& d, Vec3& n, Vec3* smooth, float within) const
	{
		d = 1e9f;
		if (!body) {
			return -1;
		}
		// The two nearest points of different patches, then the triangles around them.
		float         best = 1, next = 1;
		std::uint32_t at = 0xFFFFFFFF, second = 0xFFFFFFFF;
		const __m128  px = _mm_set1_ps(p.x), py = _mm_set1_ps(p.y), pz = _mm_set1_ps(p.z), part = _mm_set1_ps(f);
		const auto    sum = [](__m128 x, __m128 y, __m128 z) { return _mm_add_ps(_mm_add_ps(_mm_mul_ps(x, x), _mm_mul_ps(y, y)), _mm_mul_ps(z, z)); };
		const auto    search = [&](int k) {
			const auto&   patch = body->patches[static_cast<std::size_t>(k)];
			float         here = (std::min)(next, 2.5f * best);
			std::uint32_t which = 0xFFFFFFFF;
			auto          i = patch.first;
			const float * ax = was.x.data(), *ay = was.y.data(), *az = was.z.data(), *bx = is.x.data(), *by = is.y.data(), *bz = is.z.data();
			for (; i + 4 <= patch.last; i += 4) {
				const auto lerp = [&](const float* a, const float* b_) {
					const __m128 from = _mm_loadu_ps(a + i);
					return _mm_add_ps(from, _mm_mul_ps(_mm_sub_ps(_mm_loadu_ps(b_ + i), from), part));
				};
				const __m128 l = sum(_mm_sub_ps(lerp(ax, bx), px), _mm_sub_ps(lerp(ay, by), py), _mm_sub_ps(lerp(az, bz), pz));
				if (_mm_movemask_ps(_mm_cmplt_ps(l, _mm_set1_ps(here)))) {
					alignas(16) float v[4];
					_mm_store_ps(v, l);
					for (std::uint32_t q = 0; q < 4; ++q) {
						if (v[q] < here) {
							here = v[q];
							which = i + q;
						}
					}
				}
			}
			for (; i < patch.last; ++i) {
				const Vec3 q = Spot(i, f) - p;
				if (const float l = Dot(q, q); l < here) {
					here = l;
					which = i;
				}
			}
			if (which == 0xFFFFFFFF) {
				return;
			}
			if (here < best) {
				next = best;
				second = at;
				best = here;
				at = which;
			} else {
				next = here;
				second = which;
			}
		};
		// The patch closest by its middle first: with that, most others are ruled out at once.
		const auto count = some.patch.size();
		static thread_local std::vector<std::pair<float, int>> look_;
		look_.clear();
		std::size_t i = 0;
		const auto  take = [&](std::size_t k, float far2) {
			const float gap = std::sqrt(far2) - some.r[k];
			look_.emplace_back((std::max)(0.0f, gap), some.patch[k]);
		};
		const __m128 most = _mm_set1_ps(within);
		for (; i + 4 <= count; i += 4) {
			const __m128 l = sum(_mm_sub_ps(_mm_loadu_ps(some.x.data() + i), px), _mm_sub_ps(_mm_loadu_ps(some.y.data() + i), py), _mm_sub_ps(_mm_loadu_ps(some.z.data() + i), pz));
			const __m128 reach = _mm_add_ps(_mm_add_ps(_mm_loadu_ps(some.r.data() + i), _mm_loadu_ps(some.far_.data() + i)), most);
			if (const int hit = _mm_movemask_ps(_mm_cmple_ps(l, _mm_mul_ps(reach, reach)))) {
				alignas(16) float v[4];
				_mm_store_ps(v, l);
				for (std::size_t q = 0; q < 4; ++q) {
					if (hit & (1 << q)) {
						take(i + q, v[q]);
					}
				}
			}
		}
		for (; i < count; ++i) {
			const Vec3  off = p - Vec3{ some.x[i], some.y[i], some.z[i] };
			const float reach = some.r[i] + some.far_[i] + within, l = Dot(off, off);
			if (l <= reach * reach) {
				take(i, l);
			}
		}
		if (look_.empty()) {
			return -1;
		}
		std::size_t first = 0;
		for (std::size_t k = 1; k < look_.size(); ++k) {
			first = look_[k].first < look_[first].first ? k : first;
		}
		search(look_[first].second);
		for (std::size_t k = 0; k < look_.size(); ++k) {
			if (k != first && look_[k].first * look_[k].first < (std::min)(next, 2.5f * best)) {
				search(look_[k].second);
			}
		}
		if (at == 0xFFFFFFFF) {
			return -1;
		}

		int   tri = -1;
		float least = 1e9f;
		float w[3] = { 1, 0, 0 };
		Vec3  spot;
		const auto look = [&](std::uint32_t a_tri) {
			const auto& t = body->tris[a_tri];
			float       u[3];
			const Vec3  q = ClosestOn(p, Spot(t.p[0], f), Spot(t.p[1], f), Spot(t.p[2], f), u);
			const Vec3  off = p - q;
			if (const float l = Dot(off, off); l < least) {
				least = l;
				tri = static_cast<int>(a_tri);
				spot = q;
				w[0] = u[0], w[1] = u[1], w[2] = u[2];
				return true;
			}
			return false;
		};
		bool joined = false;
		for (auto k = body->aroundAt[at]; k < body->aroundAt[at + 1]; ++k) {
			const auto& t = body->tris[body->around[k]];
			joined = joined || t.p[0] == second || t.p[1] == second || t.p[2] == second;
			look(body->around[k]);
		}
		if (second != 0xFFFFFFFF && !joined && next < 2.5f * best) {  // another part of the body may be as close
			for (auto k = body->aroundAt[second]; k < body->aroundAt[second + 1]; ++k) {
				look(body->around[k]);
			}
		}
		// On the far side of a triangle there may be a closer one behind it.
		for (int again = 0; again < 4; ++again) {
			const int   from = tri;
			const auto& t = body->tris[static_cast<std::size_t>(tri)];
			int         gone = -1;
			for (int k = 0; k < 3; ++k) {
				gone = w[k] <= 0 ? k : gone;
			}
			if (gone < 0) {
				break;
			}
			const auto a = t.p[(gone + 1) % 3], b = t.p[(gone + 2) % 3];
			for (auto k = body->aroundAt[a]; k < body->aroundAt[a + 1]; ++k) {
				const auto& o = body->tris[body->around[k]];
				if (static_cast<int>(body->around[k]) != from && (o.p[0] == b || o.p[1] == b || o.p[2] == b)) {
					look(body->around[k]);
				}
			}
			if (tri == from) {
				break;
			}
		}

		const auto& t = body->tris[static_cast<std::size_t>(tri)];
		Vec3        round = Out(t.p[0]) * w[0] + Out(t.p[1]) * w[1] + Out(t.p[2]) * w[2];
		round = round * (1 / (std::max)(1e-9f, Length(round)));
		const float l = std::sqrt(least);
		if (l > within) {
			return -1;
		}
		Vec3 way = round;
		d = l;
		if (l > 1e-6f) {
			way = (p - spot) * (1 / l);
			const bool inside = w[0] > 0 && w[1] > 0 && w[2] > 0;
			const Vec3 flat = inside ? Frame(tri, f).axes[2] : round;
			const bool open = !inside && ((w[0] <= 0 || body->points[t.p[0]].edge) && (w[1] <= 0 || body->points[t.p[1]].edge) && (w[2] <= 0 || body->points[t.p[2]].edge));
			if (Dot(way, flat) < (open ? -0.5f : 0.0f)) {
				d = -l;
				way = way * -1.0f;
			}
			// Right at the skin the way there means nothing.
			const float sure = (std::min)(1.0f, l / 0.001f);
			way = round * (1 - sure) + way * sure;
			way = way * (1 / (std::max)(1e-6f, Length(way)));
		}
		n = way;
		if (smooth) {
			*smooth = round;
		}
		return tri;
	}

	float Bodies::March(const Vec3& from, const Vec3& way, float most) const
	{
		static thread_local Beside all;
		Empty(all);
		for (const auto g : live) {
			for (auto k = body->groups[g].firstPatch; k < body->groups[g].lastPatch; ++k) {
				Add(all, k);
			}
		}
		for (float s = 0; s < most;) {
			float d;
			Vec3  n;
			if (Nearest(from + way * s, 0, all, d, n) < 0) {
				s += 0.02f;
			} else if (d < 0.0003f) {
				return s;
			} else {
				s += d;
			}
		}
		return -1;
	}

	bool Bodies::Rest(Vec3& p, const Vec3& way, float height, int when, const Beside& some, int& shape) const
	{
		for (int k = 0; k < 3; ++k) {
			float     d;
			Vec3      n;
			const int found = Nearest(p, When(when), some, d, n, nullptr, 0.02f + height);
			if (found < 0 || d > 0.02f) {
				return false;
			}
			shape = found;
			if (std::abs(d - height) < 0.0002f) {
				break;
			}
			const float along = Dot(way, n);
			if (along < 0.3f) {
				p += n * (height - d);  // that way leads along the skin or into it: straight out instead
			} else {
				p += way * ((height - d) / (std::max)(0.5f, along));
			}
		}
		// Never left inside.
		for (int k = 0; k < 3; ++k) {
			float     d;
			Vec3      n;
			const int found = Nearest(p, When(when), some, d, n, nullptr, 0.02f + height);
			if (found < 0 || d > -0.0005f) {
				break;
			}
			shape = found;
			p += n * (height - d);
		}
		return true;
	}

	bool Bodies::CarryBead(Thread& t, const Fluid& f, const Vec3& g, int step, float h, const Beside& some) const
	{
		if (t.held[0] || t.held[1] || t.feeding || some.empty()) {
			return false;
		}
		float       extent;
		const Vec3  middle = t.Middle(extent);
		const float big = t.BallRadius();
		if (t.hangs && !t.bead) {
			// A string does not grab the skin right beside the spot it hangs from.
			for (const auto& k : t.touch) {
				if (!Known(k.shape)) {
					continue;
				}
				const Vec3 root = At(k.shape, step).ToWorld(k.local);
				for (std::size_t i = 0; i < t.touch.size(); ++i) {
					if (t.touch[i].shape < 0 && Length(t.pos[i] - root) < 4 * big) {
						t.touch[i].wait = kPatience;
					}
				}
			}
		}
		// A splash that landed stretched out draws itself together; left alone it would lie there as a little stick.
		if (!(extent < (t.bead ? 3.0f : t.Segments() <= 2 && !t.hangs ? 5.0f : 1.8f) * big)) {
			return false;
		}
		Touch c;
		float closest = 1e9f, holding = 0;
		Vec3  slide;
		for (std::size_t i = 0; i < t.touch.size(); ++i) {
			const auto& k = t.touch[i];
			if (k.wait > 0 && !t.hangs) {
				return false;  // just let go
			}
			if (k.shape < 0) {
				continue;
			}
			if (!Known(k.shape)) {
				return false;
			}
			slide += k.slide;
			++holding;
			if (const float l = Length(t.pos[i] - middle); l < closest) {
				closest = l;
				c = k;
			}
		}
		if (holding == 0) {
			return false;
		}
		c.slide = slide * (1 / holding);
		const bool sags = t.bead && t.hangs;  // still a drop, drawn out from the point it hangs by
		if (sags) {
			c = t.touch[0];
		}

		const auto  region = body->tris[static_cast<std::size_t>(c.shape)].region;
		const Vec3  start = sags ? t.pos[0] : t.bead ? t.pos[1] : middle;
		if (!t.bead) {
			c.local = At(c.shape, step).ToLocal(middle);
		}
		const Vec3 carried = At(c.shape, step + 1).ToWorld(c.local);
		const Vec3 speed = (carried - start) * (1 / h);
		const Vec3 jolt = (speed - c.carry) * (0.25f / h);
		c.carry += (speed - c.carry) * 0.25f;

		const float m = f.density * t.TotalVolume();
		const float area = 3.8f * big * big;
		// A drop that hardly moves over the skin just goes with it, and feels around only now and then.
		if (t.bead && !t.hangs && c.grown >= 1 && Length(c.slide) < 0.0015f && c.idle < 3 &&
			f.fling * Fling(region) * m * Length(jolt) < kThrown * f.grip * area && std::all_of(t.touch.begin(), t.touch.end(), [&](const Touch& k) { return Known(k.shape); })) {
			t.move.assign(3, Vec3{});
			for (std::size_t i = 0; i < 3; ++i) {
				auto&      k = t.touch[i];
				const Pose there = At(k.shape, step + 1);
				const Vec3 p = there.ToWorld(k.local) + c.slide * h;
				k.local = there.ToLocal(p);
				k.carry = c.carry;
				k.idle = c.idle + 1;
				t.move[i] = p - t.pos[i];
			}
			return true;
		}
		c.idle = 0;

		// Which way is out, as something of this size feels it.
		Vec3  towards;
		Vec3  out;
		float d;
		{
			Vec3 n, first;
			if (Nearest(carried, When(step + 1), some, d, n, &first, 0.02f + big) < 0) {
				return false;
			}
			const Vec3 x = [&] {
				const Vec3 v = Cross(first, std::abs(first.z) < 0.8f ? Vec3{ 0, 0, 1 } : Vec3{ 1, 0, 0 });
				return v * (1 / Length(v));
			}();
			const Vec3 y = Cross(first, x);
			out = first;
			const bool here = IsWet(c.shape);
			for (const Vec3& side : { x, y, x * -1.0f, y * -1.0f }) {
				Vec3  around_;
				float gap;
				if (const int tri = Nearest(carried + side * (0.8f * big), When(step + 1), some, gap, n, &around_, 0.02f + big); tri >= 0 && std::abs(gap - d) < 1.5f * big) {
					out += around_ * 0.7f;
					if (!here && IsWet(tri)) {
						towards += side;  // a wet path beside it
					}
				}
			}
			const float sure = Length(out);
			out = sure > 0.5f ? out * (1 / sure) : t.bead ? c.normal : first;
			// It rolls over a corner instead of flipping to the other side of it.
			if (t.bead) {
				out = c.normal + (out - c.normal) * (1 - std::exp(-h / 0.03f));
				out = out * (1 / (std::max)(1e-4f, Length(out)));
			}
		}

		const Vec3  force = g * m;
		const float weight = Dot(force, out);
		// A swing of the limb either throws it off or does nothing: below kThrown of what holds it, it rides
		// with the skin. (It used to count in part: a running man's drops began to hang at every stride,
		// went back, and began again.) Thrown, it leaves with the skin's speed and is not taken back at once.
		const float swing = f.fling * Fling(region) * m * (std::max)(0.0f, -Dot(jolt, out));
		if (!t.hangs && swing > kThrown * f.grip * area && weight <= f.grip * area * (t.bead ? 1.0f : 0.8f)) {
			for (std::size_t i = 0; i < t.touch.size(); ++i) {
				if (t.touch[i].shape >= 0) {
					t.touch[i] = {};
					t.vel[i] = c.carry;
				}
				t.touch[i].wait = 6 * kPatience;
			}
			t.bead = false;
			return false;
		}
		const float fling = 0;
		// Kept a little below its limit when it settles, so it does not switch back and forth.
		// Once it hangs it goes on until it is a string, unless he turned and it now lies on top. In a
		// hollow, as beside the nose, it would sag and settle in turns and never get away.
		if (t.bead && t.hangs ? weight > -0.3f * Length(force) : weight + fling > f.grip * area * (t.bead ? 1.0f : 0.8f)) {
			if (t.hangs && !t.bead) {
				for (auto& k : t.touch) {
					if (k.shape < 0) {
						k.wait = kPatience;  // what hangs is not drawn back on to the skin
					}
				}
				return false;
			}
			// It sags from one point and is drawn out by its weight. Until it is a real string it is
			// moved as a whole: so short and fat a string would only thrash about.
			const float pull = Length(g);
			const Vec3  down = pull > 0 ? g * (1 / pull) : out;
			if (!t.hangs) {
				if (!t.bead) {
					t.RoundOff();
				}
				// It hangs from its upper end. From the lower one, the rest would swing over the top.
				if (Dot(t.pos[2] - t.pos[0], down) < 0) {
					std::swap(t.pos[0], t.pos[2]);
					std::swap(t.vel[0], t.vel[2]);
					std::swap(t.touch[0], t.touch[2]);
				}
				t.bead = t.hangs = true;
				t.volume[0] = 0.4f * t.TotalVolume();
				t.volume[1] = t.volume[0] * 1.5f;
			}
			const Vec3 want = (force - out * weight) * (0.2f * big / (3 * f.skin * area));
			c.slide += (want - c.slide) * (1 - std::exp(-h / 0.05f));
			c.slide = c.slide - out * Dot(c.slide, out);
			c.normal = out;
			c.grown = (std::min)(1.0f, c.grown + h / 0.15f);
			Vec3 root = carried + c.slide * h;
			int  shape = c.shape;
			Rest(root, out, kSitBead * big, step + 1, some, shape);
			root = carried + (root - carried) * (std::min)(1.0f, 0.12f * h / (std::max)(1e-9f, Length(root - carried)));

			// The tip follows what it hangs from a little late, and swings back under it.
			const Vec3  hung = t.pos[2] - t.pos[0];
			const float was = (std::max)(0.3f * big, Length(hung));
			Vec3        way = hung * (1 / (std::max)(1e-6f, Length(hung))) - c.carry * (h / was) * 0.5f;
			const Vec3  to = Dot(down, out) > 0.1f ? down : out * 0.5f + down;
			way += (to - way) * (1 - std::exp(-h / 0.08f));
			way = way * (1 / (std::max)(1e-4f, Length(way)));
			const float speedUp = std::clamp(f.density * pull * was / (3 * f.viscosity), 0.7f, 8.0f);
			const float length_ = was * (1 + h * speedUp);
			t.move.assign(3, Vec3{});
			for (int i = 0; i < 3; ++i) {
				const auto at = static_cast<std::size_t>(i);
				Vec3       p = root + way * (0.5f * length_ * static_cast<float>(i));
				for (int again = 0; i > 0 && again < 2; ++again) {
					float gap;
					Vec3  n;
					const float room = 0.2f * big * static_cast<float>(i);
					if (Nearest(p, When(step + 1), some, gap, n) < 0 || gap > room) {
						break;
					}
					p += n * (room - gap);
				}
				const Vec3 base = t.pos[at] + c.carry * h;
				if (const float l = Length(p - base); l > kFastest * h) {
					p = base + (p - base) * (kFastest * h / l);
				}
				auto& k = t.touch[at];
				k = c;
				k.shape = shape;
				k.local = At(shape, step + 1).ToLocal(p);
				k.grown = i == 0 ? c.grown : 0.0f;
				t.move[at] = p - t.pos[at];
			}
			if (length_ > 3.0f * big) {
				t.bead = false;  // a string from here on
				for (int i = 1; i < 3; ++i) {
					const auto at = static_cast<std::size_t>(i);
					t.touch[at] = {};
					t.touch[at].wait = kPatience;
					t.vel[at] = t.move[at] * (1 / h);
				}
				for (std::size_t k = 0; k < 2; ++k) {
					t.len[k] = (std::max)(1e-4f, Length(t.pos[k + 1] - t.pos[k]));
				}
				t.rest = t.len;
				t.pull.assign(2, 0.0f);
				t.rate.assign(2, 0.0f);
				t.Straighten();
			}
			return true;
		}
		t.hangs = false;

		Vec3 want = (force - out * weight) * (big / (3 * f.skin * area));
		want = want * (1 - 0.5f * f.coating);
		if (f.hold > 0 && Length(force - out * weight) + 0.5f * m * Length(jolt) < 3 * f.hold * area * (Length(c.slide) > 0.002f ? 0.3f : 1.0f)) {
			want = t.leaving ? want : Vec3{};  // it lies still until it is heavy enough or shaken
		}
		if (t.leaving) {
			// A drop the layer has just let go is helped on its way: twice the pull, and where there is any
			// slope at all, no slower than two centimetres a second. So it runs off and does not sit there.
			want = want * 2.0f;
			const Vec3 along = force - out * weight;
			if (const float steep = Length(along), w = Length(want); steep > 0.05f * Length(force) && w < 0.02f) {
				want = along * (0.02f / steep);
			}
		}
		if (IsWet(c.shape)) {
			want = want * kWetEase;  // it goes on over what is there already
		} else if (const float l = Length(towards); l > 0.1f) {
			want += towards * (0.25f * Length(want) / l);  // and leans to it, without turning off its way
		}
		if (const float w = Length(want); w > kFastest) {
			want = want * (kFastest / w);
		}
		c.slide += (want - c.slide) * (1 - std::exp(-h * 3 * f.skin / (f.density * big * big)));
		c.slide = c.slide - out * Dot(c.slide, out);

		if (!t.bead) {
			t.RoundOff();
			t.bead = true;
			c.grown = 0;
		}
		const float r = t.PointRadius(1), height = kSitBead * r;
		c.grown = (std::min)(1.0f, c.grown + h / 0.15f);
		Vec3 centre = carried + c.slide * h;
		int  shape = c.shape;
		if (!Rest(centre, out, height, step + 1, some, shape)) {
			t.bead = false;
			for (auto& k : t.touch) {
				k = {};
				k.wait = kPatience;
			}
			return false;
		}
		const auto limit = [&](const Vec3& p, const Vec3& base) {
			const Vec3  shift = p - base;
			const float l = Length(shift);
			return l > kFastest * h ? base + shift * (kFastest * h / l) : p;
		};
		{
			// Up or down on to the skin gently: a step in the shapes, or its own landing, is no jump.
			const Vec3  at = carried + c.slide * h, shift = centre - at;
			const float l = Length(shift);
			const float deep = 1 + (std::max)(0.0f, -d) / 0.002f;  // the deeper it is, the quicker
			const float part = 1 - std::exp(-h * deep * deep / 0.04f);
			const float most = (std::min)(kFastest, 0.12f * deep * deep) * h;
			centre = at + shift * (std::min)(part, most / (std::max)(1e-9f, l));
		}

		// It points the way it runs, and gets longer the faster it goes.
		Vec3 way = t.pos[2] - t.pos[0];
		way = way - out * Dot(way, out);
		const float quick = Length(c.slide);
		if (const float l = Length(way); l > 0.1f * big) {
			way = way * (1 / l);
		} else {
			way = quick > 1e-4f ? c.slide * (1 / quick) : Cross(out, std::abs(out.x) < 0.8f ? Vec3{ 1, 0, 0 } : Vec3{ 0, 1, 0 });
			way = way * (1 / Length(way));
		}
		if (quick > 0.002f) {
			const Vec3 to = c.slide * ((Dot(c.slide, way) < 0 ? -1.0f : 1.0f) / quick);
			way += (to - way) * (1 - std::exp(-h * (std::min)(8.0f, 200 * quick)));
			way = way * (1 / Length(way));
		}
		const float was = 0.5f * Length(t.pos[2] - t.pos[0]);
		const float half = was + (big * (0.5f + (std::min)(0.6f, 10 * quick)) - was) * (1 - std::exp(-h * 8));

		const float even = 0.05f * (t.volume[0] - t.volume[1]);
		t.volume[0] -= even;
		t.volume[1] += even;
		t.move.assign(3, Vec3{});
		c.normal = out;
		for (int i = 0; i < 3; ++i) {
			Vec3 p = centre + way * (half * static_cast<float>(i - 1));
			int  on = shape;
			if (i != 1) {
				Vec3 q = p;
				if (Rest(q, out, height, step + 1, some, on)) {
					// Over an edge the end stays with the drop instead of reaching down the other side.
					const Vec3  shift = q - p;
					const float l = Length(shift);
					p = l > 0.7f * big ? p + shift * (0.7f * big / l) : q;
				} else {
					on = shape;
				}
				p = limit(p, t.pos[static_cast<std::size_t>(i)] + c.carry * h);
				float gap;
				Vec3  n;
				if (Nearest(p, When(step + 1), some, gap, n) >= 0 && gap < -0.001f) {
					p = centre + (q - centre) * (std::min)(1.0f, 0.5f * big / (std::max)(1e-6f, Length(q - centre)));
					if (Nearest(p, When(step + 1), some, gap, n) >= 0 && gap < 0) {
						p = p - n * gap;
					}
				}
			}
			auto& k = t.touch[static_cast<std::size_t>(i)];
			k = c;
			k.shape = on;
			k.local = At(on, step + 1).ToLocal(p);
			t.move[static_cast<std::size_t>(i)] = p - t.pos[static_cast<std::size_t>(i)];
		}
		return true;
	}

	void Bodies::Carry(Thread& t, const Fluid& f, const Vec3& gAll, int step, float h, ContactStats& stats) const
	{
		const Vec3& g = gAll;
		std::size_t n = t.Segments();
		t.move.assign(n + 1, Vec3{});
		int on = t.Touching();
		if (on == 0) {
			t.bead = t.hangs = false;
			// A drop in the air does not tumble: it is round, so only its shape would show the spin.
			if (!t.held[0] && !t.held[1] && !t.feeding) {
				float      extent;
				t.Middle(extent);
				if (extent < 3 * t.BallRadius()) {
					Vec3 mean;
					for (const auto& v : t.vel) {
						mean += v * (1.0f / static_cast<float>(t.vel.size()));
					}
					Vec3        along = t.pos.back() - t.pos.front();
					const float l = Length(along);
					along = l > 1e-6f ? along * (1 / l) : Vec3{ 0, 0, 1 };
					const float keep = std::exp(-h / 0.02f);
					for (auto& v : t.vel) {
						const Vec3 own = v - mean, stretch = along * Dot(own, along);
						v = mean + stretch + (own - stretch) * keep;
					}
				}
			}
			// A loose drop that has crumpled up in the air is a plain drop again.
			if (n > 3 && !t.held[0] && !t.held[1] && !t.feeding) {
				float extent;
				t.Middle(extent);
				if (extent < 1.3f * t.BallRadius()) {
					const auto old = t.touch;
					int        wait = 0;
					for (const auto& k : old) {
						wait = (std::max)(wait, k.wait);
					}
					t.RoundOff();
					for (auto& k : t.touch) {
						k.wait = wait;
					}
					t.move.assign(t.pos.size(), Vec3{});
				}
			}
			return;
		}
		const Beside& some = Found();
		if (CarryBead(t, f, g, step, h, some)) {
			return;
		}
		t.bead = false;
		n = t.Segments();
		t.move.assign(n + 1, Vec3{});
		on = t.Touching();
		// A strand that landed in a heap draws its ends in until it is one drop: folded up on itself it
		// has no reason to stay a string.
		float      extent;
		const Vec3 centre_ = t.Middle(extent);
		const bool heap = !t.held[0] && !t.held[1] && !t.feeding && !t.hangs && static_cast<std::size_t>(on) * 10 >= (n + 1) * 7 && extent < 0.36f * t.TotalLength();
		for (std::size_t i = 0; i <= n; ++i) {
			auto& c = t.touch[i];
			if (c.shape < 0) {
				continue;
			}
			if (!Known(c.shape) || some.empty()) {
				c = {};  // that body is gone
				--on;
				continue;
			}
			const auto  region = body->tris[static_cast<std::size_t>(c.shape)].region;
			const Vec3  carried = At(c.shape, step + 1).ToWorld(c.local);
			const Vec3  speed = (carried - t.pos[i]) * (1 / h);
			const Vec3  jolt = (speed - c.carry) * (0.25f / h);  // smoothed over about four steps
			c.jolt = Length(jolt);
			c.carry += (speed - c.carry) * 0.25f;
			const Vec3  carriedSpeed = c.carry;
			c.grown = (std::min)(1.0f, c.grown + h / 0.15f);

			// Its weight, and whatever still hangs from it.
			const float m = f.density * t.PointVolume(i);
			const float r = t.PointRadius(i);
			Vec3        force = g * m;
			float       length = 0;
			for (int side = 0; side < 2; ++side) {
				if ((side == 0 && i == 0) || (side == 1 && i == n)) {
					continue;
				}
				const std::size_t seg = side ? i : i - 1, other = side ? i + 1 : i - 1;
				length += 0.5f * t.len[seg];
				if (t.touch[other].shape < 0) {
					// It feels the weight of what hangs from it, not every twitch of a stiff strand.
					// That would tear it off the skin and drop it back over and over.
					float hanging = 0;
					for (std::size_t k = other;; side ? ++k : --k) {
						if (t.touch[k].shape >= 0) {
							hanging *= 0.5f;  // held at both ends
							break;
						}
						hanging += t.PointVolume(k);
						if (k == (side ? n : 0)) {
							break;
						}
					}
					const float most = 1.5f * hanging * f.density * Length(g) + 3.0f * f.surfaceTension * r;
					force += (t.pos[other] - t.pos[i]) * (std::clamp(t.pull[seg], 0.0f, most) / t.len[seg]);
				}
			}
			const float area = 2 * r * (std::max)(length, r);
			const float out = Dot(force, c.normal);
			const float swing = f.fling * Fling(region) * m * (std::max)(0.0f, -Dot(jolt, c.normal));

			// Too heavy for its hold: it lets go. The last point always stays, so a string forms from
			// it and a little is left behind. Only a hard flick takes that off, and only from some parts.
			// What hangs from a tip is not to stay stuck to the side of it.
			const float hold = f.grip * area * ((t.held[0] || t.held[1]) && region == Region::kShaft ? 0.35f : 1.0f);
			const bool  last = on == 1 && !t.held[0] && !t.held[1];
			// Nor does one spot hold up a whole lump.
			const float lump = f.density * Length(g) * kLump;
			// A swing throws it off or does nothing (see CarryBead).
			const float fling = swing > kThrown * hold ? swing : 0.0f;
			if (last ? fling > 6 * hold || (out > 3 * hold && Length(force) > lump) : out + fling > hold) {
				const bool thrown = fling > 0 && out <= hold;
				c = {};
				c.wait = thrown ? 6 * kPatience : kPatience;
				t.vel[i] = carriedSpeed;
				--on;
				++stats.letGo;
				continue;
			}

			// Creeps the way it is pulled along the skin: thick liquid slowly, big drops faster.
			const Vec3 along = force - c.normal * out;
			Vec3       want = along * (r / (3 * f.skin * area));
			if (const float w = Length(want); w > kFastest) {
				want = want * (kFastest / w);
			}
			if (IsWet(c.shape)) {
				want = want * kWetEase;
			}
			if (t.hangs) {
				want = want * 0.2f;  // what swings from it does not drag the spot it hangs from about
			}
			// Surface tension pulls a crooked strand straight along the skin, and a fat short one apart.
			const float quick = (std::min)(8.0f, (std::max)(0.02f, f.surfaceTension) / (f.skin * (std::max)(5e-4f, r)));
			if (i > 0 && i < n) {
				Vec3 bend = (t.pos[i - 1] + t.pos[i + 1]) * 0.5f - t.pos[i];
				want += (bend - c.normal * Dot(bend, c.normal)) * quick;
			}
			for (int side = 0; side < 2; ++side) {
				if ((side == 0 && i == 0) || (side == 1 && i == n)) {
					continue;
				}
				const std::size_t seg = side ? i : i - 1, other = side ? i + 1 : i - 1;
				const float       room = 0.9f * r - t.len[seg];
				if (room > 0) {
					Vec3 away = t.pos[i] - t.pos[other];
					away = away - c.normal * Dot(away, c.normal);
					const float l = Length(away);
					away = l > 1e-5f ? away * (1 / l) : Cross(c.normal, { 0.6f, 0.8f, 0 }) * (side ? 1.0f : -1.0f);
					want += away * (std::min)(0.15f, 12 * room);
				}
			}
			// A loose end draws in along the strand, the thinner the liquid the quicker, until it is a drop
			// again. Else what crumpled up where it landed would lie there and wriggle.
			if ((i == 0 && !t.held[0]) || (i == n && !t.held[1])) {
				if (!t.feeding && !t.hangs && static_cast<std::size_t>(on) * 10 >= (n + 1) * 7) {
					const std::size_t seg = i ? n - 1 : 0, other = i ? n - 1 : 1;
					Vec3              in = t.pos[other] - t.pos[i];
					in = in - c.normal * Dot(in, c.normal);
					if (const float l = Length(in); l > 1e-6f && t.len[seg] > 0.3f * r) {
						want += in * ((std::min)(0.035f, 2 * f.surfaceTension / f.skin) / l);
					}
				}
			}
			if (heap) {
				Vec3 in = centre_ - t.pos[i];
				in = in - c.normal * Dot(in, c.normal);
				want += in * (6 * (std::min)(1.0f, 0.05f / (std::max)(1e-4f, 6 * Length(in))));
			}
			const float ease = 1 - std::exp(-h * 3 * f.skin / (f.density * r * r));
			c.slide += (want - c.slide) * ease;
			c.slide = c.slide - c.normal * Dot(c.slide, c.normal);

			// Back on to the nearest surface, which may by now be another part of the body.
			Vec3      p = carried + c.slide * h;
			if (c.grown >= 1 && c.idle < 3 && Length(c.slide) < 0.0015f && fling <= 0.1f * hold) {
				++c.idle;  // it hardly moves over the skin: it just goes with it
				c.local = At(c.shape, step + 1).ToLocal(p);
				t.move[i] = p - t.pos[i];
				continue;
			}
			c.idle = 0;
			float     d;
			Vec3      normal;
			Vec3      smooth;
			const int near_ = Nearest(p, When(step + 1), some, d, normal, &smooth);
			if (near_ < 0 || d > 0.02f) {
				c = {};  // slid off an edge
				c.wait = kPatience;
				--on;
				continue;
			}
			// Down on to the skin gently, out of it at once.
			const float lift = (kSit * r - d) / (std::max)(0.5f, Dot(smooth, normal));
			p = p + smooth * (std::max)(lift, -0.25f * h);
			float     d2;
			Vec3      normal2;
			const bool still = d > 0 && std::abs(lift) < 0.0002f;  // nothing moved that could end up inside
			if (!still && Nearest(p, When(step + 1), some, d2, normal2) >= 0 && d2 < 0) {
				p = p - normal2 * d2;  // a fold: out of the neighbour too
			}
			// Never jerked about: what still pulls on it would be whipped along.
			Vec3 shift = p - carried;
			if (const float l = Length(shift); l > kFastest * h) {
				shift = shift * (kFastest * h / l);
				p = carried + shift;
			}
			c.shape = near_;
			c.normal += (smooth - c.normal) * (1 - std::exp(-h / 0.03f));
			const float straight = Length(c.normal);
			c.normal = straight > 0.1f ? c.normal * (1 / straight) : smooth;
			c.local = At(near_, step + 1).ToLocal(p);
			t.move[i] = p - t.pos[i];
		}
	}

	void Bodies::Collide(Thread& t, const Fluid& f, const std::vector<Vec3>& from, int step, float h, const Vec3& gravity, std::vector<Thread>& out, ContactStats& stats) const
	{
		const Beside& some = Found();
		// How far any skin moves in this step.
		const float moved = quickest * (1 - start) / static_cast<float>(steps);
		for (std::size_t i = 0; i < t.touch.size(); ++i) {
			if (t.touch[i].shape < 0) {
				t.touch[i].flown += Length(t.pos[i] - from[i]);
			}
		}
		if (some.empty()) {
			return;
		}
		const std::size_t n = t.Segments();
		std::uint32_t     seed = 2463534242u ^ static_cast<std::uint32_t>(t.age * 7919.0f) ^ static_cast<std::uint32_t>(t.pos[0].x * 1e5f) * 31u;
		seed = seed ? seed : 1u;
		for (std::size_t i = 0; i <= n; ++i) {
			auto& c = t.touch[i];
			if (c.shape >= 0 || (i == 0 && t.held[0]) || (i == n && t.held[1])) {
				continue;
			}
			c.wait = (std::max)(0, c.wait - 1);
			const float r = t.PointRadius(i);
			const float sit = kSit * r;

			// Follow the point through the step as the moving skin beside it sees it, so nothing fast slips through.
			const float f0 = When(step), f1 = When(step + 1);
			const float gone = Length(t.pos[i] - from[i]) + moved, reach_ = gone + sit;
			if (c.clear > reach_) {
				c.clear -= gone;
				continue;
			}
			c.clear = 0;
			float       d;
			Vec3        normal;
			const int   beside = Nearest(from[i], f0, some, d, normal, nullptr, (std::max)(reach_ + 0.002f, 0.02f));
			if (beside < 0 || d > reach_) {
				c.clear = (beside < 0 ? (std::max)(reach_ + 0.002f, 0.02f) : d) - gone;
				continue;
			}
			if (t.feeding && body->tris[static_cast<std::size_t>(beside)].region == Region::kShaft) {
				continue;  // a jet beside what it is leaving
			}
			const Vec3  start_ = Frame(beside, f1).ToWorld(Frame(beside, f0).ToLocal(from[i]));
			const Vec3  way = t.pos[i] - start_;
			const float l = Length(way);
			int         best = -1;
			float       at = 0;
			for (int k = 0; k < 16; ++k) {
				const int found = Nearest(start_ + way * at, f1, some, d, normal, nullptr, l + sit + 0.002f);
				if (found < 0) {
					break;
				}
				if (d - sit < 1e-4f) {
					best = found;
					break;
				}
				if (at >= 1) {
					break;
				}
				at = (std::min)(1.0f, at + (std::max)(1e-4f, d - sit) / (std::max)(l, 1e-6f));
			}
			if (best < 0) {
				continue;
			}
			Vec3 p = start_ + way * at;
			for (int k = 0; k < 4 && d < sit - 0.0002f; ++k) {  // out of one fold may be into another
				p = p - normal * (d - sit);
				const int found = Nearest(p, f1, some, d, normal);
				if (found < 0) {
					break;
				}
				best = found;
			}
			const Vec3  moving = p - At(best, step).ToWorld(At(best, step + 1).ToLocal(p));
			Vec3        under = moving * (1 / h);
			// Skin does not really move this fast: it is a bone that jumped, as cloth on a cloak's own
			// physics can. Liquid is not thrown by it.
			if (const float quick = Length(under); quick > kJump) {
				under = under * (kJump / quick);
				++stats.jumps;
			}
			const Vec3  relative = t.vel[i] - under;
			const float into = -Dot(relative, normal);
			t.pos[i] = p;
			if (c.wait > 0) {
				if (into > 0) {
					t.vel[i] += normal * into;
				}
				continue;
			}
			stats.hardest = (std::max)(stats.hardest, into);
			c.clear = 0;
			c.shape = best;
			c.normal = normal;
			c.local = At(best, step + 1).ToLocal(p);
			c.carry = under;
			c.slide = relative + normal * into;
			if (const float w = Length(c.slide); w > kFastest) {
				c.slide = c.slide * (kFastest / w);
			}
			t.vel[i] = under + c.slide;

			// A hard hit knocks some of it loose. Not a drip that only fell a little way, nor a small drop
			// that surface tension holds together, and what flew off a splash does not splash again.
			const float       flown = std::exchange(c.flown, 0.0f);
			const std::size_t seg = i < n ? i : n - 1;
			const bool        drop_ = n <= 2;
			const float       size_ = drop_ ? t.TotalVolume() : t.volume[seg];
			const float       gentle = f.splashSpeed * std::clamp(std::pow(2e-7f / (std::max)(1e-12f, size_), size_ < 2e-7f ? 1 / 3.0f : 1 / 6.0f), 0.8f, 2.5f);
			if (f.splatter <= 0 || t.spray || into < gentle || flown < f.splashFlight) {
				continue;
			}
			if (drop_) {
				t.spray = true;  // one splash is all it makes
			}
			const float       share = f.splatter * (std::min)(0.5f, 0.05f + (into - gentle) / 8.0f);
			const int         drops = into > 3 ? 2 : 1;
			const float       each = t.volume[seg] * share / drops;
			if (each < 5e-10f) {
				continue;
			}
			for (int k = 0; k < drops; ++k) {
				Vec3 side{ Noise(seed), Noise(seed), Noise(seed) };
				side = side - normal * Dot(side, normal);
				side = side * (1 / (std::max)(0.1f, Length(side)));
				const float quick = 0.6f + 0.4f * Noise(seed);
				const Vec3  v = under + c.slide * 0.5f + side * (0.45f * into * quick) + normal * (0.25f * into * quick);
				const float size = std::cbrt(each * 0.24f);
				Thread      drop = MakeDrop(p + normal * (size * 2 + r) + side * size, v, each);
				drop.hue = t.hue;
				drop.spray = true;
				for (auto& w : drop.touch) {
					w.wait = kPatience;
				}
				out.push_back(std::move(drop));
				t.volume[seg] -= each;
				++stats.splashes;
			}
		}
		// Liquid wets skin: a strand that stands off it is drawn down from where it already sits, one
		// point after the other. Not under an overhang, where its weight wins.
		if (!t.bead && !t.hangs && !t.feeding) {
			const float pull = (std::max)(1e-3f, Length(gravity));
			for (std::size_t i = 0; i <= n; ++i) {
				auto& c = t.touch[i];
				if (c.shape >= 0 || c.wait > 0 || c.clear > 0.012f || (i == 0 && t.held[0]) || (i == n && t.held[1])) {
					continue;
				}
				const auto settled = [&](std::size_t k) { return t.touch[k].shape >= 0 && t.touch[k].grown > 0.4f; };
				if (!(i > 0 && settled(i - 1)) && !(i < n && settled(i + 1))) {
					continue;
				}
				float     d;
				Vec3      normal;
				const int found = Nearest(t.pos[i], When(step + 1), some, d, normal);
				if (found < 0 || d > 0.012f || Dot(normal, gravity) > 0.35f * pull) {
					continue;
				}
				const auto& pose = At(found, step + 1);
				const Vec3  moving = t.pos[i] - At(found, step).ToWorld(pose.ToLocal(t.pos[i]));
				c.shape = found;
				c.normal = normal;
				c.local = pose.ToLocal(t.pos[i]);
				c.carry = moving * (1 / h);
				c.slide = {};
				c.grown = 0;
			}
		}
		for (std::size_t s = 0; s < n; ++s) {
			t.len[s] = (std::max)(1e-4f, Length(t.pos[s + 1] - t.pos[s]));
		}
	}
}
