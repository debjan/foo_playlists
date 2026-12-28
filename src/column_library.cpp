#include "column_library.h"

#include <cstring>
#include <limits>

namespace foo_playlists {

namespace {

void put_u8(std::vector<uint8_t>& out, uint8_t v) {
	out.push_back(v);
}

void put_u32(std::vector<uint8_t>& out, uint32_t v) {
	out.push_back(static_cast<uint8_t>(v & 0xFF));
	out.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
	out.push_back(static_cast<uint8_t>((v >> 16) & 0xFF));
	out.push_back(static_cast<uint8_t>((v >> 24) & 0xFF));
}

void put_string(std::vector<uint8_t>& out, const std::string& s) {
	const std::string bounded = s.size() > kMaxStringBytes ? truncate_utf8(s, kMaxStringBytes) : s;
	put_u32(out, static_cast<uint32_t>(bounded.size()));
	out.insert(out.end(), bounded.begin(), bounded.end());
}

class Reader {
public:
	Reader(const uint8_t* data, size_t size) : m_data(data), m_size(size), m_pos(0) {}

	size_t remaining() const noexcept { return m_size - m_pos; }

	bool read_bytes(void* out, size_t count) {
		if (count > remaining()) return false;
		if (count != 0) std::memcpy(out, m_data + m_pos, count);
		m_pos += count;
		return true;
	}
	bool read_u8(uint8_t& v) {
		if (remaining() < 1) return false;
		v = m_data[m_pos++];
		return true;
	}
	bool read_u32(uint32_t& v) {
		uint8_t b[4];
		if (!read_bytes(b, 4)) return false;
		v = static_cast<uint32_t>(b[0]) | (static_cast<uint32_t>(b[1]) << 8) | (static_cast<uint32_t>(b[2]) << 16) |
		    (static_cast<uint32_t>(b[3]) << 24);
		return true;
	}
	bool read_string(std::string& out) {
		uint32_t len = 0;
		if (!read_u32(len)) return false;
		if (len > kMaxStringBytes) return false;
		if (len > remaining()) return false;
		const uint8_t* ptr = m_data + m_pos;
		if (!is_valid_utf8_text(ptr, len)) return false;
		out.assign(reinterpret_cast<const char*>(ptr), len);
		m_pos += len;
		return true;
	}

