#pragma once

#include <functional>

// Splits work over a few helper threads and waits for all of it. The caller works too.
namespace hs::Jobs
{
	int  Helpers();  // threads beside the caller
	void Run(int a_count, const std::function<void(int)>& a_work);
	// The same with a few helpers of its own, for the caller while work started with Start still goes on.
	void RunAside(int a_count, const std::function<void(int)>& a_work);

	// One piece of work that goes on while the caller does something else. Only one at a time, and
	// Run may be used either by it or by the caller, never by both: Wait before anything it touches.
	void Start(std::function<void()> a_work);
	void Wait();
	// The same, but gives up after a while. False: it is still going on, so nothing of its may be touched.
	bool WaitFor(double a_milliseconds);
}
