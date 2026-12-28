#pragma once

// Children are never part of this. One question, asked in one place, with the reason given so that a
// wrong answer can be traced. It is not a setting.
namespace hs::ChildCheck
{
	// True for a child. a_why: which rule said so.
	bool IsChild(RE::Actor* a_actor, std::string& a_why);
}
