// SDK-free unit tests for playlist_config, playlist_binding and playlist_setops.
// Build: cl /nologo /EHsc /std:c++20 /O2 /W4 /utf-8 src\playlist_config.cpp src\playlist_binding.cpp tests\core_tests.cpp /Fe:core_tests.exe

#include "../src/column_library.h"
#include "../src/playlist_binding.h"
#include "../src/playlist_config.h"
#include "../src/playlist_setops.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

using namespace foo_playlists;

namespace {

int g_failures = 0;
int g_checks = 0;

#define CHECK(expr)                                                                                     \
	do {                                                                                                \
		++g_checks;                                                                                     \
		if (!(expr)) {                                                                                  \
			++g_failures;                                                                               \
			std::fprintf(stderr, "FAIL %s(%d): %s\n", __FILE__, __LINE__, #expr);                       \
		}                                                                                               \
	} while (0)

#define CHECK_EQ(a, b)                                                                                  \
	do {                                                                                                \
		++g_checks;                                                                                     \
		if (!((a) == (b))) {                                                                            \
			++g_failures;                                                                               \
			std::fprintf(stderr, "FAIL %s(%d): %s == %s\n", __FILE__, __LINE__, #a, #b);                \
		}                                                                                               \
	} while (0)

PlaylistGuid make_guid(uint32_t seed) {
	PlaylistGuid g;
	g.data1 = 0x11223344u ^ seed;
	g.data2 = static_cast<uint16_t>(0x5566u + seed);
	g.data3 = static_cast<uint16_t>(0x7788u + seed);
	for (int i = 0; i < 8; ++i) g.data4[i] = static_cast<uint8_t>(0xA0 + i + seed);
	return g;
}

PlaylistConfig make_custom_config() {
	PlaylistConfig cfg;
	cfg.follow_active = true;
	cfg.locked_guid = make_guid(7);
	cfg.locked_name_hint = "Fav\xC3\xB6" "rites \xE2\x99\xAA"; // UTF-8 with 2- and 3-byte sequences

	ColumnSpec a;
	a.title = "Title";
	a.format = "%artist% - %title%";
	a.width_dpi96 = 321;
	a.alignment = ColumnAlignment::Left;
	a.visible = true;
	a.kind = ColumnKind::TitleFormat;
	a.library_id = 11;
	cfg.columns.push_back(a);

	ColumnSpec b;
	b.title = "Playing";
	b.format = "";
	b.width_dpi96 = 28;
	b.alignment = ColumnAlignment::Center;
	b.visible = false;
	b.kind = ColumnKind::PlayingIndicator;
	b.library_id = 22;
	cfg.columns.push_back(b);

	ColumnSpec c;
	c.title = "";
	c.format = "%length%";
	c.width_dpi96 = 60;
	c.alignment = ColumnAlignment::Right;
	c.visible = true;
	c.kind = ColumnKind::TitleFormat;
	c.library_id = 33;
	cfg.columns.push_back(c);

	return cfg;
}

void set_u32(std::vector<uint8_t>& blob, size_t offset, uint32_t v) {
	blob[offset + 0] = static_cast<uint8_t>(v & 0xFF);
	blob[offset + 1] = static_cast<uint8_t>((v >> 8) & 0xFF);
	blob[offset + 2] = static_cast<uint8_t>((v >> 16) & 0xFF);
	blob[offset + 3] = static_cast<uint8_t>((v >> 24) & 0xFF);
}

void append_u8(std::vector<uint8_t>& out, uint8_t v) {
	out.push_back(v);
}

void append_u32(std::vector<uint8_t>& out, uint32_t v) {
	out.push_back(static_cast<uint8_t>(v & 0xFF));
	out.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
	out.push_back(static_cast<uint8_t>((v >> 16) & 0xFF));
	out.push_back(static_cast<uint8_t>((v >> 24) & 0xFF));
}

void append_u16(std::vector<uint8_t>& out, uint16_t v) {
	out.push_back(static_cast<uint8_t>(v & 0xFF));
	out.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
}

void append_string(std::vector<uint8_t>& out, const std::string& s) {
	append_u32(out, static_cast<uint32_t>(s.size()));
	out.insert(out.end(), s.begin(), s.end());
}

std::vector<uint8_t> make_v1_config_blob(const PlaylistConfig& cfg) {
	std::vector<uint8_t> out;
	append_u32(out, 1);
	append_u8(out, cfg.follow_active ? 1 : 0);
	append_u32(out, cfg.locked_guid.data1);
	append_u16(out, cfg.locked_guid.data2);
	append_u16(out, cfg.locked_guid.data3);
	out.insert(out.end(), cfg.locked_guid.data4, cfg.locked_guid.data4 + 8);
	append_string(out, cfg.locked_name_hint);
	append_u32(out, static_cast<uint32_t>(cfg.columns.size()));
	for (const ColumnSpec& col : cfg.columns) {
		append_string(out, col.title);
		append_string(out, col.format);
		append_u32(out, col.width_dpi96);
		append_u8(out, static_cast<uint8_t>(col.alignment));
		append_u8(out, col.visible ? 1 : 0);
		append_u8(out, static_cast<uint8_t>(col.kind));
	}
	return out;
}

IndexMask make_mask(std::initializer_list<size_t> set, size_t size) {
	IndexMask m(size, 0);
	for (size_t i : set) {
		if (i < size) m[i] = 1;
	}
	return m;
}

// ---------------------------------------------------------------------------------------------
// playlist_config
// ---------------------------------------------------------------------------------------------

void test_config_defaults() {
	const PlaylistConfig cfg = make_default_config();
	CHECK(!cfg.follow_active);
	CHECK(cfg.locked_guid.is_null());
	CHECK(cfg.locked_name_hint.empty());
	CHECK_EQ(cfg.columns.size(), size_t{6});
	if (cfg.columns.size() == 6) {
		const auto& c = cfg.columns;
		CHECK_EQ(c[0].title, std::string("Playing"));
		CHECK(c[0].kind == ColumnKind::PlayingIndicator);
		CHECK_EQ(c[0].width_dpi96, uint32_t{28});
		CHECK(c[0].alignment == ColumnAlignment::Center);
		CHECK(c[0].visible);

		CHECK_EQ(c[1].title, std::string("#"));
		CHECK_EQ(c[1].format, std::string("%list_index%"));
		CHECK_EQ(c[1].width_dpi96, uint32_t{40});
		CHECK(c[1].alignment == ColumnAlignment::Right);
		CHECK(c[1].kind == ColumnKind::TitleFormat);

		CHECK_EQ(c[2].title, std::string("Artist"));
		CHECK_EQ(c[2].format, std::string("%artist%"));
		CHECK_EQ(c[2].width_dpi96, uint32_t{160});
		CHECK(c[2].alignment == ColumnAlignment::Left);

		CHECK_EQ(c[3].title, std::string("Title"));
		CHECK_EQ(c[3].format, std::string("%title%"));
		CHECK_EQ(c[3].width_dpi96, uint32_t{220});

		CHECK_EQ(c[4].title, std::string("Album"));
		CHECK_EQ(c[4].format, std::string("%album%"));
		CHECK_EQ(c[4].width_dpi96, uint32_t{180});

		CHECK_EQ(c[5].title, std::string("Duration"));
		CHECK_EQ(c[5].format, std::string("%length%"));
		CHECK_EQ(c[5].width_dpi96, uint32_t{60});
		CHECK(c[5].alignment == ColumnAlignment::Right);

		for (const auto& col : c) CHECK(col.visible);
	}
}

void test_config_visible_column_order() {
	auto make_col = [](const char* title, bool visible) {
		ColumnSpec col;
		col.title = title;
		col.format = "%title%";
		col.visible = visible;
		return col;
	};

	{
		std::vector<ColumnSpec> cols = make_default_columns();
		const std::vector<ColumnSpec> original = cols;
		// Drag Title (visible position 3) to the front.
		CHECK(apply_visible_column_order(cols, {3, 0, 1, 2, 4, 5}));
		CHECK_EQ(cols.size(), size_t{6});
		CHECK_EQ(cols[0].title, std::string("Title"));
		CHECK_EQ(cols[1].title, std::string("Playing"));
		CHECK_EQ(cols[2].title, std::string("#"));
		CHECK_EQ(cols[3].title, std::string("Artist"));
		CHECK_EQ(cols[4].title, std::string("Album"));
		CHECK_EQ(cols[5].title, std::string("Duration"));
		CHECK(cols[0].kind == ColumnKind::TitleFormat);
		CHECK(cols[1].kind == ColumnKind::PlayingIndicator);
		CHECK_EQ(cols[0].format, original[3].format);

		// Drag Playing (now position 1) to the end, then restore the original order.
		CHECK(apply_visible_column_order(cols, {0, 2, 3, 4, 5, 1}));
		CHECK_EQ(cols[5].title, std::string("Playing"));
		CHECK(apply_visible_column_order(cols, {5, 1, 2, 0, 3, 4}));
		CHECK(cols == original);

		// Identity and already-applied orders report no change.
		CHECK(!apply_visible_column_order(cols, {0, 1, 2, 3, 4, 5}));
		CHECK(cols == original);
	}
	{
		// Hidden columns keep their slots while visible columns are permuted around them.
		std::vector<ColumnSpec> cols = {
		    make_col("A", true), make_col("X", false), make_col("B", true), make_col("Y", false), make_col("C", true)};
		CHECK(apply_visible_column_order(cols, {2, 0, 1}));
		CHECK_EQ(cols[0].title, std::string("C"));
		CHECK_EQ(cols[1].title, std::string("X"));
		CHECK_EQ(cols[2].title, std::string("A"));
		CHECK_EQ(cols[3].title, std::string("Y"));
		CHECK_EQ(cols[4].title, std::string("B"));
		CHECK(!cols[1].visible);
		CHECK(!cols[3].visible);
	}
	{
		// Invalid permutations leave the columns untouched.
		std::vector<ColumnSpec> cols = {make_col("A", true), make_col("X", false), make_col("B", true), make_col("C", true)};
		const std::vector<ColumnSpec> original = cols;
		CHECK(!apply_visible_column_order(cols, {0, 1}));      // wrong visible count
		CHECK(!apply_visible_column_order(cols, {0, 1, 3}));   // out of range visible index
		CHECK(!apply_visible_column_order(cols, {0, 0, 2}));   // duplicate visible index
		CHECK(cols == original);

		std::vector<ColumnSpec> allHidden = {make_col("X", false), make_col("Y", false)};
		const std::vector<ColumnSpec> hiddenOriginal = allHidden;
		CHECK(!apply_visible_column_order(allHidden, {}));
		CHECK(allHidden == hiddenOriginal);
	}
}

void test_config_roundtrip() {
	{
		const PlaylistConfig def = make_default_config();
		const auto blob = serialize_config(def);
		CHECK(!blob.empty());
		CHECK(deserialize_config(blob) == def);
	}
	{
		const PlaylistConfig custom = make_custom_config();
		const auto blob = serialize_config(custom);
		const PlaylistConfig back = deserialize_config(blob);
		CHECK(back == custom);
		CHECK(back.follow_active);
		CHECK(back.locked_guid == custom.locked_guid);
		CHECK_EQ(back.locked_name_hint, custom.locked_name_hint);
		CHECK_EQ(back.columns.size(), size_t{3});
	}
	{
		// Null GUID, empty hint and a single column.
		PlaylistConfig cfg;
		cfg.follow_active = false;
		cfg.locked_guid = PlaylistGuid{};
		cfg.locked_name_hint.clear();
		ColumnSpec col;
		col.title = "Only";
		col.format = "%title%";
		col.width_dpi96 = 100;
		col.alignment = ColumnAlignment::Center;
		col.visible = true;
		cfg.columns.push_back(col);
		CHECK(deserialize_config(serialize_config(cfg)) == cfg);
	}
}

void test_config_truncated() {
	const PlaylistConfig custom = make_custom_config();
	const PlaylistConfig def = make_default_config();
	const auto blob = serialize_config(custom);
	// Sanity: full blob parses as custom (not default).
	CHECK(!(deserialize_config(blob) == def));

	for (size_t len = 0; len < blob.size(); ++len) {
		const PlaylistConfig out = deserialize_config(blob.data(), len);
		++g_checks;
		if (!(out == def)) {
			++g_failures;
			std::fprintf(stderr, "FAIL truncated at length %zu did not fall back to defaults\n", len);
		}
	}
	// An empty blob and a null pointer also fall back.
	CHECK(deserialize_config(nullptr, 0) == def);
	CHECK(deserialize_config(nullptr, 16) == def);
	CHECK(deserialize_config(std::vector<uint8_t>{}) == def);
}

void test_config_unknown_version() {
	const PlaylistConfig custom = make_custom_config();
	const PlaylistConfig def = make_default_config();
	const auto blob = serialize_config(custom);

	for (uint32_t ver : {uint32_t{0}, uint32_t{3}, uint32_t{0xFFFFFFFFu}}) {
		auto copy = blob;
		set_u32(copy, 0, ver);
		CHECK(deserialize_config(copy) == def);
	}
}

void test_config_v1_migration() {
	const PlaylistConfig custom = make_custom_config();
	const std::vector<uint8_t> v1 = make_v1_config_blob(custom);

	PlaylistConfig expected = custom;
	for (ColumnSpec& col : expected.columns) col.library_id = 0;

	const PlaylistConfig back = deserialize_config(v1);
	CHECK(back == expected);
	CHECK_EQ(back.columns.size(), size_t{3});
	if (!back.columns.empty()) {
		CHECK_EQ(back.columns[0].library_id, uint32_t{0});
		CHECK_EQ(back.columns[2].library_id, uint32_t{0});
	}

	auto withTrailing = v1;
	withTrailing.push_back(0xAB);
	CHECK(deserialize_config(withTrailing) == expected);

	const PlaylistConfig def = make_default_config();
	for (size_t len = 0; len < v1.size(); ++len) {
		CHECK(deserialize_config(v1.data(), len) == def);
	}
}

void test_config_trailing_bytes() {
	const PlaylistConfig custom = make_custom_config();
	auto blob = serialize_config(custom);
	blob.push_back(0xFF);
	blob.push_back(0x00);
	blob.push_back(0xFE);
	CHECK(deserialize_config(blob) == custom);

	// Trailing bytes that look like the start of another record are still ignored.
	for (int i = 0; i < 32; ++i) blob.push_back(static_cast<uint8_t>(i * 7));
	CHECK(deserialize_config(blob) == custom);
}

void test_config_corrupt() {
	const PlaylistConfig custom = make_custom_config();
	const PlaylistConfig def = make_default_config();
	const auto blob = serialize_config(custom);

	// Layout offsets: version@0(4), follow@4(1), guid@5(16), hintLen@21(4), hint@25, colCount after hint.
	const size_t kFollow = 4;
	const size_t kHintLen = 21;
	const size_t kColCount = kHintLen + 4 + custom.locked_name_hint.size();

	{
		auto b = blob;
		b[kFollow] = 2; // invalid bool
		CHECK(deserialize_config(b) == def);
	}
	{
		auto b = blob;
		set_u32(b, kHintLen, kMaxStringBytes + 1); // over-long string length
		CHECK(deserialize_config(b) == def);
	}
	{
		auto b = blob;
		set_u32(b, kHintLen, 1000000); // longer than remaining input
		CHECK(deserialize_config(b) == def);
	}
	{
		auto b = blob;
		set_u32(b, kColCount, 0); // no columns
		CHECK(deserialize_config(b) == def);
	}
	{
		auto b = blob;
		set_u32(b, kColCount, kMaxColumns + 1); // too many columns
		CHECK(deserialize_config(b) == def);
	}
	{
		auto b = blob;
		set_u32(b, kColCount, 0xFFFFFFFFu);
		CHECK(deserialize_config(b) == def);
	}
	{
		// Invalid UTF-8 in the name hint.
		auto b = blob;
		b[25] = 0xFF;
		CHECK(deserialize_config(b) == def);
	}
	{
		// Embedded NUL in the name hint.
		auto b = blob;
		b[25] = 0x00;
		CHECK(deserialize_config(b) == def);
	}
	{
		// Column 0 layout: colCount@kColCount, titleLen, title, fmtLen, fmt, width, align, visible, kind.
		auto b = blob;
		const size_t alignOffset = kColCount + 4 + 4 + custom.columns[0].title.size() + 4 + custom.columns[0].format.size() + 4;
		CHECK(alignOffset + 2 < b.size());
		b[alignOffset] = 3; // alignment out of range
		CHECK(deserialize_config(b) == def);
		b = blob;
		b[alignOffset + 1] = 2; // visible out of range
		CHECK(deserialize_config(b) == def);
		b = blob;
		b[alignOffset + 2] = 9; // kind out of range
		CHECK(deserialize_config(b) == def);
	}
	{
		// Every single-byte flip inside the first 50 bytes either keeps a valid config or falls back to defaults
		// (never crashes / never reads out of bounds).
		for (size_t i = 0; i < 50 && i < blob.size(); ++i) {
			auto b = blob;
			b[i] ^= 0x5A;
			const PlaylistConfig out = deserialize_config(b);
			CHECK(out.columns.size() >= 1);
			CHECK(out.columns.size() <= 8);
		}
	}
}

void test_config_width_clamp_and_utf8() {
	CHECK_EQ(clamp_column_width(0), kMinColumnWidth);
	CHECK_EQ(clamp_column_width(kMinColumnWidth - 1), kMinColumnWidth);
	CHECK_EQ(clamp_column_width(kMinColumnWidth), kMinColumnWidth);
	CHECK_EQ(clamp_column_width(123), uint32_t{123});
	CHECK_EQ(clamp_column_width(kMaxColumnWidth), kMaxColumnWidth);
	CHECK_EQ(clamp_column_width(kMaxColumnWidth + 1), kMaxColumnWidth);
	CHECK_EQ(clamp_column_width(0xFFFFFFFFu), kMaxColumnWidth);

	PlaylistConfig cfg = make_custom_config();
	cfg.columns[0].width_dpi96 = 0;
	cfg.columns[2].width_dpi96 = 99999;
	const PlaylistConfig back = deserialize_config(serialize_config(cfg));
	CHECK_EQ(back.columns[0].width_dpi96, kMinColumnWidth);
	CHECK_EQ(back.columns[2].width_dpi96, kMaxColumnWidth);

	// Widths encoded in the blob are clamped on read as well.
	auto blob = serialize_config(make_custom_config());
	// Find the width field of column 0: colCount, titleLen, title, fmtLen, format, then width.
	const PlaylistConfig ref = make_custom_config();
	const size_t colCountOffset = 21 + 4 + ref.locked_name_hint.size();
	const size_t widthOffset = colCountOffset + 4 + 4 + ref.columns[0].title.size() + 4 + ref.columns[0].format.size();
	set_u32(blob, widthOffset, 1);
	const PlaylistConfig clamped = deserialize_config(blob);
	CHECK_EQ(clamped.columns[0].width_dpi96, kMinColumnWidth);

	// truncate_utf8 never cuts a multi-byte sequence.
	const std::string two = "a\xC3\xB6"; // 'a' + 2-byte
	CHECK_EQ(truncate_utf8(two, 3), two);
	CHECK_EQ(truncate_utf8(two, 2), std::string("a"));
	CHECK_EQ(truncate_utf8(two, 1), std::string("a"));
	CHECK_EQ(truncate_utf8(two, 0), std::string());
	const std::string three = "\xE2\x99\xAA"; // 3-byte note
	CHECK_EQ(truncate_utf8(three, 3), three);
	CHECK_EQ(truncate_utf8(three, 2), std::string());
	CHECK_EQ(truncate_utf8(three, 1), std::string());
}

// ---------------------------------------------------------------------------------------------
// column_library
// ---------------------------------------------------------------------------------------------

void test_column_library_defaults() {
	const ColumnLibrary lib = make_default_column_library();
	CHECK_EQ(lib.entries.size(), size_t{6});
	CHECK(find_library_entry(lib, 0) == nullptr);

	uint32_t maxId = 0;
	for (size_t i = 0; i < lib.entries.size(); ++i) {
		CHECK(lib.entries[i].id != 0);
		CHECK(lib.entries[i].is_default);
		if (lib.entries[i].id > maxId) maxId = lib.entries[i].id;
		for (size_t j = i + 1; j < lib.entries.size(); ++j) {
			CHECK(lib.entries[i].id != lib.entries[j].id);
		}
	}
	CHECK(lib.next_id > maxId);

	for (const ColumnSpec& spec : make_default_columns()) {
		const ColumnLibraryEntry* entry = find_matching_library_entry(lib, spec);
		CHECK(entry != nullptr);
		if (entry != nullptr) {
			CHECK_EQ(entry->title, spec.title);
			CHECK_EQ(entry->format, spec.format);
			CHECK_EQ(entry->width_dpi96, spec.width_dpi96);
			CHECK(entry->alignment == spec.alignment);
			CHECK(entry->kind == spec.kind);
		}
	}
}

void test_column_library_serialize() {
	ColumnLibrary lib;
	lib.entries.push_back(
	    ColumnLibraryEntry{1, "Artist", "%artist%", 160, ColumnAlignment::Left, ColumnKind::TitleFormat, true});
	lib.entries.push_back(
	    ColumnLibraryEntry{7, "Playing", "", 28, ColumnAlignment::Center, ColumnKind::PlayingIndicator, false});
	lib.next_id = 8;

	const std::vector<uint8_t> blob = serialize_column_library(lib);
	CHECK(!blob.empty());
	CHECK(deserialize_column_library(blob) == lib);

	const ColumnLibrary def = make_default_column_library();
	CHECK(deserialize_column_library(nullptr, 0) == def);
	CHECK(deserialize_column_library(std::vector<uint8_t>{}) == def);

	// Every proper prefix is truncated and falls back to defaults.
	for (size_t len = 0; len < blob.size(); ++len) {
		CHECK(deserialize_column_library(blob.data(), len) == def);
	}

	auto withTrailing = blob;
	withTrailing.push_back(0xFF);
	withTrailing.push_back(0x00);
	CHECK(deserialize_column_library(withTrailing) == lib);

	{
		auto b = blob;
		set_u32(b, 0, 99); // unknown version
		CHECK(deserialize_column_library(b) == def);
	}
	{
		auto b = blob;
		set_u32(b, 8, kMaxLibraryColumns + 1); // too many entries
		CHECK(deserialize_column_library(b) == def);
	}
	const size_t widthOffset =
	    12 + 4 + 4 + std::string("Artist").size() + 4 + std::string("%artist%").size();
	const size_t secondIdOffset = widthOffset + 4 + 1 + 1 + 1;
	{
		// Duplicate entry id is rejected.
		auto b = blob;
		set_u32(b, secondIdOffset, 1);
		CHECK(deserialize_column_library(b) == def);
	}
	{
		// Width is clamped, enum values are validated.
		auto b = blob;
		set_u32(b, widthOffset, 1);
		const ColumnLibrary clamped = deserialize_column_library(b);
		CHECK_EQ(clamped.entries.size(), size_t{2});
		if (!clamped.entries.empty()) CHECK_EQ(clamped.entries[0].width_dpi96, kMinColumnWidth);

		b = blob;
		b[widthOffset + 4] = 3; // alignment out of range
		CHECK(deserialize_column_library(b) == def);
		b = blob;
		b[widthOffset + 5] = 2; // kind out of range
		CHECK(deserialize_column_library(b) == def);
		b = blob;
		b[widthOffset + 6] = 2; // default flag out of range
		CHECK(deserialize_column_library(b) == def);
	}

	// Version 1 blobs lack the default flag; built-in default definitions become default columns.
	std::vector<uint8_t> v1;
	append_u32(v1, 1);
	append_u32(v1, 3);
	append_u32(v1, 2);
	append_u32(v1, 1);
	append_string(v1, "Artist");
	append_string(v1, "%artist%");
	append_u32(v1, 160);
	append_u8(v1, static_cast<uint8_t>(ColumnAlignment::Left));
	append_u8(v1, static_cast<uint8_t>(ColumnKind::TitleFormat));
	append_u32(v1, 2);
	append_string(v1, "Rating");
	append_string(v1, "%rating%");
	append_u32(v1, 50);
	append_u8(v1, static_cast<uint8_t>(ColumnAlignment::Right));
	append_u8(v1, static_cast<uint8_t>(ColumnKind::TitleFormat));
	const ColumnLibrary migrated = deserialize_column_library(v1);
	CHECK_EQ(migrated.entries.size(), size_t{2});
	if (migrated.entries.size() == 2) {
		CHECK(migrated.entries[0].is_default);
		CHECK(!migrated.entries[1].is_default);
		CHECK_EQ(migrated.entries[1].title, std::string("Rating"));
	}
}

void test_column_library_link_and_sync() {
	ColumnLibrary lib = make_default_column_library();
	std::vector<ColumnSpec> cols = make_default_columns();

	ColumnSpec custom;
	custom.title = "Rating";
	custom.format = "%rating%";
	custom.width_dpi96 = 50;
	custom.alignment = ColumnAlignment::Right;
	custom.kind = ColumnKind::TitleFormat;
	cols.push_back(custom);

	link_columns_to_library(lib, cols);
	CHECK_EQ(lib.entries.size(), size_t{7});
	for (const ColumnSpec& col : cols) CHECK(col.library_id != 0);

	const ColumnLibrary linkedOnce = lib;
	link_columns_to_library(lib, cols);
	CHECK(lib == linkedOnce); // linking is idempotent and does not duplicate defaults

	const uint32_t customId = cols.back().library_id;
	cols.back().title = "Score";
	cols.back().width_dpi96 = 77;
	sync_library_from_columns(lib, cols);
	const ColumnLibraryEntry* customEntry = find_library_entry(lib, customId);
	CHECK(customEntry != nullptr);
	if (customEntry != nullptr) {
		CHECK_EQ(customEntry->title, std::string("Score"));
		CHECK_EQ(customEntry->width_dpi96, uint32_t{77});
		CHECK(customEntry->alignment == ColumnAlignment::Right);
	}

	ColumnSpec extra;
	extra.title = "Year";
	extra.format = "%date%";
	cols.push_back(extra);
	sync_library_from_columns(lib, cols);
	CHECK(cols.back().library_id != 0);
	CHECK(find_library_entry(lib, cols.back().library_id) != nullptr);
	CHECK_EQ(lib.entries.size(), size_t{8});

	// At capacity new columns stay unlinked instead of growing the library past the limit.
	ColumnLibrary full;
	for (uint32_t i = 0; i < kMaxLibraryColumns; ++i) {
		ColumnSpec col;
		col.title = "Col " + std::to_string(i);
		col.format = "%title%";
		CHECK(add_library_entry(full, col) != 0);
	}
	CHECK_EQ(full.entries.size(), size_t{kMaxLibraryColumns});
	CHECK_EQ(add_library_entry(full, extra), uint32_t{0});

	std::vector<ColumnSpec> overflow = {extra};
	sync_library_from_columns(full, overflow);
	CHECK_EQ(overflow[0].library_id, uint32_t{0});
	CHECK_EQ(full.entries.size(), size_t{kMaxLibraryColumns});
}

void test_column_library_default_columns() {
	const ColumnLibrary defaults = make_default_column_library();
	const std::vector<ColumnSpec> builtIn = make_default_columns();
	const std::vector<ColumnSpec> fromDefaults = make_default_columns_from_library(defaults);
	CHECK_EQ(fromDefaults.size(), builtIn.size());
	for (size_t i = 0; i < fromDefaults.size() && i < builtIn.size(); ++i) {
		CHECK_EQ(fromDefaults[i].title, builtIn[i].title);
		CHECK_EQ(fromDefaults[i].format, builtIn[i].format);
		CHECK_EQ(fromDefaults[i].width_dpi96, builtIn[i].width_dpi96);
		CHECK(fromDefaults[i].alignment == builtIn[i].alignment);
		CHECK(fromDefaults[i].kind == builtIn[i].kind);
		CHECK(fromDefaults[i].visible);
		CHECK(fromDefaults[i].library_id == defaults.entries[i].id);
	}

	ColumnLibrary lib = defaults;
	ColumnLibraryEntry* artist = nullptr;
	for (ColumnLibraryEntry& entry : lib.entries) {
		if (entry.title == "Artist") artist = &entry;
	}
	CHECK(artist != nullptr);
	if (artist != nullptr) artist->is_default = false;

	ColumnSpec rating;
	rating.title = "Rating";
	rating.format = "%rating%";
	rating.width_dpi96 = 50;
	rating.alignment = ColumnAlignment::Right;
	rating.kind = ColumnKind::TitleFormat;
	const uint32_t ratingId = add_library_entry(lib, rating);
	CHECK(ratingId != 0);
	ColumnLibraryEntry* ratingEntry = find_library_entry(lib, ratingId);
	CHECK(ratingEntry != nullptr);
	if (ratingEntry != nullptr) ratingEntry->is_default = true;

	const std::vector<ColumnSpec> custom = make_default_columns_from_library(lib);
	CHECK_EQ(custom.size(), size_t{6});
	for (const ColumnSpec& col : custom) CHECK(col.title != "Artist");
	CHECK_EQ(custom.back().title, std::string("Rating"));
	CHECK(custom.back().library_id == ratingId);
	CHECK_EQ(custom.back().width_dpi96, uint32_t{50});
	CHECK(custom.back().alignment == ColumnAlignment::Right);

	for (ColumnLibraryEntry& entry : lib.entries) entry.is_default = false;
	const std::vector<ColumnSpec> fallback = make_default_columns_from_library(lib);
	CHECK_EQ(fallback.size(), builtIn.size());
}

// ---------------------------------------------------------------------------------------------
// playlist_binding
// ---------------------------------------------------------------------------------------------

void test_binding_lock_and_initial_state() {
	PlaylistBinding b;
	CHECK(!b.has_playlist());
	CHECK(!b.is_missing());
	CHECK(!b.follow_active());

	const PlaylistGuid g = make_guid(1);
	b.lock_to(g, "Favorites", 2);
	CHECK(b.has_playlist());
	CHECK(!b.is_missing());
	CHECK_EQ(b.playlist_index(), size_t{2});
	CHECK(b.locked_guid() == g);
	CHECK_EQ(b.name_hint(), std::string("Favorites"));

	PlaylistBinding b2(g, "Other", 0);
	CHECK_EQ(b2.playlist_index(), size_t{0});
	CHECK(b2.locked_guid() == g);
	CHECK_EQ(b2.name_hint(), std::string("Other"));
}

void test_binding_playlist_created() {
	PlaylistBinding b(make_guid(2), "Locked", 2);
	// Insert after the locked playlist: index unchanged.
	b.on_playlist_created(5);
	CHECK_EQ(b.playlist_index(), size_t{2});
	b.on_playlist_created(3);
	CHECK_EQ(b.playlist_index(), size_t{2});
	// Insert at the locked position (before it): shifts up.
	b.on_playlist_created(2);
	CHECK_EQ(b.playlist_index(), size_t{3});
	// Insert at the very front: shifts up again.
	b.on_playlist_created(0);
	CHECK_EQ(b.playlist_index(), size_t{4});
	// Insert directly after: unchanged.
	b.on_playlist_created(5);
	CHECK_EQ(b.playlist_index(), size_t{4});
	CHECK(!b.is_missing());

	// Missing locks ignore playlist creation (GUID is re-checked by the caller via try_restore).
	PlaylistBinding m(make_guid(3), "Gone", kInvalidIndex);
	CHECK(m.is_missing());
	m.on_playlist_created(0);
	CHECK(m.playlist_index() == kInvalidIndex);
	CHECK(m.is_missing());
}

void test_binding_reorder() {
	// order[newPos] = oldPos
	PlaylistBinding b(make_guid(4), "Locked", 1);
	const size_t order1[] = {2, 0, 1}; // old1 -> new2
	b.on_playlists_reordered(order1, 3);
	CHECK_EQ(b.playlist_index(), size_t{2});

	const size_t order2[] = {0, 1, 2}; // identity
	b.on_playlists_reordered(order2, 3);
	CHECK_EQ(b.playlist_index(), size_t{2});

	const size_t order3[] = {2, 1, 0}; // old2 -> new0
	b.on_playlists_reordered(order3, 3);
	CHECK_EQ(b.playlist_index(), size_t{0});

	// Playlist vanished from the permutation -> missing, GUID and hint preserved.
	const size_t order4[] = {0}; // count shrunk to 1, old0 stays
	b.on_playlists_reordered(order4, 1);
	CHECK_EQ(b.playlist_index(), size_t{0});

	const size_t order5[] = {1, 2}; // old0 no longer present
	b.on_playlists_reordered(order5, 2);
	CHECK(b.playlist_index() == kInvalidIndex);
	CHECK(b.is_missing());
	CHECK(b.locked_guid() == make_guid(4));
	CHECK_EQ(b.name_hint(), std::string("Locked"));

	// Missing binding ignores reorder.
	b.on_playlists_reordered(order5, 2);
	CHECK(b.playlist_index() == kInvalidIndex);
}

void test_binding_remove() {
	// Remove playlists before the locked one.
	{
		PlaylistBinding b(make_guid(5), "Locked", 3);
		b.on_playlists_removing(make_mask({0, 1}, 5), 5, 3);
		CHECK_EQ(b.playlist_index(), size_t{1});
		CHECK(!b.is_missing());
		// Remove after the locked one: unchanged.
		b.on_playlists_removing(make_mask({2}, 3), 3, 2);
		CHECK_EQ(b.playlist_index(), size_t{1});
		// Empty mask: unchanged.
		b.on_playlists_removing(make_mask({}, 2), 2, 2);
		CHECK_EQ(b.playlist_index(), size_t{1});
	}
	// Remove the locked playlist itself.
	{
		PlaylistBinding b(make_guid(6), "Favorites", 2);
		b.on_playlists_removing(make_mask({2}, 5), 5, 4);
		CHECK(b.playlist_index() == kInvalidIndex);
		CHECK(b.is_missing());
		CHECK(b.locked_guid() == make_guid(6));
		CHECK_EQ(b.name_hint(), std::string("Favorites"));
		// Subsequent removals and creations keep it missing.
		b.on_playlists_removing(make_mask({0}, 4), 4, 3);
		CHECK(b.playlist_index() == kInvalidIndex);
		CHECK(b.is_missing());
		b.on_playlist_created(1);
		CHECK(b.playlist_index() == kInvalidIndex);
		b.on_playlist_renamed(1, "Something Else");
		CHECK_EQ(b.name_hint(), std::string("Favorites"));
	}
	// Remove both another playlist and the locked one: still missing.
	{
		PlaylistBinding b(make_guid(7), "Locked", 2);
		b.on_playlists_removing(make_mask({1, 2}, 4), 4, 2);
		CHECK(b.playlist_index() == kInvalidIndex);
		CHECK(b.is_missing());
	}
	// Removing an unrelated playlist does not resurrect or change a missing binding.
	{
		PlaylistBinding b(make_guid(8), "Gone", kInvalidIndex);
		b.on_playlists_removing(make_mask({0}, 3), 3, 2);
		CHECK(b.playlist_index() == kInvalidIndex);
	}
}

void test_binding_rename_and_restore() {
	PlaylistBinding b(make_guid(9), "Favorites", 2);

	// Rename of another playlist does not touch the hint.
	b.on_playlist_renamed(1, "Other");
	CHECK_EQ(b.name_hint(), std::string("Favorites"));
	// Rename of the locked playlist updates the hint.
	b.on_playlist_renamed(2, "Best Of");
	CHECK_EQ(b.name_hint(), std::string("Best Of"));
	CHECK_EQ(b.playlist_index(), size_t{2});

	// Rename while the lock is missing does not touch the hint (no live playlist).
	b.on_playlists_removing(make_mask({2}, 4), 4, 3);
	CHECK(b.is_missing());
	b.on_playlist_renamed(2, "Unrelated");
	CHECK_EQ(b.name_hint(), std::string("Best Of"));

	// Restore: a playlist with the same GUID appears again.
	CHECK(!b.try_restore(make_guid(99), "Wrong", 1)); // wrong GUID
	CHECK(b.is_missing());
	CHECK(b.try_restore(make_guid(9), "Best Of", 3));
	CHECK(!b.is_missing());
	CHECK_EQ(b.playlist_index(), size_t{3});
	CHECK_EQ(b.name_hint(), std::string("Best Of"));

	// try_restore does nothing while a live playlist is bound.
	CHECK(!b.try_restore(make_guid(9), "Best Of", 0));
	CHECK_EQ(b.playlist_index(), size_t{3});

	// Restored lock follows later reorder/remove events normally.
	const size_t order[] = {1, 2, 3, 0}; // old3 -> new2
	b.on_playlists_reordered(order, 4);
	CHECK_EQ(b.playlist_index(), size_t{2});
	// Restore with an updated name replaces the hint.
	b.on_playlists_removing(make_mask({2}, 4), 4, 3);
	CHECK(b.is_missing());
	CHECK(b.try_restore(make_guid(9), "Renamed In Recycler", 0));
	CHECK_EQ(b.name_hint(), std::string("Renamed In Recycler"));
	CHECK_EQ(b.playlist_index(), size_t{0});
}

void test_binding_follow_active() {
	PlaylistBinding b(make_guid(10), "Locked", 3);

	b.enable_follow(1);
	CHECK(b.follow_active());
	CHECK_EQ(b.playlist_index(), size_t{1});
	CHECK(b.has_playlist());
	CHECK(!b.is_missing());
	// Stored lock info is kept while following.
	CHECK(b.locked_guid() == make_guid(10));
	CHECK_EQ(b.name_hint(), std::string("Locked"));

	// Active playlist changes are followed.
	b.on_active_playlist_changed(4);
	CHECK_EQ(b.playlist_index(), size_t{4});
	// Playlist creation before the active playlist shifts the followed index.
	b.on_playlist_created(0);
	CHECK_EQ(b.playlist_index(), size_t{5});
	b.on_playlist_created(6);
	CHECK_EQ(b.playlist_index(), size_t{5});
	// Rename while following does not overwrite the stored hint.
	b.on_playlist_renamed(5, "Active Renamed");
	CHECK_EQ(b.name_hint(), std::string("Locked"));
	// Removal of the followed (active) playlist -> missing state is NOT reported while following.
	b.on_playlists_removing(make_mask({5}, 7), 7, 6);
	CHECK(b.playlist_index() == kInvalidIndex);
	CHECK(!b.is_missing());
	// A new active playlist is picked up.
	b.on_active_playlist_changed(2);
	CHECK_EQ(b.playlist_index(), size_t{2});

	// Leaving follow mode freezes the currently followed playlist.
	b.disable_follow(make_guid(42), "Active Playlist", 2);
	CHECK(!b.follow_active());
	CHECK_EQ(b.playlist_index(), size_t{2});
	CHECK(b.locked_guid() == make_guid(42));
	CHECK_EQ(b.name_hint(), std::string("Active Playlist"));
	// Now active playlist changes are ignored.
	b.on_active_playlist_changed(0);
	CHECK_EQ(b.playlist_index(), size_t{2});
	// and rename updates the frozen hint.
	b.on_playlist_renamed(2, "Frozen");
	CHECK_EQ(b.name_hint(), std::string("Frozen"));

	// set_follow_active(true, ...) enters follow mode at the given active index.
	b.set_follow_active(true, make_guid(42), "Active Playlist", 5);
	CHECK(b.follow_active());
	CHECK_EQ(b.playlist_index(), size_t{5});
	// set_follow_active(false, ...) locks to the supplied active playlist.
	b.set_follow_active(false, make_guid(43), "Now Locked", 5);
	CHECK(!b.follow_active());
	CHECK(b.locked_guid() == make_guid(43));
	CHECK_EQ(b.name_hint(), std::string("Now Locked"));
	CHECK_EQ(b.playlist_index(), size_t{5});
	// Follow mode ignores try_restore (it has no meaningful missing state).
	b.enable_follow(0);
	CHECK(!b.try_restore(make_guid(43), "Now Locked", 1));
}

// ---------------------------------------------------------------------------------------------
// FormatCache
// ---------------------------------------------------------------------------------------------

void fill_cache(FormatCache& cache, size_t rows, size_t cols) {
	for (size_t r = 0; r < rows; ++r) {
		for (size_t c = 0; c < cols; ++c) {
			cache.put(r, c, "r" + std::to_string(r) + "c" + std::to_string(c));
		}
	}
}

bool has_row(const FormatCache& cache, size_t row, size_t cols) {
	for (size_t c = 0; c < cols; ++c) {
		if (cache.find(row, c) == nullptr) return false;
	}
	return true;
}

void test_cache_add() {
	// Insert in the middle: rows before start survive, rows at/after start are dropped.
	{
		FormatCache cache;
		fill_cache(cache, 5, 2);
		CHECK_EQ(cache.size(), size_t{10});
		cache.on_items_added(2, 2);
		CHECK_EQ(cache.size(), size_t{4});
		CHECK(has_row(cache, 0, 2));
		CHECK(has_row(cache, 1, 2));
		for (size_t r = 2; r < 5; ++r) CHECK(!has_row(cache, r, 2));
		CHECK(cache.find(0, 0) != nullptr);
		CHECK_EQ(*cache.find(1, 1), std::string("r1c1"));
	}
	// Insert at the very front: everything is dropped.
	{
		FormatCache cache;
		fill_cache(cache, 3, 1);
		cache.on_items_added(0, 1);
		CHECK(cache.empty());
	}
	// Insert at the end: all existing rows keep their cells.
	{
		FormatCache cache;
		fill_cache(cache, 3, 2);
		cache.on_items_added(3, 4);
		CHECK_EQ(cache.size(), size_t{6});
		for (size_t r = 0; r < 3; ++r) CHECK(has_row(cache, r, 2));
	}
}

void test_cache_remove() {
	// Remove from the middle: rows before the first removed index survive, everything from there on is dropped.
	{
		FormatCache cache;
		fill_cache(cache, 5, 2);
		cache.on_items_removed(make_mask({2}, 5), 5, 4);
		CHECK_EQ(cache.size(), size_t{4});
		CHECK(has_row(cache, 0, 2));
		CHECK(has_row(cache, 1, 2));
		for (size_t r = 2; r < 5; ++r) CHECK(!has_row(cache, r, 2));
		CHECK_EQ(*cache.find(1, 0), std::string("r1c0"));
	}
	// Remove only the tail item: earlier rows survive, the removed row is gone.
	{
		FormatCache cache;
		fill_cache(cache, 4, 2);
		cache.on_items_removed(make_mask({3}, 4), 4, 3);
		CHECK_EQ(cache.size(), size_t{6});
		for (size_t r = 0; r < 3; ++r) CHECK(has_row(cache, r, 2));
		CHECK(!has_row(cache, 3, 2));
	}
	// Remove a block in the middle: only rows before the block survive.
	{
		FormatCache cache;
		fill_cache(cache, 6, 1);
		cache.on_items_removed(make_mask({1, 2, 3}, 6), 6, 3);
		CHECK_EQ(cache.size(), size_t{1});
		CHECK(cache.find(0, 0) != nullptr);
		CHECK(cache.find(1, 0) == nullptr);
	}
	// Empty mask: cache untouched.
	{
		FormatCache cache;
		fill_cache(cache, 3, 2);
		cache.on_items_removed(make_mask({}, 3), 3, 3);
		CHECK_EQ(cache.size(), size_t{6});
	}
}

void test_cache_reorder() {
	// Reversal moves every row: everything is dropped.
	{
		FormatCache cache;
		fill_cache(cache, 4, 2);
		const size_t order[] = {3, 2, 1, 0};
		cache.on_items_reordered(order, 4);
		CHECK(cache.empty());
	}
	// Swapping the last two rows: the rows that stayed in place keep their cells.
	{
		FormatCache cache;
		fill_cache(cache, 4, 2);
		const size_t order[] = {0, 1, 3, 2};
		cache.on_items_reordered(order, 4);
		CHECK_EQ(cache.size(), size_t{4});
		CHECK(has_row(cache, 0, 2));
		CHECK(has_row(cache, 1, 2));
		CHECK(!has_row(cache, 2, 2));
		CHECK(!has_row(cache, 3, 2));
		CHECK_EQ(*cache.find(1, 1), std::string("r1c1"));
	}
	// Identity permutation: nothing changes.
	{
		FormatCache cache;
		fill_cache(cache, 3, 2);
		const size_t order[] = {0, 1, 2};
		cache.on_items_reordered(order, 3);
		CHECK_EQ(cache.size(), size_t{6});
		for (size_t r = 0; r < 3; ++r) CHECK(has_row(cache, r, 2));
	}
	// Moving the first row to the end shifts rows 1..3, which therefore become invalid; only the
	// old first row lands at index 3 (its position changed too), so everything from the first moved row on is dropped.
	{
		FormatCache cache;
		fill_cache(cache, 4, 1);
		const size_t order[] = {1, 2, 3, 0};
		cache.on_items_reordered(order, 4);
		// Rows 1..3 moved down to 0..2, old row 0 moved to 3: all four positions changed owners.
		CHECK(cache.empty());
	}
	// Tail rows beyond the new count are dropped even if they look stationary.
	{
		FormatCache cache;
		fill_cache(cache, 5, 1);
		const size_t order[] = {0, 1, 2};
		cache.on_items_reordered(order, 3);
		CHECK_EQ(cache.size(), size_t{3});
		CHECK(has_row(cache, 0, 1));
		CHECK(has_row(cache, 1, 1));
		CHECK(has_row(cache, 2, 1));
		CHECK(cache.find(3, 0) == nullptr);
		CHECK(cache.find(4, 0) == nullptr);
	}
}

void test_cache_replace_and_modified() {
	// Replace: only the replaced rows (all of their columns) are dropped.
	{
		FormatCache cache;
		fill_cache(cache, 5, 3);
		cache.on_items_replaced(make_mask({1, 3}, 5), 5);
		CHECK_EQ(cache.size(), size_t{9});
		CHECK(has_row(cache, 0, 3));
		CHECK(!has_row(cache, 1, 3));
		CHECK(has_row(cache, 2, 3));
		CHECK(!has_row(cache, 3, 3));
		CHECK(has_row(cache, 4, 3));
		CHECK(cache.find(1, 0) == nullptr);
		CHECK(cache.find(1, 2) == nullptr);
	}
	// Modified: same behaviour for the affected mask.
	{
		FormatCache cache;
		fill_cache(cache, 4, 2);
		cache.on_items_modified(make_mask({0}, 4), 4);
		CHECK_EQ(cache.size(), size_t{6});
		CHECK(!has_row(cache, 0, 2));
		for (size_t r = 1; r < 4; ++r) CHECK(has_row(cache, r, 2));
	}
	// Empty replace mask: nothing dropped.
	{
		FormatCache cache;
		fill_cache(cache, 3, 2);
		cache.on_items_replaced(make_mask({}, 3), 3);
		CHECK_EQ(cache.size(), size_t{6});
	}
}

void test_cache_misc() {
	FormatCache cache;
	fill_cache(cache, 6, 1);
	cache.invalidate_range(2, 4);
	CHECK_EQ(cache.size(), size_t{4});
	CHECK(cache.find(0, 0) != nullptr);
	CHECK(cache.find(1, 0) != nullptr);
	CHECK(cache.find(2, 0) == nullptr);
	CHECK(cache.find(3, 0) == nullptr);
	CHECK(cache.find(4, 0) != nullptr);
	CHECK(cache.find(5, 0) != nullptr);

	cache.invalidate_range(4, kInvalidIndex);
	CHECK_EQ(cache.size(), size_t{2});

	cache.invalidate_item(0);
	CHECK_EQ(cache.size(), size_t{1});
	CHECK(cache.find(0, 0) == nullptr);
	CHECK(cache.find(1, 0) != nullptr);

	cache.put(10, 3, "ten");
	CHECK(cache.find(10, 3) != nullptr);
	CHECK(cache.find(10, 4) == nullptr);
	CHECK(cache.find(3, 10) == nullptr);

	cache.clear();
	CHECK(cache.empty());
}

void test_drop_move_order() {
	// order[newPosition] = oldPosition, insert_index in original coordinates.
	CHECK(compute_drop_move_order(5, {1, 3}, 3) == (std::vector<size_t>{0, 2, 1, 3, 4}));
	CHECK(compute_drop_move_order(5, {1, 3}, 0) == (std::vector<size_t>{1, 3, 0, 2, 4}));
	CHECK(compute_drop_move_order(5, {1, 3}, 5) == (std::vector<size_t>{0, 2, 4, 1, 3}));
	// Insert index is clamped past the end.
	CHECK(compute_drop_move_order(5, {1, 3}, 99) == (std::vector<size_t>{0, 2, 4, 1, 3}));

	// Dropping a contiguous block right where it already is yields no change.
	CHECK(compute_drop_move_order(5, {1, 2}, 3).empty());
	CHECK(compute_drop_move_order(5, {1, 2}, 1).empty());
	// Moving a contiguous block down past one item.
	CHECK(compute_drop_move_order(5, {1, 2}, 4) == (std::vector<size_t>{0, 3, 1, 2, 4}));
	// Moving a contiguous block up before an earlier item.
	CHECK(compute_drop_move_order(5, {2, 3}, 1) == (std::vector<size_t>{0, 2, 3, 1, 4}));

	// Duplicate and out-of-range indices collapse/ignore; all-selected and empty selections are no-ops.
	CHECK(compute_drop_move_order(4, {1, 1, 99}, 0) == (std::vector<size_t>{1, 0, 2, 3}));
	CHECK(compute_drop_move_order(3, {0, 1, 2}, 0).empty());
	CHECK(compute_drop_move_order(3, {}, 0).empty());
	CHECK(compute_drop_move_order(0, {0}, 0).empty());
	CHECK(compute_drop_move_order(4, {1}, kInvalidIndex).empty());
}

void test_setops_basic() {
	const std::vector<std::string> a = {"C:\\music\\a.flac", "C:\\music\\b.flac", "C:\\music\\c.flac"};
	const std::vector<std::string> b = {"C:\\music\\b.flac", "C:\\music\\c.flac", "C:\\music\\d.flac"};

	const std::vector<SetOpPick> uni = compute_set_operation(SetOperation::Union, a, b);
	CHECK(uni == (std::vector<SetOpPick>{{false, 0}, {false, 1}, {false, 2}, {true, 2}}));

	const std::vector<SetOpPick> inter = compute_set_operation(SetOperation::Intersection, a, b);
	CHECK(inter == (std::vector<SetOpPick>{{false, 1}, {false, 2}}));

	const std::vector<SetOpPick> diff = compute_set_operation(SetOperation::Difference, a, b);
	CHECK(diff == (std::vector<SetOpPick>{{false, 0}}));

	const std::vector<SetOpPick> sym = compute_set_operation(SetOperation::SymmetricDifference, a, b);
	CHECK(sym == (std::vector<SetOpPick>{{false, 0}, {true, 2}}));
}

void test_setops_case_and_order() {
	// Path comparison is ASCII case-insensitive; B-only elements are appended in B order.
	const std::vector<std::string> a = {"C:\\Music\\One.flac", "C:\\Music\\Two.flac"};
	const std::vector<std::string> b = {"c:\\music\\TWO.flac", "c:\\music\\three.flac", "c:\\music\\FOUR.flac"};

	const std::vector<SetOpPick> inter = compute_set_operation(SetOperation::Intersection, a, b);
	CHECK(inter == (std::vector<SetOpPick>{{false, 1}}));

	const std::vector<SetOpPick> diff = compute_set_operation(SetOperation::Difference, a, b);
	CHECK(diff == (std::vector<SetOpPick>{{false, 0}}));

	const std::vector<SetOpPick> uni = compute_set_operation(SetOperation::Union, a, b);
	CHECK(uni == (std::vector<SetOpPick>{{false, 0}, {false, 1}, {true, 1}, {true, 2}}));

	const std::vector<SetOpPick> sym = compute_set_operation(SetOperation::SymmetricDifference, a, b);
	CHECK(sym == (std::vector<SetOpPick>{{false, 0}, {true, 1}, {true, 2}}));

	CHECK_EQ(make_track_key("C:\\Music\\AB.flac"), std::string("c:\\music\\ab.flac"));
	// Non-ASCII bytes are left untouched.
	CHECK_EQ(make_track_key("C:\\M\xC3\x9Csic\\x.flac"), std::string("c:\\m\xC3\x9Csic\\x.flac"));
}

void test_setops_duplicates_and_empty() {
	// Duplicates inside one playlist collapse to the first occurrence.
	const std::vector<std::string> a = {"x", "y", "x", "z"};
	const std::vector<std::string> b = {"y", "x", "y", "w", "w", "q"};

	const std::vector<SetOpPick> uni = compute_set_operation(SetOperation::Union, a, b);
	CHECK(uni == (std::vector<SetOpPick>{{false, 0}, {false, 1}, {false, 3}, {true, 3}, {true, 5}}));

	const std::vector<SetOpPick> inter = compute_set_operation(SetOperation::Intersection, a, b);
	CHECK(inter == (std::vector<SetOpPick>{{false, 0}, {false, 1}}));

	const std::vector<SetOpPick> diff = compute_set_operation(SetOperation::Difference, a, b);
	CHECK(diff == (std::vector<SetOpPick>{{false, 3}}));

	const std::vector<SetOpPick> sym = compute_set_operation(SetOperation::SymmetricDifference, a, b);
	CHECK(sym == (std::vector<SetOpPick>{{false, 3}, {true, 3}, {true, 5}}));

	// Empty inputs.
	const std::vector<std::string> empty;
	const std::vector<SetOpPick> bOnly = compute_set_operation(SetOperation::Union, empty, b);
	CHECK(bOnly == (std::vector<SetOpPick>{{true, 0}, {true, 1}, {true, 3}, {true, 5}}));
	CHECK(compute_set_operation(SetOperation::Intersection, empty, b).empty());
	CHECK(compute_set_operation(SetOperation::Difference, empty, b).empty());
	CHECK(compute_set_operation(SetOperation::SymmetricDifference, a, empty) ==
	      (std::vector<SetOpPick>{{false, 0}, {false, 1}, {false, 3}}));
	CHECK(compute_set_operation(SetOperation::Union, empty, empty).empty());

	// Identical sets: union/intersection keep A order, difference/symmetric difference are empty.
	const std::vector<std::string> c = {"z", "y", "x"};
	const std::vector<std::string> d = {"X", "Y", "Z"};
	CHECK(compute_set_operation(SetOperation::Union, c, d) == (std::vector<SetOpPick>{{false, 0}, {false, 1}, {false, 2}}));
	CHECK(compute_set_operation(SetOperation::Intersection, c, d) == (std::vector<SetOpPick>{{false, 0}, {false, 1}, {false, 2}}));
	CHECK(compute_set_operation(SetOperation::Difference, c, d).empty());
	CHECK(compute_set_operation(SetOperation::SymmetricDifference, c, d).empty());
}

} // namespace

int main() {
	test_config_defaults();
	test_config_visible_column_order();
	test_config_roundtrip();
	test_config_truncated();
	test_config_unknown_version();
	test_config_v1_migration();
	test_config_trailing_bytes();
	test_config_corrupt();
	test_config_width_clamp_and_utf8();

	test_column_library_defaults();
	test_column_library_serialize();
	test_column_library_link_and_sync();
	test_column_library_default_columns();

	test_binding_lock_and_initial_state();
	test_binding_playlist_created();
	test_binding_reorder();
	test_binding_remove();
	test_binding_rename_and_restore();
	test_binding_follow_active();

	test_cache_add();
	test_cache_remove();
	test_cache_reorder();
	test_cache_replace_and_modified();
	test_cache_misc();

	test_drop_move_order();

	test_setops_basic();
	test_setops_case_and_order();
	test_setops_duplicates_and_empty();

	if (g_failures != 0) {
		std::fprintf(stderr, "%d of %d checks FAILED\n", g_failures, g_checks);
		return 1;
	}
	std::printf("All %d checks passed.\n", g_checks);
	return 0;
}
