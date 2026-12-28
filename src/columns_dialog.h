#pragma once

// Modeless WTL dialog for editing the playlist view's columns (add / remove / reorder / edit).
// Create it through fb2k::newDialogEx<CColumnsDialog>() so it is owned by the main window, tracks
// IsDialogMessage(), and deletes itself on close.
// Uses a libPPUI CListControlOwnerData (not a raw SysListView32) because fb2k::CDarkModeHooks replaces
// SysListView32 placeholders with libPPUI list controls, invalidating any cached list-view HWND.

#include <SDK/foobar2000-all.h>
#include <helpers/foobar2000+atl.h>
#include <helpers/DarkMode.h>
#include <libPPUI/CListControlOwnerData.h>

#include <functional>
#include <string>
#include <vector>

#include "column_library.h"
#include "playlist_column_provider.h"
#include "playlist_config.h"
#include "resource.h"

namespace foo_playlists {

class CColumnsDialog : public CDialogImpl<CColumnsDialog>, private IListControlOwnerDataSource {
public:
	enum : UINT { IDD = IDD_COLUMNS_DIALOG };

	// Called on OK after the columns and library have been normalized.
	using OnOkCallback = std::function<void(const std::vector<ColumnSpec>&, const ColumnLibrary&)>;
	// Called once when the dialog window is destroyed (OK, Cancel, X, or parent teardown).
	using OnClosedCallback = std::function<void(HWND)>;

	CColumnsDialog(const std::vector<ColumnSpec>& columns, const ColumnLibrary& library, OnOkCallback onOk,
	               OnClosedCallback onClosed);

	BEGIN_MSG_MAP_EX(CColumnsDialog)
		MSG_WM_INITDIALOG(OnInitDialog)
		MSG_WM_DESTROY(OnDestroy)
		MSG_WM_CLOSE(OnClose)
		MESSAGE_HANDLER(WM_PAINT, OnPaint)
		COMMAND_HANDLER_EX(IDOK, BN_CLICKED, OnOk)
		COMMAND_HANDLER_EX(IDCANCEL, BN_CLICKED, OnCancel)
		COMMAND_ID_HANDLER_EX(IDC_COL_ADD, OnAdd)
		COMMAND_ID_HANDLER_EX(IDC_COL_REMOVE, OnRemove)
		COMMAND_ID_HANDLER_EX(IDC_COL_UP, OnMoveUp)
		COMMAND_ID_HANDLER_EX(IDC_COL_DOWN, OnMoveDown)
		COMMAND_HANDLER_EX(IDC_COL_TITLE, EN_CHANGE, OnFieldChanged)
		COMMAND_HANDLER_EX(IDC_COL_FORMAT, EN_CHANGE, OnFieldChanged)
		COMMAND_HANDLER_EX(IDC_COL_WIDTH, EN_CHANGE, OnFieldChanged)
		COMMAND_HANDLER_EX(IDC_COL_ALIGN, CBN_SELCHANGE, OnFieldChanged)
		COMMAND_HANDLER_EX(IDC_COL_VISIBLE, BN_CLICKED, OnFieldChanged)
		COMMAND_HANDLER_EX(IDC_COL_DEFAULT, BN_CLICKED, OnFieldChanged)
	END_MSG_MAP()

private:
	BOOL OnInitDialog(CWindow wndFocus, LPARAM lParam);
	void OnDestroy();
	void OnClose();
	LRESULT OnPaint(UINT, WPARAM, LPARAM, BOOL& bHandled);
	void paint_borders(HDC hdc);
	void center_edit_vertically(int id);
	void OnOk(UINT notifyCode, int id, CWindow ctrl);
	void OnCancel(UINT notifyCode, int id, CWindow ctrl);
	void OnAdd(UINT notifyCode, int id, CWindow ctrl);
	void OnRemove(UINT notifyCode, int id, CWindow ctrl);
	void OnMoveUp(UINT notifyCode, int id, CWindow ctrl);
	void OnMoveDown(UINT notifyCode, int id, CWindow ctrl);
	void OnFieldChanged(UINT notifyCode, int id, CWindow ctrl);

	// IListControlOwnerDataSource
	size_t listGetItemCount(ctx_t) override;
	pfc::string8 listGetSubItemText(ctx_t, size_t item, size_t subItem) override;
	void listItemAction(ctx_t, size_t item) override;
	void listSelChanged(ctx_t) override;
	bool listKeyDown(ctx_t, UINT nChar, UINT nRepCnt, UINT nFlags) override;

	void add_new_column();
	void add_library_column(const ColumnLibraryEntry& entry);
	void add_provider_column(const ProvidedColumn& column);
	void append_column(const ColumnSpec& spec, bool force_new_library_entry);
	void ensure_library_link(ColumnSpec& spec);
	bool is_column_default(const ColumnSpec& spec) const;
	void set_column_default(ColumnSpec& spec, bool isDefault);
	void remove_column(int row);
	void refresh_row(int row);
	void refresh_list();
	void load_fields(int row);
	bool commit_fields(int row);
	int selected_row() const { return m_selectedRow; }
	void select_row(int row);
	void update_buttons();
	void update_field_enable();

	CListControlOwnerData m_list;
	std::vector<ColumnSpec> m_columns;
	ColumnLibrary m_library;
	fb2k::CDarkModeHooks m_dark;
	OnOkCallback m_onOk;
	OnClosedCallback m_onClosed;
	int m_selectedRow = -1;
	bool m_loading = false;
};

} // namespace foo_playlists
