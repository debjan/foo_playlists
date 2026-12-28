#pragma once

// SDK-free global column library model and versioned binary serializer for foo_playlists.
// Stores reusable column definitions so columns created in one view can be added to another
// without being recreated. Must not include any foobar2000 SDK / Windows headers.

#include "playlist_config.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace foo_playlists {

inline constexpr uint32_t kColumnLibraryVersion = 2;
inline constexpr uint32_t kMaxLibraryColumns = 512;

struct ColumnLibraryEntry {
	uint32_t id = 0;
	std::string title;
	std::string format;
	uint32_t width_dpi96 = 100;
	ColumnAlignment alignment = ColumnAlignment::Left;
	ColumnKind kind = ColumnKind::TitleFormat;
	bool is_default = false; // Included in columns of newly created views.

	friend bool operator==(const ColumnLibraryEntry&, const ColumnLibraryEntry&) = default;
};

struct ColumnLibrary {
	uint32_t next_id = 1;
	std::vector<ColumnLibraryEntry> entries;

	friend bool operator==(const ColumnLibrary&, const ColumnLibrary&) = default;
};

// Library seeded with the default columns (fresh install / missing config), all marked default.
ColumnLibrary make_default_column_library();

// Column layout for a newly created view: library entries marked default, in library order. Falls
// back to make_default_columns() when no library entry is marked default.
std::vector<ColumnSpec> make_default_columns_from_library(const ColumnLibrary& library);

ColumnLibraryEntry* find_library_entry(ColumnLibrary& library, uint32_t id);
const ColumnLibraryEntry* find_library_entry(const ColumnLibrary& library, uint32_t id);

// Exact match by kind, title and format (ignores layout fields and id).
const ColumnLibraryEntry* find_matching_library_entry(const ColumnLibrary& library, const ColumnSpec& spec);

// Appends a new entry copied from spec (width clamped) and returns its new id, or 0 at capacity.
uint32_t add_library_entry(ColumnLibrary& library, const ColumnSpec& spec);

// Assigns library ids to columns that do not reference an existing entry yet: matches against
// existing library entries by definition, otherwise adds a new entry. Does not update existing
// entries' definitions.
void link_columns_to_library(ColumnLibrary& library, std::vector<ColumnSpec>& columns);

// Links columns like link_columns_to_library() and updates each referenced library entry's
// definition (title, format, width, alignment, kind) from the column.
void sync_library_from_columns(ColumnLibrary& library, std::vector<ColumnSpec>& columns);

std::vector<uint8_t> serialize_column_library(const ColumnLibrary& library);

// Never throws on malformed input. Returns the default library when the input is null, empty,
// truncated, corrupt or uses an unknown version. Unknown trailing bytes after a valid payload are ignored.
ColumnLibrary deserialize_column_library(const uint8_t* data, size_t size);
inline ColumnLibrary deserialize_column_library(const std::vector<uint8_t>& blob) {
	return deserialize_column_library(blob.data(), blob.size());
}

} // namespace foo_playlists
