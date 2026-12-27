#include "columns_dialog.h"

#include <algorithm>
#include <cstdint>

namespace foo_playlists {

namespace {

std::wstring utf8_to_wide(const std::string& text) {
    if (text.empty()) return std::wstring();
    pfc::stringcvt::string_wide_from_utf8 converted(text.c_str(), text.size());
    return std::wstring(converted.get_ptr(), converted.length());
}

std::string wide_to_utf8(const std::wstring& text) {
    if (text.empty()) return std::string();
    pfc::stringcvt::string_utf8_from_wide converted(text.c_str(), text.size());
    return std::string(converted.get_ptr(), converted.length());
}

std::wstring get_control_text(HWND dialog, int id) {
    const HWND ctrl = ::GetDlgItem(dialog, id);
    if (ctrl == NULL) return std::wstring();
    const int length = ::GetWindowTextLengthW(ctrl);
    if (length <= 0) return std::wstring();
    std::vector<wchar_t> buffer(static_cast<size_t>(length) + 2, L'\0');
    const int copied = ::GetDlgItemTextW(dialog, id, buffer.data(), static_cast<int>(buffer.size()));
    if (copied <= 0) return std::wstring();
    return std::wstring(buffer.data(), static_cast<size_t>(copied));
}

void set_control_text(HWND dialog, int id, const std::wstring& text) {
    ::SetDlgItemTextW(dialog, id, text.c_str());
}

std::wstring trim(const std::wstring& text) {
    size_t begin = 0;
    size_t end = text.size();
    while (begin < end && (text[begin] == L' ' || text[begin] == L'\t')) ++begin;
    while (end > begin && (text[end - 1] == L' ' || text[end - 1] == L'\t')) --end;
    return text.substr(begin, end - begin);
}

std::string trim_utf8(const std::string& text) {
    size_t begin = 0;
    size_t end = text.size();
    while (begin < end && (text[begin] == ' ' || text[begin] == '\t')) ++begin;
    while (end > begin && (text[end - 1] == ' ' || text[end - 1] == '\t')) --end;
    return text.substr(begin, end - begin);
}

const char* alignment_text(ColumnAlignment alignment) {
    switch (alignment) {
    case ColumnAlignment::Center:
        return "Center";
    case ColumnAlignment::Right:
        return "Right";
    case ColumnAlignment::Left:
    default:
        return "Left";
    }
}

const char* kind_text(ColumnKind kind) {
    return kind == ColumnKind::PlayingIndicator ? "Playing indicator" : "Title format";
}

COLORREF blend_color(COLORREF a, COLORREF b, double t) {
    auto mix = [t](int x, int y) -> int {
        const int v = static_cast<int>(x + (y - x) * t + 0.5);
        return v < 0 ? 0 : (v > 255 ? 255 : v);
    };
    return RGB(mix(GetRValue(a), GetRValue(b)), mix(GetGValue(a), GetGValue(b)), mix(GetBValue(a), GetBValue(b)));
}

void fill_solid(HDC hdc, const RECT& rc, COLORREF color) {
    ::SetDCBrushColor(hdc, color);
    ::FillRect(hdc, &rc, static_cast<HBRUSH>(::GetStockObject(DC_BRUSH)));
}

enum ListColumn {
    kColTitle = 0,
    kColFormat,
    kColWidth,
    kColAlign,
    kColKind,
    kColVisible,
};

} // namespace

CColumnsDialog::CColumnsDialog(const std::vector<ColumnSpec>& columns)
    : m_list(static_cast<IListControlOwnerDataSource*>(this)), m_columns(columns) {}

BOOL CColumnsDialog::OnInitDialog(CWindow, LPARAM) {
    m_loading = true;

    // Replace the placeholder control with a libPPUI list before dark-mode hooks run (AddDialogWithControls
    // would otherwise substitute the raw SysListView32 itself, invalidating our window handle).
    m_list.CreateInDialog(*this, IDC_COLUMNS_LIST);
    // CreateInDialog() adds WS_EX_STATICEDGE; drop it for a flat, borderless list.
    m_list.ModifyStyleEx(WS_EX_STATICEDGE, 0, SWP_FRAMECHANGED);
    m_list.SetPlaylistStyle();
    m_list.SetSelectionModeSingle();
    m_list.AddColumnEx("Title", 140, HDF_LEFT, false);
    m_list.AddColumnEx("Format", 190, HDF_LEFT, false);
    m_list.AddColumnEx("Width", 56, HDF_RIGHT, false);
    m_list.AddColumnEx("Align", 62, HDF_LEFT, false);
    m_list.AddColumnEx("Kind", 108, HDF_LEFT, false);
    m_list.AddColumnEx("Visible", 70, HDF_LEFT, true);

    ::SendDlgItemMessageW(m_hWnd, IDC_COL_ALIGN, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Left"));
    ::SendDlgItemMessageW(m_hWnd, IDC_COL_ALIGN, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Center"));
    ::SendDlgItemMessageW(m_hWnd, IDC_COL_ALIGN, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Right"));
    ::SendDlgItemMessageW(m_hWnd, IDC_COL_KIND, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Title format"));
    ::SendDlgItemMessageW(m_hWnd, IDC_COL_KIND, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Playing indicator"));

    ::SendDlgItemMessageW(m_hWnd, IDC_COL_TITLE, EM_SETLIMITTEXT, 256, 0);
    ::SendDlgItemMessageW(m_hWnd, IDC_COL_FORMAT, EM_SETLIMITTEXT, 1024, 0);
    ::SendDlgItemMessageW(m_hWnd, IDC_COL_WIDTH, EM_SETLIMITTEXT, 5, 0);

    // Borderless single-line edits draw their text at the top of the control; shrink each edit to its text
    // height and center it within its layout slot so the text lines up with the labels and combo boxes.
    for (const int id : {IDC_COL_TITLE, IDC_COL_FORMAT, IDC_COL_WIDTH}) {
        center_edit_vertically(id);
    }

    m_list.ReloadData();
    m_dark.AddDialogWithControls(m_hWnd);
    m_loading = false;

    select_row(m_columns.empty() ? -1 : 0);
    return TRUE;
}

LRESULT CColumnsDialog::OnPaint(UINT, WPARAM, LPARAM, BOOL& bHandled) {
    bHandled = TRUE;
    PAINTSTRUCT ps;
    HDC hdc = ::BeginPaint(m_hWnd, &ps);
    if (hdc != NULL) {
        paint_borders(hdc);
        ::EndPaint(m_hWnd, &ps);
    }
    return 0;
}

void CColumnsDialog::paint_borders(HDC hdc) {
    // The list and edit controls are borderless; draw a subtle 1px outline around each one using colors
    // derived from the current (light/dark) theme.
    const DarkMode::param_t& param = m_dark.Param();
    const COLORREF editBg = param.GetSysColor(COLOR_WINDOW);
    const COLORREF textColor = param.GetSysColor(COLOR_WINDOWTEXT);
    const COLORREF borderColor = blend_color(editBg, textColor, 0.28);

    const int prevBkMode = ::SetBkMode(hdc, TRANSPARENT);
    const auto drawFrame = [this, hdc, borderColor](HWND ctrl) {
        if (ctrl == NULL) return;
        RECT rc;
        if (!::GetWindowRect(ctrl, &rc)) return;
        ::MapWindowPoints(NULL, m_hWnd, reinterpret_cast<LPPOINT>(&rc), 2);
        const RECT top = {rc.left - 1, rc.top - 1, rc.right + 1, rc.top};
        const RECT bottom = {rc.left - 1, rc.bottom, rc.right + 1, rc.bottom + 1};
        const RECT left = {rc.left - 1, rc.top - 1, rc.left, rc.bottom + 1};
        const RECT right = {rc.right, rc.top - 1, rc.right + 1, rc.bottom + 1};
        fill_solid(hdc, top, borderColor);
        fill_solid(hdc, bottom, borderColor);
        fill_solid(hdc, left, borderColor);
        fill_solid(hdc, right, borderColor);
    };

    if (m_list.IsWindow()) drawFrame(m_list.m_hWnd);
    for (const int id : {IDC_COL_TITLE, IDC_COL_FORMAT, IDC_COL_WIDTH}) {
        drawFrame(::GetDlgItem(m_hWnd, id));
    }
    ::SetBkMode(hdc, prevBkMode);
}

void CColumnsDialog::center_edit_vertically(int id) {
    const HWND ctrl = ::GetDlgItem(m_hWnd, id);
    if (ctrl == NULL) return;
    RECT rc;
    if (!::GetWindowRect(ctrl, &rc)) return;
    ::MapWindowPoints(NULL, m_hWnd, reinterpret_cast<LPPOINT>(&rc), 2);

    const HFONT font = reinterpret_cast<HFONT>(::SendMessageW(ctrl, WM_GETFONT, 0, 0));
    HDC hdc = ::GetDC(ctrl);
    if (hdc == NULL) return;
    const HGDIOBJ oldFont = ::SelectObject(hdc, font != NULL ? font : static_cast<HGDIOBJ>(::GetStockObject(DEFAULT_GUI_FONT)));
    TEXTMETRICW tm = {};
    ::GetTextMetricsW(hdc, &tm);
    ::SelectObject(hdc, oldFont);
    ::ReleaseDC(ctrl, hdc);

    const int textHeight = tm.tmHeight > 0 ? static_cast<int>(tm.tmHeight) : 16;
    const int newHeight = textHeight + 4; // 2px breathing room above and below the text
    const int oldHeight = static_cast<int>(rc.bottom - rc.top);
    if (newHeight >= oldHeight) return;
    const int newTop = static_cast<int>(rc.top) + (oldHeight - newHeight) / 2;
    ::SetWindowPos(ctrl, NULL, static_cast<int>(rc.left), newTop, static_cast<int>(rc.right - rc.left), newHeight,
                   SWP_NOZORDER | SWP_NOACTIVATE);
}

// --- IListControlOwnerDataSource -----------------------------------------------------------------

size_t CColumnsDialog::listGetItemCount(ctx_t) {
    return m_columns.size();
}

pfc::string8 CColumnsDialog::listGetSubItemText(ctx_t, size_t item, size_t subItem) {
    if (item >= m_columns.size()) return pfc::string8();
    const ColumnSpec& spec = m_columns[item];
    switch (subItem) {
    case kColTitle:
        return pfc::string8(spec.title.c_str());
    case kColFormat:
        return spec.kind == ColumnKind::PlayingIndicator ? pfc::string8("(indicator)") : pfc::string8(spec.format.c_str());
    case kColWidth:
        return pfc::string8(std::to_string(spec.width_dpi96).c_str());
    case kColAlign:
        return pfc::string8(alignment_text(spec.alignment));
    case kColKind:
        return pfc::string8(kind_text(spec.kind));
    case kColVisible:
        return pfc::string8(spec.visible ? "Yes" : "No");
    default:
        return pfc::string8();
    }
}

void CColumnsDialog::listItemAction(ctx_t, size_t item) {
    if (item >= m_columns.size()) return;
    if (m_selectedRow != static_cast<int>(item)) {
        select_row(static_cast<int>(item));
    }
    HWND edit = ::GetDlgItem(m_hWnd, IDC_COL_TITLE);
    if (edit != NULL && ::IsWindowEnabled(edit)) {
        ::SetFocus(edit);
        ::SendMessageW(edit, EM_SETSEL, 0, -1);
    }
}

void CColumnsDialog::listSelChanged(ctx_t) {
    if (m_loading) return;
    const size_t focus = m_list.GetFocusItem();
    const int row = (focus != SIZE_MAX && focus < m_columns.size()) ? static_cast<int>(focus) : -1;
    if (row == m_selectedRow) {
        update_buttons();
        return;
    }
    m_selectedRow = row;
    load_fields(row);
}

bool CColumnsDialog::listKeyDown(ctx_t, UINT nChar, UINT nRepCnt, UINT nFlags) {
    (void)nRepCnt;
    (void)nFlags;
    if (nChar == VK_DELETE && GetHotkeyModifierFlags() == 0) {
        remove_column(m_selectedRow);
        return true;
    }
    return false;
}

// --- list / field synchronization ----------------------------------------------------------------

void CColumnsDialog::refresh_row(int row) {
    if (row < 0 || row >= static_cast<int>(m_columns.size()) || !m_list.IsWindow()) return;
    m_list.UpdateItem(static_cast<size_t>(row));
}

void CColumnsDialog::refresh_list() {
    if (!m_list.IsWindow()) return;
    const bool prev = m_loading;
    m_loading = true;
    m_list.ReloadData();
    m_list.Invalidate();
    m_loading = prev;
}

void CColumnsDialog::select_row(int row) {
    if (m_columns.empty() || row < 0 || row >= static_cast<int>(m_columns.size())) row = -1;
    const bool prev = m_loading;
    m_loading = true;
    if (m_list.IsWindow()) {
        m_list.SetSelection(pfc::bit_array_true(), pfc::bit_array_val(false));
        m_list.SetFocusItem(SIZE_MAX);
        if (row >= 0) {
            m_list.SetSelection(pfc::bit_array_true(), pfc::bit_array_one(static_cast<size_t>(row)));
            m_list.SetFocusItem(static_cast<size_t>(row));
            m_list.EnsureItemVisible(static_cast<size_t>(row), false);
        }
    }
    m_loading = prev;
    m_selectedRow = row;
    load_fields(row);
}

void CColumnsDialog::load_fields(int row) {
    const bool prev = m_loading;
    m_loading = true;
    if (row < 0 || row >= static_cast<int>(m_columns.size())) {
        set_control_text(m_hWnd, IDC_COL_TITLE, std::wstring());
        set_control_text(m_hWnd, IDC_COL_FORMAT, std::wstring());
        set_control_text(m_hWnd, IDC_COL_WIDTH, std::wstring());
        ::SendDlgItemMessageW(m_hWnd, IDC_COL_ALIGN, CB_SETCURSEL, static_cast<WPARAM>(-1), 0);
        ::SendDlgItemMessageW(m_hWnd, IDC_COL_KIND, CB_SETCURSEL, static_cast<WPARAM>(-1), 0);
        ::CheckDlgButton(m_hWnd, IDC_COL_VISIBLE, BST_UNCHECKED);
    } else {
        const ColumnSpec& spec = m_columns[row];
        set_control_text(m_hWnd, IDC_COL_TITLE, utf8_to_wide(spec.title));
        set_control_text(m_hWnd, IDC_COL_FORMAT, utf8_to_wide(spec.format));
        set_control_text(m_hWnd, IDC_COL_WIDTH, std::to_wstring(spec.width_dpi96));
        ::SendDlgItemMessageW(m_hWnd, IDC_COL_ALIGN, CB_SETCURSEL, static_cast<WPARAM>(static_cast<int>(spec.alignment)), 0);
        ::SendDlgItemMessageW(m_hWnd, IDC_COL_KIND, CB_SETCURSEL, static_cast<WPARAM>(static_cast<int>(spec.kind)), 0);
        ::CheckDlgButton(m_hWnd, IDC_COL_VISIBLE, spec.visible ? BST_CHECKED : BST_UNCHECKED);
    }
    m_loading = prev;
    update_field_enable();
    update_buttons();
}

bool CColumnsDialog::commit_fields(int row) {
    if (m_loading || row < 0 || row >= static_cast<int>(m_columns.size())) return false;
    ColumnSpec& spec = m_columns[row];

    // Keep raw text while editing so typing a trailing space does not get undone; OnOk trims and normalizes.
    spec.title = wide_to_utf8(get_control_text(m_hWnd, IDC_COL_TITLE));
    spec.format = wide_to_utf8(get_control_text(m_hWnd, IDC_COL_FORMAT));

    const std::wstring widthText = trim(get_control_text(m_hWnd, IDC_COL_WIDTH));
    uint64_t value = 0;
    bool any = false;
    bool valid = true;
    for (const wchar_t ch : widthText) {
        if (ch < L'0' || ch > L'9') {
            valid = false;
            break;
        }
        any = true;
        if (value <= kMaxColumnWidth) value = value * 10 + static_cast<uint64_t>(ch - L'0');
    }
    if (valid && any) {
        const uint64_t clamped = (std::min)(value, static_cast<uint64_t>(kMaxColumnWidth));
        spec.width_dpi96 = clamp_column_width(static_cast<uint32_t>(clamped));
    } else {
        spec.width_dpi96 = clamp_column_width(spec.width_dpi96);
    }

    const int alignment = static_cast<int>(::SendDlgItemMessageW(m_hWnd, IDC_COL_ALIGN, CB_GETCURSEL, 0, 0));
    if (alignment >= 0 && alignment <= 2) spec.alignment = static_cast<ColumnAlignment>(alignment);

    const int kind = static_cast<int>(::SendDlgItemMessageW(m_hWnd, IDC_COL_KIND, CB_GETCURSEL, 0, 0));
    if (kind >= 0 && kind <= 1) spec.kind = static_cast<ColumnKind>(kind);

    spec.visible = ::IsDlgButtonChecked(m_hWnd, IDC_COL_VISIBLE) == BST_CHECKED;
    return true;
}

void CColumnsDialog::update_buttons() {
    const int row = m_selectedRow;
    const bool hasSelection = row >= 0;
    ::EnableWindow(::GetDlgItem(m_hWnd, IDC_COL_REMOVE), (hasSelection && m_columns.size() > 1) ? TRUE : FALSE);
    ::EnableWindow(::GetDlgItem(m_hWnd, IDC_COL_UP), (hasSelection && row > 0) ? TRUE : FALSE);
    ::EnableWindow(::GetDlgItem(m_hWnd, IDC_COL_DOWN), (hasSelection && row + 1 < static_cast<int>(m_columns.size())) ? TRUE : FALSE);
}

void CColumnsDialog::update_field_enable() {
    const int row = m_selectedRow;
    const bool hasSelection = row >= 0 && row < static_cast<int>(m_columns.size());
    bool formatEnabled = hasSelection;
    if (hasSelection && m_columns[row].kind != ColumnKind::TitleFormat) formatEnabled = false;

    ::EnableWindow(::GetDlgItem(m_hWnd, IDC_COL_TITLE), hasSelection ? TRUE : FALSE);
    ::EnableWindow(::GetDlgItem(m_hWnd, IDC_COL_FORMAT), formatEnabled ? TRUE : FALSE);
    ::EnableWindow(::GetDlgItem(m_hWnd, IDC_COL_WIDTH), hasSelection ? TRUE : FALSE);
    ::EnableWindow(::GetDlgItem(m_hWnd, IDC_COL_ALIGN), hasSelection ? TRUE : FALSE);
    ::EnableWindow(::GetDlgItem(m_hWnd, IDC_COL_KIND), hasSelection ? TRUE : FALSE);
    ::EnableWindow(::GetDlgItem(m_hWnd, IDC_COL_VISIBLE), hasSelection ? TRUE : FALSE);
}

// --- command handlers ----------------------------------------------------------------------------

void CColumnsDialog::OnFieldChanged(UINT, int id, CWindow) {
    if (m_loading) return;
    const int row = m_selectedRow;
    if (row < 0) return;
    if (commit_fields(row)) {
        refresh_row(row);
        if (id == IDC_COL_KIND) update_field_enable();
    }
}

void CColumnsDialog::OnAdd(UINT, int, CWindow) {
    const int row = m_selectedRow;
    if (row >= 0) commit_fields(row);

    ColumnSpec spec;
    spec.title = "New Column";
    spec.format = "%title%";
    spec.width_dpi96 = 100;
    spec.alignment = ColumnAlignment::Left;
    spec.visible = true;
    spec.kind = ColumnKind::TitleFormat;
    m_columns.push_back(spec);

    const int newRow = static_cast<int>(m_columns.size()) - 1;
    refresh_list();
    select_row(newRow);

    HWND edit = ::GetDlgItem(m_hWnd, IDC_COL_TITLE);
    if (edit != NULL) {
        ::SetFocus(edit);
        ::SendMessageW(edit, EM_SETSEL, 0, -1);
    }
}

void CColumnsDialog::remove_column(int row) {
    if (row < 0 || row >= static_cast<int>(m_columns.size()) || m_columns.size() <= 1) return;
    m_columns.erase(m_columns.begin() + row);
    refresh_list();
    const int next = (std::min)(row, static_cast<int>(m_columns.size()) - 1);
    select_row(next);
}

void CColumnsDialog::OnRemove(UINT, int, CWindow) {
    remove_column(m_selectedRow);
}

void CColumnsDialog::OnMoveUp(UINT, int, CWindow) {
    const int row = m_selectedRow;
    if (row <= 0) return;
    commit_fields(row);
    std::swap(m_columns[row - 1], m_columns[row]);
    refresh_row(row - 1);
    refresh_row(row);
    select_row(row - 1);
}

void CColumnsDialog::OnMoveDown(UINT, int, CWindow) {
    const int row = m_selectedRow;
    if (row < 0 || row + 1 >= static_cast<int>(m_columns.size())) return;
    commit_fields(row);
    std::swap(m_columns[row], m_columns[row + 1]);
    refresh_row(row);
    refresh_row(row + 1);
    select_row(row + 1);
}

void CColumnsDialog::OnResetDefaults(UINT, int, CWindow) {
    m_columns = make_default_columns();
    refresh_list();
    select_row(m_columns.empty() ? -1 : 0);
}

void CColumnsDialog::OnOk(UINT, int, CWindow) {
    const int row = m_selectedRow;
    if (row >= 0) commit_fields(row);

    bool anyVisible = false;
    for (ColumnSpec& spec : m_columns) {
        spec.title = trim_utf8(spec.title);
        spec.format = trim_utf8(spec.format);
        if (spec.title.empty()) {
            spec.title = spec.format.empty() ? "Column" : spec.format;
        }
        spec.width_dpi96 = clamp_column_width(spec.width_dpi96);
        if (spec.visible) anyVisible = true;
    }
    if (m_columns.empty() || !anyVisible) {
        ::MessageBoxW(m_hWnd, L"At least one column must be visible.", L"Configure Columns", MB_OK | MB_ICONINFORMATION);
        return;
    }
    EndDialog(IDOK);
}

void CColumnsDialog::OnCancel(UINT, int, CWindow) {
    EndDialog(IDCANCEL);
}

} // namespace foo_playlists
