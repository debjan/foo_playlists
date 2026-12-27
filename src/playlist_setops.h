#pragma once

// SDK-free set operations over track paths for foo_playlists.
// Header-only so the standalone core tests can include it without changing their compile command.

#include <cstddef>
#include <string>
#include <unordered_set>
#include <vector>

namespace foo_playlists {

enum class SetOperation : unsigned {
	Union = 0,
	Intersection = 1,
	Difference = 2,
	SymmetricDifference = 3,
};

// Identifies one element of the result: an index into either the A (false) or the B (true) input list.
struct SetOpPick {
	bool from_b = false;
	size_t index = 0;

	friend bool operator==(const SetOpPick&, const SetOpPick&) = default;
};

// Normalized comparison key for a track path. Windows paths are case-insensitive, so ASCII letters are folded.
inline std::string make_track_key(const std::string& path) {
	std::string key = path;
	for (char& ch : key) {
		if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
	}
	return key;
}

// Elements are track paths compared via make_track_key(). Each input is treated as a set: duplicate paths inside
// one playlist collapse and the first occurrence determines position and handle.
// Result order: A's elements in A order, then B-only elements in B order.
inline std::vector<SetOpPick> compute_set_operation(SetOperation op, const std::vector<std::string>& a,
                                                    const std::vector<std::string>& b) {
	struct Keyed { std::string key; size_t index; };

	std::vector<Keyed> uniqueA;
	std::vector<Keyed> uniqueB;
	std::unordered_set<std::string> keysA;
	std::unordered_set<std::string> keysB;
	uniqueA.reserve(a.size());
	uniqueB.reserve(b.size());
	keysA.reserve(a.size() * 2 + 1);
	keysB.reserve(b.size() * 2 + 1);

	for (size_t i = 0; i < a.size(); ++i) {
		std::string key = make_track_key(a[i]);
		if (keysA.insert(key).second) uniqueA.push_back({std::move(key), i});
	}
	for (size_t i = 0; i < b.size(); ++i) {
		std::string key = make_track_key(b[i]);
		if (keysB.insert(key).second) uniqueB.push_back({std::move(key), i});
	}

	auto inB = [&keysB](const std::string& key) { return keysB.find(key) != keysB.end(); };
	auto inA = [&keysA](const std::string& key) { return keysA.find(key) != keysA.end(); };

	std::vector<SetOpPick> out;
	out.reserve(uniqueA.size() + uniqueB.size());
	switch (op) {
	case SetOperation::Union:
		for (const Keyed& e : uniqueA) out.push_back({false, e.index});
		for (const Keyed& e : uniqueB) {
			if (!inA(e.key)) out.push_back({true, e.index});
		}
		break;
	case SetOperation::Intersection:
		for (const Keyed& e : uniqueA) {
			if (inB(e.key)) out.push_back({false, e.index});
		}
		break;
	case SetOperation::Difference:
		for (const Keyed& e : uniqueA) {
			if (!inB(e.key)) out.push_back({false, e.index});
		}
		break;
	case SetOperation::SymmetricDifference:
		for (const Keyed& e : uniqueA) {
			if (!inB(e.key)) out.push_back({false, e.index});
		}
		for (const Keyed& e : uniqueB) {
			if (!inA(e.key)) out.push_back({true, e.index});
		}
		break;
	}
	return out;
}

} // namespace foo_playlists
