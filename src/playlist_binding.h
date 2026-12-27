#pragma once

// SDK-free GUID/index reconciliation and row-formatting cache invalidation helpers.
// Must not include any foobar2000 SDK / Windows headers so it can be unit tested standalone.

#include "playlist_config.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace foo_playlists {

inline constexpr size_t kInvalidIndex = static_cast<size_t>(-1);

// Dense index mask (non-zero byte == set), the SDK-free mirror of pfc::bit_array.
using IndexMask = std::vector<uint8_t>;

inline bool mask_test(const IndexMask& mask, size_t index) noexcept {
	return index < mask.size() && mask[index] != 0;
}

inline size_t mask_count_before(const IndexMask& mask, size_t limit) noexcept {
	limit = (std::min)(limit, mask.size());
	size_t count = 0;
	for (size_t i = 0; i < limit; ++i) {
		if (mask[i] != 0) ++count;
	}
	return count;
}

// Tracks which playlist a locked view is bound to while the playlist list changes underneath it.
// Index permutation convention matches playlist_manager: order[newPosition] = oldPosition.
class PlaylistBinding {
public:
	PlaylistBinding() = default;
	PlaylistBinding(const PlaylistGuid& guid, std::string name_hint, size_t index) {
		lock_to(guid, std::move(name_hint), index);
	}

	// Locks to an explicit playlist; follow_active is turned off.
	void lock_to(const PlaylistGuid& guid, std::string name_hint, size_t index) {
		m_follow_active = false;
		m_guid = guid;
		m_name_hint = std::move(name_hint);
		m_index = index;
	}

	// Switches to follow-active mode; the live index becomes active_index. Stored GUID/name hint are kept
	// so that leaving follow mode can restore the previous lock if the caller prefers (see disable_follow).
	void enable_follow(size_t active_index) {
		m_follow_active = true;
		m_index = active_index;
	}

	// Leaves follow-active mode, freezing the playlist that is currently followed.
	void disable_follow(const PlaylistGuid& active_guid, std::string active_name, size_t active_index) {
		lock_to(active_guid, std::move(active_name), active_index);
	}

	void set_follow_active(bool follow, const PlaylistGuid& active_guid, std::string active_name, size_t active_index) {
		if (follow) {
			enable_follow(active_index);
		} else {
			disable_follow(active_guid, std::move(active_name), active_index);
		}
	}

	// The bound playlist could not be found (keeps GUID and name hint so it can be restored later).
	void mark_missing() noexcept { m_index = kInvalidIndex; }

	bool follow_active() const noexcept { return m_follow_active; }
	bool has_playlist() const noexcept { return m_index != kInvalidIndex; }
	bool is_missing() const noexcept { return !m_follow_active && !m_guid.is_null() && m_index == kInvalidIndex; }
	const PlaylistGuid& locked_guid() const noexcept { return m_guid; }
	const std::string& name_hint() const noexcept { return m_name_hint; }
	size_t playlist_index() const noexcept { return m_index; }

	// Re-binds a missing lock when a playlist with the saved GUID shows up again (undo / recycle bin restore).
	bool try_restore(const PlaylistGuid& candidate_guid, const std::string& candidate_name, size_t candidate_index) {
		if (!is_missing() || candidate_index == kInvalidIndex) return false;
		if (candidate_guid != m_guid) return false;
		m_index = candidate_index;
		if (!candidate_name.empty()) m_name_hint = candidate_name;
		return true;
	}

	// --- playlist_manager notifications -------------------------------------------------------------

	// A playlist was inserted at new_index. Locks at or after that position shift up by one.
	void on_playlist_created(size_t new_index) noexcept {
		if (has_playlist() && new_index <= m_index) ++m_index;
	}

	// Playlists were permuted: order[newPosition] = oldPosition.
	void on_playlists_reordered(const size_t* order, size_t count) noexcept {
		if (!has_playlist()) return;
		if (order == nullptr) {
			m_index = kInvalidIndex;
			return;
		}
		for (size_t newPos = 0; newPos < count; ++newPos) {
			if (order[newPos] == m_index) {
				m_index = newPos;
				return;
			}
		}
		m_index = kInvalidIndex;
	}

	// Playlists matching mask are about to be removed. Called before the removal is applied; old_count is the
	// number of playlists before removal. If the bound playlist is removed the binding becomes missing.
	void on_playlists_removing(const IndexMask& mask, size_t old_count, size_t new_count) noexcept {
		(void)new_count;
		if (!has_playlist()) return;
		if (m_index >= old_count) return;
		if (mask_test(mask, m_index)) {
			m_index = kInvalidIndex;
			return;
		}
		m_index -= mask_count_before(mask, m_index);
	}

	void on_playlist_renamed(size_t index, const std::string& new_name) {
		if (!m_follow_active && index == m_index) m_name_hint = new_name;
	}

	void on_active_playlist_changed(size_t active_index) noexcept {
		if (m_follow_active) m_index = active_index;
	}

private:
	bool m_follow_active = false;
	PlaylistGuid m_guid;
	std::string m_name_hint;
	size_t m_index = kInvalidIndex;
};

// Cache of formatted cell strings keyed by (row, column). The element owns one instance and calls the
// on_* event adapters from its playlist callbacks; every adapter keeps cells that cannot have changed.
class FormatCache {
public:
	const std::string* find(size_t item, size_t column) const noexcept {
		auto it = m_entries.find(make_key(item, column));
		return it == m_entries.end() ? nullptr : &it->second;
	}