	// Valid UTF-8, no NUL bytes, no overlong forms, no surrogates, nothing above U+10FFFF.
	static bool is_valid_utf8_text(const uint8_t* s, size_t n) {
		size_t i = 0;
		while (i < n) {
			const uint8_t c = s[i];
			if (c == 0) return false;
			if (c < 0x80) {
				++i;
			} else if ((c & 0xE0) == 0xC0) {
				if (i + 1 >= n) return false;
				const uint8_t c1 = s[i + 1];
				if ((c1 & 0xC0) != 0x80) return false;
				const uint32_t cp = ((c & 0x1F) << 6) | (c1 & 0x3F);
				if (cp < 0x80) return false;
				i += 2;
			} else if ((c & 0xF0) == 0xE0) {
				if (i + 2 >= n) return false;
				const uint8_t c1 = s[i + 1], c2 = s[i + 2];
				if ((c1 & 0xC0) != 0x80 || (c2 & 0xC0) != 0x80) return false;
				const uint32_t cp = ((c & 0x0F) << 12) | ((c1 & 0x3F) << 6) | (c2 & 0x3F);
				if (cp < 0x800) return false;
				if (cp >= 0xD800 && cp <= 0xDFFF) return false;
				i += 3;
			} else if ((c & 0xF8) == 0xF0) {
				if (i + 3 >= n) return false;
				const uint8_t c1 = s[i + 1], c2 = s[i + 2], c3 = s[i + 3];
				if ((c1 & 0xC0) != 0x80 || (c2 & 0xC0) != 0x80 || (c3 & 0xC0) != 0x80) return false;
				const uint32_t cp = ((c & 0x07) << 18) | ((c1 & 0x3F) << 12) | ((c2 & 0x3F) << 6) | (c3 & 0x3F);
				if (cp < 0x10000 || cp > 0x10FFFF) return false;
				i += 4;
			} else {
				return false;
			}
		}
		return true;
	}

private:
	const uint8_t* m_data;
	size_t m_size;
	size_t m_pos;
};

bool same_definition(const ColumnLibraryEntry& entry, const ColumnSpec& spec) {
	return entry.kind == spec.kind && entry.title == spec.title && entry.format == spec.format;
}

} // namespace

ColumnLibrary make_default_column_library() {
	ColumnLibrary library;
	for (const ColumnSpec& spec : make_default_columns()) {
		const uint32_t id = add_library_entry(library, spec);
		if (ColumnLibraryEntry* entry = find_library_entry(library, id)) entry->is_default = true;
	}
	return library;
}

std::vector<ColumnSpec> make_default_columns_from_library(const ColumnLibrary& library) {
	std::vector<ColumnSpec> cols;
	for (const ColumnLibraryEntry& entry : library.entries) {
		if (!entry.is_default) continue;
		ColumnSpec spec;
		spec.title = entry.title;
		spec.format = entry.format;
		spec.width_dpi96 = clamp_column_width(entry.width_dpi96);
		spec.alignment = entry.alignment;
		spec.visible = true;
		spec.kind = entry.kind;
		spec.library_id = entry.id;
		cols.push_back(std::move(spec));
	}
	if (cols.empty()) return make_default_columns();
	return cols;
}

ColumnLibraryEntry* find_library_entry(ColumnLibrary& library, uint32_t id) {
	if (id == 0) return nullptr;
	for (ColumnLibraryEntry& entry : library.entries) {
		if (entry.id == id) return &entry;
	}
	return nullptr;
}

const ColumnLibraryEntry* find_library_entry(const ColumnLibrary& library, uint32_t id) {
	if (id == 0) return nullptr;
	for (const ColumnLibraryEntry& entry : library.entries) {
		if (entry.id == id) return &entry;
	}
	return nullptr;
}

const ColumnLibraryEntry* find_matching_library_entry(const ColumnLibrary& library, const ColumnSpec& spec) {
	for (const ColumnLibraryEntry& entry : library.entries) {
		if (same_definition(entry, spec)) return &entry;
	}
	return nullptr;
}

uint32_t add_library_entry(ColumnLibrary& library, const ColumnSpec& spec) {
	if (library.entries.size() >= kMaxLibraryColumns) return 0;

	uint32_t candidate = library.next_id == 0 ? 1 : library.next_id;
	while (candidate != 0 && find_library_entry(library, candidate) != nullptr) {
		if (candidate == std::numeric_limits<uint32_t>::max()) {
			candidate = 0;
			break;
		}
		++candidate;
	}
	if (candidate == 0) return 0;

	ColumnLibraryEntry entry;
	entry.id = candidate;
	entry.title = spec.title;
	entry.format = spec.format;
	entry.width_dpi96 = clamp_column_width(spec.width_dpi96);
	entry.alignment = spec.alignment;
	entry.kind = spec.kind;
	library.entries.push_back(std::move(entry));
	library.next_id = candidate == std::numeric_limits<uint32_t>::max() ? 0 : candidate + 1;
	return candidate;
}

void link_columns_to_library(ColumnLibrary& library, std::vector<ColumnSpec>& columns) {
	for (ColumnSpec& col : columns) {
		if (find_library_entry(library, col.library_id) != nullptr) continue;
		if (const ColumnLibraryEntry* match = find_matching_library_entry(library, col)) {
			col.library_id = match->id;
			continue;
		}
		col.library_id = add_library_entry(library, col);
	}
}

void sync_library_from_columns(ColumnLibrary& library, std::vector<ColumnSpec>& columns) {
	for (ColumnSpec& col : columns) {
		ColumnLibraryEntry* entry = find_library_entry(library, col.library_id);
		if (entry == nullptr) {
			const ColumnLibraryEntry* match = find_matching_library_entry(library, col);
			if (match != nullptr) {
				col.library_id = match->id;
				entry = find_library_entry(library, match->id);
			} else {
				col.library_id = add_library_entry(library, col);
				continue;
			}
		}
		if (entry != nullptr) {
			entry->title = col.title;
			entry->format = col.format;
			entry->width_dpi96 = clamp_column_width(col.width_dpi96);
			entry->alignment = col.alignment;
			entry->kind = col.kind;
		}
	}
}

std::vector<uint8_t> serialize_column_library(const ColumnLibrary& library) {
	std::vector<uint8_t> out;
	out.reserve(64);

	put_u32(out, kColumnLibraryVersion);
	put_u32(out, library.next_id);

	const size_t count = library.entries.size() > kMaxLibraryColumns ? kMaxLibraryColumns : library.entries.size();
	put_u32(out, static_cast<uint32_t>(count));
	for (size_t i = 0; i < count; ++i) {
		const ColumnLibraryEntry& entry = library.entries[i];
		put_u32(out, entry.id);
		put_string(out, entry.title);
		put_string(out, entry.format);
		put_u32(out, clamp_column_width(entry.width_dpi96));
		put_u8(out, static_cast<uint8_t>(entry.alignment));
		put_u8(out, static_cast<uint8_t>(entry.kind));
		put_u8(out, entry.is_default ? 1 : 0);
	}
	return out;
}

ColumnLibrary deserialize_column_library(const uint8_t* data, size_t size) {
	const ColumnLibrary fallback = make_default_column_library();
	if (data == nullptr || size == 0) return fallback;

	Reader r(data, size);

	uint32_t version = 0;
	if (!r.read_u32(version)) return fallback;
	if (version != 1 && version != kColumnLibraryVersion) return fallback;

	uint32_t nextId = 0;
	if (!r.read_u32(nextId)) return fallback;

	uint32_t count = 0;
	if (!r.read_u32(count)) return fallback;
	if (count > kMaxLibraryColumns) return fallback;

	ColumnLibrary library;
	library.next_id = nextId;
	library.entries.reserve(count);
	for (uint32_t i = 0; i < count; ++i) {
		ColumnLibraryEntry entry;
		if (!r.read_u32(entry.id) || entry.id == 0) return fallback;
		if (find_library_entry(library, entry.id) != nullptr) return fallback;
		if (!r.read_string(entry.title)) return fallback;
		if (!r.read_string(entry.format)) return fallback;

		uint32_t width = 0;
		if (!r.read_u32(width)) return fallback;
		entry.width_dpi96 = clamp_column_width(width);

		uint8_t alignment = 0;
		if (!r.read_u8(alignment)) return fallback;
		if (alignment > static_cast<uint8_t>(ColumnAlignment::Right)) return fallback;
		entry.alignment = static_cast<ColumnAlignment>(alignment);

		uint8_t kind = 0;
		if (!r.read_u8(kind)) return fallback;
		if (kind > static_cast<uint8_t>(ColumnKind::PlayingIndicator)) return fallback;
		entry.kind = static_cast<ColumnKind>(kind);

		if (version >= 2) {
			uint8_t isDefault = 0;
			if (!r.read_u8(isDefault) || isDefault > 1) return fallback;
			entry.is_default = (isDefault != 0);
		} else {
			// Version 1 had no default flag: preserve the old behavior where the built-in default
			// columns were used for new views.
			const std::vector<ColumnSpec> defaults = make_default_columns();
			for (const ColumnSpec& def : defaults) {
				if (def.kind == entry.kind && def.title == entry.title && def.format == entry.format) {
					entry.is_default = true;
					break;
				}
			}
		}

		library.entries.push_back(std::move(entry));
	}

	// Any remaining bytes are treated as unknown future extensions and ignored.
	return library;
}

} // namespace foo_playlists
