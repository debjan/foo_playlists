#pragma once

// SDK-free configuration model and versioned binary serializer for foo_playlists.
// Must not include any foobar2000 SDK / Windows headers so it can be unit tested standalone.

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace foo_playlists {

// SDK-free mirror of Windows GUID (same memory layout as ::GUID).
struct PlaylistGuid {
	uint32_t data1 = 0;
	uint16_t data2 = 0;
	uint16_t data3 = 0;
	uint8_t data4[8] = {};

	bool is_null() const noexcept {
		if (data1 != 0 || data2 != 0 || data3 != 0) return false;
		for (uint8_t b : data4) {
			if (b != 0) return false;
		}
		return true;
	}
	friend bool operator==(const PlaylistGuid&, const PlaylistGuid&) = default;
};

enum class ColumnKind : uint8_t {
	TitleFormat = 0,
	PlayingIndicator = 1,
};

enum class ColumnAlignment : uint8_t {
	Left = 0,
	Center = 1,
	Right = 2,
};

struct ColumnSpec {
	std::string title;
	std::string format;
	uint32_t width_dpi96 = 100;
	ColumnAlignment alignment = ColumnAlignment::Left;
	bool visible = true;
	ColumnKind kind = ColumnKind::TitleFormat;
	uint32_t library_id = 0; // Link to ColumnLibrary entry; 0 when not linked.

	friend bool operator==(const ColumnSpec&, const ColumnSpec&) = default;
};

struct PlaylistConfig {
	bool follow_active = false;
	PlaylistGuid locked_guid;
	std::string locked_name_hint;
	std::vector<ColumnSpec> columns;

	friend bool operator==(const PlaylistConfig&, const PlaylistConfig&) = default;
};

inline constexpr uint32_t kConfigVersion = 2;
inline constexpr uint32_t kMaxColumns = 512;
inline constexpr uint32_t kMaxStringBytes = 1024 * 1024;
inline constexpr uint32_t kMinColumnWidth = 8;
inline constexpr uint32_t kMaxColumnWidth = 4096;

std::vector<ColumnSpec> make_default_columns();
PlaylistConfig make_default_config();

// Reorders visible columns according to display_order: display_order[newPos] is the index into the
// current visible column sequence of the column to show at newPos. Hidden columns keep their slots.
// Returns true if the column order changed; leaves columns untouched for invalid permutations.
bool apply_visible_column_order(std::vector<ColumnSpec>& columns, const std::vector<size_t>& display_order);

// Width clamped to [kMinColumnWidth, kMaxColumnWidth].
uint32_t clamp_column_width(uint32_t width) noexcept;

// Truncates s so that at most maxBytes bytes are kept without cutting a multi-byte UTF-8 sequence.
std::string truncate_utf8(const std::string& s, size_t maxBytes);

std::vector<uint8_t> serialize_config(const PlaylistConfig& config);

// Never throws on malformed input. Returns the default configuration when the input is null, empty,
// truncated, corrupt or uses an unknown version. Unknown trailing bytes after a valid payload are ignored.
PlaylistConfig deserialize_config(const uint8_t* data, size_t size);
inline PlaylistConfig deserialize_config(const std::vector<uint8_t>& blob) {
	return deserialize_config(blob.data(), blob.size());
}

} // namespace foo_playlists