	void put(size_t item, size_t column, std::string value) {
		m_entries[make_key(item, column)] = std::move(value);
	}

	void clear() noexcept { m_entries.clear(); }
	size_t size() const noexcept { return m_entries.size(); }
	bool empty() const noexcept { return m_entries.empty(); }

	// Drops cached cells for rows in [begin, end). end == kInvalidIndex means "to the end of the list".
	void invalidate_range(size_t begin, size_t end) {
		if (end <= begin) return;
		for (auto it = m_entries.begin(); it != m_entries.end();) {
			const size_t item = key_item(it->first);
			if (item >= begin && item < end) {
				it = m_entries.erase(it);
			} else {
				++it;
			}
		}
	}

	void invalidate_item(size_t item) { invalidate_range(item, item + 1); }

	void invalidate_mask(const IndexMask& mask, size_t old_count) {
		for (auto it = m_entries.begin(); it != m_entries.end();) {
			const size_t item = key_item(it->first);
			if (item < old_count && mask_test(mask, item)) {
				it = m_entries.erase(it);
			} else {
				++it;
			}
		}
	}

	// Items were inserted at start; every row from start onward moved (and %list_index% changed), so drop it.
	void on_items_added(size_t start, size_t count) {
		(void)count;
		invalidate_range(start, kInvalidIndex);
	}

	// Items in mask were removed; old rows from the first removed position onward changed position.
	void on_items_removed(const IndexMask& mask, size_t old_count, size_t new_count) {
		(void)new_count;
		const size_t limit = (std::min)(old_count, mask.size());
		for (size_t i = 0; i < limit; ++i) {
			if (mask[i] != 0) {
				invalidate_range(i, kInvalidIndex);
				return;
			}
		}
	}

	// order[newPosition] = oldPosition. Rows that stayed at the same position keep their cached cells.
	void on_items_reordered(const size_t* order, size_t count) {
		if (order == nullptr) {
			clear();
			return;
		}
		std::vector<uint8_t> moved(count, 0);
		for (size_t newPos = 0; newPos < count; ++newPos) {
			const size_t oldPos = order[newPos];
			if (oldPos != newPos) {
				if (oldPos < count) moved[oldPos] = 1;
				moved[newPos] = 1;
			}
		}
		for (auto it = m_entries.begin(); it != m_entries.end();) {
			const size_t item = key_item(it->first);
			if (item >= count || moved[item] != 0) {
				it = m_entries.erase(it);
			} else {
				++it;
			}
		}
	}

	void on_items_replaced(const IndexMask& mask, size_t old_count) { invalidate_mask(mask, old_count); }
	void on_items_modified(const IndexMask& mask, size_t old_count) { invalidate_mask(mask, old_count); }

private:
	static uint64_t make_key(size_t item, size_t column) noexcept {
		return (static_cast<uint64_t>(item) << 32) | static_cast<uint64_t>(static_cast<uint32_t>(column));
	}
	static size_t key_item(uint64_t key) noexcept { return static_cast<size_t>(key >> 32); }

	std::unordered_map<uint64_t, std::string> m_entries;
};

// Computes a playlist permutation (order[newPosition] = oldPosition) for dragging the selected items to
// insert_index, which is expressed in original list coordinates (as returned by a drop-target hit test before
// the selected rows are pulled out). The selected items keep their relative order. Returns an empty vector when
// there is nothing to do (no/invalid selection, all items selected, or the resulting order is unchanged).
inline std::vector<size_t> compute_drop_move_order(size_t item_count, const std::vector<size_t>& selected_indices,
                                                   size_t insert_index) {
	if (item_count == 0 || insert_index == kInvalidIndex) return {};

	std::vector<uint8_t> selected(item_count, 0);
	size_t selected_count = 0;
	for (size_t index : selected_indices) {
		if (index < item_count && selected[index] == 0) {
			selected[index] = 1;
			++selected_count;
		}
	}
	if (selected_count == 0 || selected_count == item_count) return {};

	const size_t count = selected_count;
	std::vector<size_t> selected_positions;
	std::vector<size_t> nonselected;
	selected_positions.reserve(count);
	nonselected.reserve(item_count - count);
	for (size_t i = 0; i < item_count; ++i) {
		if (selected[i] != 0) {
			selected_positions.push_back(i);
		} else {
			nonselected.push_back(i);
		}
	}

	size_t insert = (std::min)(insert_index, item_count);
	size_t selected_before = 0;
	for (size_t i = 0; i < insert; ++i) {
		if (selected[i] != 0) ++selected_before;
	}
	insert -= selected_before;
	if (insert > nonselected.size()) insert = nonselected.size();

	std::vector<size_t> order;
	order.reserve(item_count);
	order.insert(order.end(), nonselected.begin(), nonselected.begin() + static_cast<std::ptrdiff_t>(insert));
	order.insert(order.end(), selected_positions.begin(), selected_positions.end());
	order.insert(order.end(), nonselected.begin() + static_cast<std::ptrdiff_t>(insert), nonselected.end());

	bool changed = false;
	for (size_t i = 0; i < item_count; ++i) {
		if (order[i] != i) {
			changed = true;
			break;
		}
	}
	if (!changed) return {};
	return order;
}

} // namespace foo_playlists
