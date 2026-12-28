#include "playlist_column_provider.h"

#include <SDK/foobar2000-all.h>

#include <utility>

namespace foo_playlists {

namespace {

std::string copy_string_ref(fb2k::stringRef ref) {
	if (ref.is_empty()) return std::string();
	const char* text = ref->c_str();
	return text == nullptr ? std::string() : std::string(text);
}

} // namespace

std::vector<ProvidedColumn> load_external_provider_columns() {
	std::vector<ProvidedColumn> columns;

	for (const auto& provider : fb2k::playlistColumnProvider::enumerate()) {
		const size_t count = provider->numColumns();
		for (size_t i = 0; i < count; ++i) {
			const std::string format = copy_string_ref(provider->columnFormatSpec(i));
			if (format.empty()) continue;

			std::string name = copy_string_ref(provider->columnName(i));
			if (name.empty()) name = format;

			const unsigned flags = provider->columnFlags(i);
			ColumnAlignment alignment = ColumnAlignment::Left;
			if ((flags & fb2k::playlistColumnProvider::flag_alignRight) != 0) {
				alignment = ColumnAlignment::Right;
			} else if ((flags & fb2k::playlistColumnProvider::flag_alignCenter) != 0) {
				alignment = ColumnAlignment::Center;
			}

			ProvidedColumn column;
			column.name = std::move(name);
			column.format = format;
			column.alignment = alignment;
			columns.push_back(std::move(column));
		}
	}
	return columns;
}

} // namespace foo_playlists
