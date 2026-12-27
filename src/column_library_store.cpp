#include "column_library_store.h"

#include <SDK/foobar2000-all.h>
#include <SDK/cfg_var.h>

namespace foo_playlists {

namespace {

const GUID kColumnLibraryGuid = {0x9a4b7d21, 0x6c3e, 0x4f58, {0xa1, 0xb2, 0xc3, 0xd4, 0xe5, 0xf6, 0x07, 0x18}};

cfg_var_modern::cfg_blob& column_library_blob() {
	static cfg_var_modern::cfg_blob blob(kColumnLibraryGuid);
	return blob;
}

} // namespace

ColumnLibrary load_column_library() {
	const fb2k::memBlockRef blob = column_library_blob().get();
	if (!blob.is_valid() || blob->size() == 0) return make_default_column_library();

	ColumnLibrary library =
	    deserialize_column_library(static_cast<const uint8_t*>(blob->get_ptr()), static_cast<size_t>(blob->size()));
	if (library.entries.empty()) return make_default_column_library();
	return library;
}

void save_column_library(const ColumnLibrary& library) {
	const std::vector<uint8_t> blob = serialize_column_library(library);
	column_library_blob().set(blob.data(), blob.size());
}

} // namespace foo_playlists
