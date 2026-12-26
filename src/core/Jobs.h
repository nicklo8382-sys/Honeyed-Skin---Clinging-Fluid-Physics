#pragma once

#include <functional>

// Splits work over a few helper threads and waits for all of it. The caller works too.
namespace hs::Jobs
{
	int  Helpers();  // threads beside the caller
	void Run(int a_count, const std::function<void(int)>& a_work);
}
