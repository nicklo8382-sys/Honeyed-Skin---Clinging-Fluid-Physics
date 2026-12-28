#include "core/Jobs.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>

namespace hs::Jobs
{
	namespace
	{
		struct Pool
		{
			std::mutex                       lock;
			std::condition_variable          wake;
			const std::function<void(int)>*  work = nullptr;
			std::uint64_t                    round = 0;
			int                              count = 0;
			int                              inside = 0;  // helpers still in this round; under lock
			std::atomic<int>                 next{ 0 };
			std::atomic<int>                 done{ 0 };
			int                              helpers = 0;

			void Take(const std::function<void(int)>& a_work, int a_count)
			{
				for (int i = next.fetch_add(1); i < a_count; i = next.fetch_add(1)) {
					a_work(i);
					done.fetch_add(1, std::memory_order_release);
				}
			}
			void Loop()
			{
				std::uint64_t seen = 0;
				for (;;) {
					const std::function<void(int)>* todo = nullptr;
					int                             many = 0;
					{
						std::unique_lock hold(lock);
						wake.wait(hold, [&] { return round != seen && work; });
						seen = round;
						todo = work;
						many = count;
						++inside;
					}
					Take(*todo, many);
					const std::scoped_lock hold(lock);
					--inside;
				}
			}
			explicit Pool(int a_most)
			{
				helpers = std::clamp(static_cast<int>(std::thread::hardware_concurrency()) / 2 - 1, 0, a_most);
				for (int i = 0; i < helpers; ++i) {
					std::thread([this] { Loop(); }).detach();
				}
			}
		};

		Pool& Get()
		{
			static Pool* pool = new Pool(7);  // never deleted: the helpers live as long as the game
			return *pool;
		}
		Pool& Spare()
		{
			static Pool* pool = new Pool(3);
			return *pool;
		}
		void RunOn(Pool& p, int a_count, const std::function<void(int)>& a_work);
	}

	namespace
	{
		struct Beside
		{
			std::mutex              lock;
			std::condition_variable wake, done;
			std::function<void()>   work;
			bool                    busy = false;  // under lock

			Beside()
			{
				std::thread([this] {
					std::unique_lock hold(lock);
					for (;;) {
						wake.wait(hold, [&] { return busy; });
						hold.unlock();
						work();
						hold.lock();
						busy = false;
						done.notify_all();
					}
				}).detach();
			}
		};
		Beside& Other()
		{
			static Beside* other = new Beside;  // never deleted, like the helpers
			return *other;
		}
	}

	void Start(std::function<void()> a_work)
	{
		Wait();
		auto& o = Other();
		{
			const std::scoped_lock hold(o.lock);
			o.work = std::move(a_work);
			o.busy = true;
		}
		o.wake.notify_one();
	}

	void Wait()
	{
		auto&            o = Other();
		std::unique_lock hold(o.lock);
		o.done.wait(hold, [&] { return !o.busy; });
	}

	bool WaitFor(double a_milliseconds)
	{
		auto&            o = Other();
		std::unique_lock hold(o.lock);
		return o.done.wait_for(hold, std::chrono::duration<double, std::milli>(a_milliseconds), [&] { return !o.busy; });
	}

	int Helpers() { return Get().helpers; }

	void Run(int a_count, const std::function<void(int)>& a_work) { RunOn(Get(), a_count, a_work); }
	void RunAside(int a_count, const std::function<void(int)>& a_work) { RunOn(Spare(), a_count, a_work); }

	namespace
	{
	void RunOn(Pool& p, int a_count, const std::function<void(int)>& a_work)
	{
		if (a_count < 8 || p.helpers == 0) {
			for (int i = 0; i < a_count; ++i) {
				a_work(i);
			}
			return;
		}
		{
			const std::scoped_lock hold(p.lock);
			p.work = &a_work;
			p.count = a_count;
			p.next = 0;
			p.done = 0;
			++p.round;
		}
		p.wake.notify_all();
		p.Take(a_work, a_count);
		// Everything has been handed out. Wait for the pieces the helpers are still busy with, and
		// for them to leave, so none can touch the next round.
		for (;;) {
			if (p.done.load(std::memory_order_acquire) == a_count) {
				const std::scoped_lock hold(p.lock);
				if (p.inside == 0) {
					p.work = nullptr;
					return;
				}
			}
			std::this_thread::yield();
		}
	}
	}
}
