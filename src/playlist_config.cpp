#include "playlist_config.h"

#include <cstring>
#include <limits>

namespace foo_playlists {

namespace {

void put_u8(std::vector<uint8_t>& out, uint8_t v) {
	out.push_back(v);
}

void put_u16(std::vector<uint8_t>& out, uint16_t v) {
	out.push_back(static_cast<uint8_t>(v & 0xFF));
	out.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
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
	bool read_u16(uint16_t& v) {
		uint8_t b[2];
		if (!read_bytes(b, 2)) return false;
		v = static_cast<uint16_t>(b[0] | (static_cast<uint16_t>(b[1]) << 8));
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

} // namespace

uint32_t clamp_column_width(uint32_t width) noexcept {
	if (width < kMinColumnWidth) return kMinColumnWidth;
	if (width > kMaxColumnWidth) return kMaxColumnWidth;
	return width;
}

std::string truncate_utf8(const std::string& s, size_t maxBytes) {
	if (s.size() <= maxBytes) return s;
	size_t cut = maxBytes;
	// Step back over UTF-8 continuation bytes (10xxxxxx) so a multi-byte sequence is not split.
	while (cut > 0 && (static_cast<uint8_t>(s[cut]) & 0xC0) == 0x80) --cut;
	return s.substr(0, cut);
}

std::vector<ColumnSpec> make_default_columns() {
	std::vector<ColumnSpec> cols;
	cols.reserve(6);

	ColumnSpec playing;
	playing.title = "Playing";
	playing.format = "";
	playing.width_dpi96 = 28;
	playing.alignment = ColumnAlignment::Center;
	playing.visible = true;
	playing.kind = ColumnKind::PlayingIndicator;
	cols.push_back(playing);

	ColumnSpec index;
	index.title = "#";
	index.format = "%list_index%";
	index.width_dpi96 = 40;
	index.alignment = ColumnAlignment::Right;
	index.visible = true;
	cols.push_back(index);

	ColumnSpec artist;
	artist.title = "Artist";
	artist.format = "%artist%";
	artist.width_dpi96 = 160;
	artist.alignment = ColumnAlignment::Left;
	artist.visible = true;
	cols.push_back(artist);

	ColumnSpec title;
	title.title = "Title";
	title.format = "%title%";
	title.width_dpi96 = 220;
	title.alignment = ColumnAlignment::Left;
	title.visible = true;
	cols.push_back(title);

	ColumnSpec album;
	album.title = "Album";
	album.format = "%album%";
	album.width_dpi96 = 180;
	album.alignment = ColumnAlignment::Left;
	album.visible = true;
	cols.push_back(album);

	ColumnSpec duration;
	duration.title = "Duration";
	duration.format = "%length%";
	duration.width_dpi96 = 60;
	duration.alignment = ColumnAlignment::Right;
	duration.visible = true;
	cols.push_back(duration);

	return cols;
}

PlaylistConfig make_default_config() {
	PlaylistConfig cfg;
	cfg.follow_active = false;
	cfg.locked_guid = PlaylistGuid{};
	cfg.locked_name_hint.clear();
	cfg.columns = make_default_columns();
	return cfg;
}

bool apply_visible_column_order(std::vector<ColumnSpec>& columns, const std::vector<size_t>& display_order) {
	std::vector<size_t> slots;
	std::vector<ColumnSpec> visible;
	slots.reserve(columns.size());
	visible.reserve(columns.size());
	for (size_t i = 0; i < columns.size(); ++i) {
		if (!columns[i].visible) continue;
		slots.push_back(i);
		visible.push_back(columns[i]);
	}
	if (display_order.size() != visible.size()) return false;

	std::vector<uint8_t> seen(visible.size(), 0);
	std::vector<ColumnSpec> reordered;
	reordered.reserve(visible.size());
	for (const size_t old_pos : display_order) {
		if (old_pos >= visible.size() || seen[old_pos] != 0) return false;
		seen[old_pos] = 1;
		reordered.push_back(visible[old_pos]);
	}

	bool changed = false;
	for (size_t i = 0; i < reordered.size(); ++i) {
		if (!(reordered[i] == visible[i])) {
			changed = true;
			break;
		}
	}
	if (!changed) return false;

	for (size_t i = 0; i < slots.size(); ++i) columns[slots[i]] = std::move(reordered[i]);
	return true;
}

std::vector<uint8_t> serialize_config(const PlaylistConfig& config) {
	std::vector<uint8_t> out;
	out.reserve(64);

	put_u32(out, kConfigVersion);
	put_u8(out, config.follow_active ? 1 : 0);

	put_u32(out, config.locked_guid.data1);
	put_u16(out, config.locked_guid.data2);
	put_u16(out, config.locked_guid.data3);
	out.insert(out.end(), config.locked_guid.data4, config.locked_guid.data4 + 8);

	put_string(out, config.locked_name_hint);

	const size_t colCount = config.columns.size() > kMaxColumns ? kMaxColumns : config.columns.size();
	put_u32(out, static_cast<uint32_t>(colCount));
	for (size_t i = 0; i < colCount; ++i) {
		const ColumnSpec& col = config.columns[i];
		put_string(out, col.title);
		put_string(out, col.format);
		put_u32(out, clamp_column_width(col.width_dpi96));
		put_u8(out, static_cast<uint8_t>(col.alignment));
		put_u8(out, col.visible ? 1 : 0);
		put_u8(out, static_cast<uint8_t>(col.kind));
		put_u32(out, col.library_id);
	}
	return out;
}

PlaylistConfig deserialize_config(const uint8_t* data, size_t size) {
	const PlaylistConfig fallback = make_default_config();
	if (data == nullptr || size == 0) return fallback;

	Reader r(data, size);

	uint32_t version = 0;
	if (!r.read_u32(version)) return fallback;
	if (version != 1 && version != kConfigVersion) return fallback;

	PlaylistConfig cfg;
	cfg.locked_guid = PlaylistGuid{};
	cfg.locked_name_hint.clear();
	cfg.columns.clear();

	uint8_t follow = 0;
	if (!r.read_u8(follow) || follow > 1) return fallback;
	cfg.follow_active = (follow != 0);

	if (!r.read_u32(cfg.locked_guid.data1)) return fallback;
	if (!r.read_u16(cfg.locked_guid.data2)) return fallback;
	if (!r.read_u16(cfg.locked_guid.data3)) return fallback;
	if (!r.read_bytes(cfg.locked_guid.data4, 8)) return fallback;

	if (!r.read_string(cfg.locked_name_hint)) return fallback;

	uint32_t colCount = 0;
	if (!r.read_u32(colCount)) return fallback;
	if (colCount == 0 || colCount > kMaxColumns) return fallback;

	cfg.columns.reserve(colCount);
	for (uint32_t i = 0; i < colCount; ++i) {
		ColumnSpec col;
		if (!r.read_string(col.title)) return fallback;
		if (!r.read_string(col.format)) return fallback;

		uint32_t width = 0;
		if (!r.read_u32(width)) return fallback;
		col.width_dpi96 = clamp_column_width(width);

		uint8_t alignment = 0;
		if (!r.read_u8(alignment)) return fallback;
		if (alignment > static_cast<uint8_t>(ColumnAlignment::Right)) return fallback;
		col.alignment = static_cast<ColumnAlignment>(alignment);

		uint8_t visible = 0;
		if (!r.read_u8(visible) || visible > 1) return fallback;
		col.visible = (visible != 0);

		uint8_t kind = 0;
		if (!r.read_u8(kind)) return fallback;
		if (kind > static_cast<uint8_t>(ColumnKind::PlayingIndicator)) return fallback;
		col.kind = static_cast<ColumnKind>(kind);

		if (version >= 2) {
			if (!r.read_u32(col.library_id)) return fallback;
		}

		cfg.columns.push_back(std::move(col));
	}

	// Any remaining bytes are treated as unknown future extensions and ignored.
	return cfg;
}

} // namespace foo_playlists
