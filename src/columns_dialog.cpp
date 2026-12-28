#include "columns_dialog.h"

#include <algorithm>
#include <cstdint>
#include <utility>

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

std::wstring menu_escape(const std::wstring& text) {
    std::wstring out;
    out.reserve(text.size());
    for (const wchar_t ch : text) {
        if (ch == L'&') out.push_back(L'&');
        out.push_back(ch);
    }
    return out;
}

std::wstring column_menu_label(const std::string& title, const std::string& format, bool includeFormat) {
    std::wstring label = utf8_to_wide(title.empty() ? format : title);
    if (label.empty()) label = L"Column";
    if (includeFormat && !title.empty() && !format.empty()) {
        std::wstring pattern = utf8_to_wide(format);
        if (pattern.size() > 48) pattern = pattern.substr(0, 45) + L"...";
        label += L"  (" + pattern + L")";
    }
    return menu_escape(label);
}

std::wstring library_entry_label(const ColumnLibraryEntry& entry) {
    return column_menu_label(entry.title, entry.format, entry.kind == ColumnKind::TitleFormat);
}

std::wstring provider_column_label(const ProvidedColumn& column) {
    return column_menu_label(column.name, column.format, true);
}

constexpr UINT kAddMenuNewColumn = 1;
constexpr UINT kAddMenuLibraryBase = 1000;
constexpr UINT kAddMenuProviderBase = 2000;
constexpr size_t kMaxProviderMenuItems = 4096;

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

void center_on_parent(HWND wnd, HWND parent) {
    RECT parentRect = {};
    RECT wndRect = {};
    if (parent == NULL || !::GetWindowRect(parent, &parentRect) || !::GetWindowRect(wnd, &wndRect)) {
        ::ShowWindow(wnd, SW_SHOW);
        return;
    }
    const int width = wndRect.right - wndRect.left;
    const int height = wndRect.bottom - wndRect.top;
    int x = parentRect.left + ((parentRect.right - parentRect.left) - width) / 2;
    int y = parentRect.top + ((parentRect.bottom - parentRect.top) - height) / 2;

    MONITORINFO mi = {sizeof(mi)};
    if (::GetMonitorInfoW(::MonitorFromWindow(parent, MONITOR_DEFAULTTONEAREST), &mi)) {
        x = (std::max)(static_cast<int>(mi.rcWork.left), (std::min)(x, static_cast<int>(mi.rcWork.right) - width));
        y = (std::max)(static_cast<int>(mi.rcWork.top), (std::min)(y, static_cast<int>(mi.rcWork.bottom) - height));
    }
    ::SetWindowPos(wnd, HWND_TOP, x, y, 0, 0, SWP_NOSIZE | SWP_SHOWWINDOW);
}

enum ListColumn {
    kColTitle = 0,
    kColFormat,
    kColWidth,
    kColAlign,
    kColVisible,
    kColDefault,
};

} // namespace

CColumnsDialog::CColumnsDialog(const std::vector<ColumnSpec>& columns, const ColumnLibrary& library,
                               OnOkCallback onOk, OnClosedCallback onClosed)
    : m_list(static_cast<IListControlOwnerDataSource*>(this)),
      m_columns(columns),
      m_library(library),
      m_onOk(std::move(onOk)),
      m_onClosed(std::move(onClosed)) {}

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
    m_list.AddColumnEx("Visible", 56, HDF_LEFT, false);
    m_list.AddColumnEx("Default", 62, HDF_LEFT, true);

    ::SendDlgItemMessageW(m_hWnd, IDC_COL_ALIGN, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Left"));
    ::SendDlgItemMessageW(m_hWnd, IDC_COL_ALIGN, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Center"));
    ::SendDlgItemMessageW(m_hWnd, IDC_COL_ALIGN, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Right"));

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
    center_on_parent(m_hWnd, GetParent());
    return TRUE;
}

void CColumnsDialog::OnDestroy() {
    if (m_onClosed) m_onClosed(m_hWnd);
    SetMsgHandled(FALSE);
}

void CColumnsDialog::OnClose() {
    DestroyWindow();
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
    case kColVisible:
        return pfc::string8(spec.visible ? "Yes" : "No");
    case kColDefault:
        return pfc::string8(is_column_default(spec) ? "Yes" : "No");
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
        ::CheckDlgButton(m_hWnd, IDC_COL_VISIBLE, BST_UNCHECKED);
        ::CheckDlgButton(m_hWnd, IDC_COL_DEFAULT, BST_UNCHECKED);
    } else {
        const ColumnSpec& spec = m_columns[row];
        set_control_text(m_hWnd, IDC_COL_TITLE, utf8_to_wide(spec.title));
        set_control_text(m_hWnd, IDC_COL_FORMAT, utf8_to_wide(spec.format));
        set_control_text(m_hWnd, IDC_COL_WIDTH, std::to_wstring(spec.width_dpi96));
        ::SendDlgItemMessageW(m_hWnd, IDC_COL_ALIGN, CB_SETCURSEL, static_cast<WPARAM>(static_cast<int>(spec.alignment)), 0);
        ::CheckDlgButton(m_hWnd, IDC_COL_VISIBLE, spec.visible ? BST_CHECKED : BST_UNCHECKED);
        ::CheckDlgButton(m_hWnd, IDC_COL_DEFAULT, is_column_default(spec) ? BST_CHECKED : BST_UNCHECKED);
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

    spec.visible = ::IsDlgButtonChecked(m_hWnd, IDC_COL_VISIBLE) == BST_CHECKED;

    // Keep the linked library entry's definition in sync while editing
    if (ColumnLibraryEntry* entry = find_library_entry(m_library, spec.library_id)) {
        entry->title = spec.title;
        entry->format = spec.format;
        entry->width_dpi96 = spec.width_dpi96;
        entry->alignment = spec.alignment;
        entry->kind = spec.kind;
    }

    set_column_default(spec, ::IsDlgButtonChecked(m_hWnd, IDC_COL_DEFAULT) == BST_CHECKED);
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
    const bool formatEnabled = hasSelection && m_columns[row].kind == ColumnKind::TitleFormat;

    ::EnableWindow(::GetDlgItem(m_hWnd, IDC_COL_TITLE), hasSelection ? TRUE : FALSE);
    ::EnableWindow(::GetDlgItem(m_hWnd, IDC_COL_FORMAT), formatEnabled ? TRUE : FALSE);
    ::EnableWindow(::GetDlgItem(m_hWnd, IDC_COL_WIDTH), hasSelection ? TRUE : FALSE);
    ::EnableWindow(::GetDlgItem(m_hWnd, IDC_COL_ALIGN), hasSelection ? TRUE : FALSE);
    ::EnableWindow(::GetDlgItem(m_hWnd, IDC_COL_VISIBLE), hasSelection ? TRUE : FALSE);
    const bool canSetDefault =
        hasSelection && find_library_entry(m_library, m_columns[row].library_id) != nullptr;
    ::EnableWindow(::GetDlgItem(m_hWnd, IDC_COL_DEFAULT), canSetDefault ? TRUE : FALSE);
}

// --- command handlers ----------------------------------------------------------------------------

void CColumnsDialog::OnFieldChanged(UINT, int id, CWindow) {
    if (m_loading) return;
    const int row = m_selectedRow;
    if (row < 0) return;
    if (commit_fields(row)) {
        if (id == IDC_COL_DEFAULT) {
            // The default flag lives on the shared library entry, so duplicate rows update too.
            const uint32_t libraryId = m_columns[row].library_id;
            for (int i = 0; i < static_cast<int>(m_columns.size()); ++i) {
                if (m_columns[i].library_id == libraryId) refresh_row(i);
            }
        } else {
            refresh_row(row);
        }
    }
}

void CColumnsDialog::OnAdd(UINT, int, CWindow) {
    const int row = m_selectedRow;
    if (row >= 0) commit_fields(row);

    HMENU menu = ::CreatePopupMenu();
    if (menu == NULL) {
        add_new_column();
        return;
    }
    ::AppendMenuW(menu, MF_STRING, kAddMenuNewColumn, L"New Column");

    const size_t count = (std::min)(m_library.entries.size(), static_cast<size_t>(kMaxLibraryColumns));
    if (count > 0) {
        ::AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
        for (size_t i = 0; i < count; ++i) {
            const ColumnLibraryEntry& entry = m_library.entries[i];
            const std::wstring label = library_entry_label(entry);
            ::AppendMenuW(menu, MF_STRING, kAddMenuLibraryBase + static_cast<UINT>(i), label.c_str());
        }
    }

    const std::vector<ProvidedColumn> provided = load_external_provider_columns();
    const size_t providedCount = (std::min)(provided.size(), kMaxProviderMenuItems);
    if (providedCount > 0) {
        const HMENU submenu = ::CreatePopupMenu();
        if (submenu != NULL) {
            for (size_t i = 0; i < providedCount; ++i) {
                const std::wstring label = provider_column_label(provided[i]);
                ::AppendMenuW(submenu, MF_STRING, kAddMenuProviderBase + static_cast<UINT>(i), label.c_str());
            }
            ::AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
            if (!::AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(submenu), L"Component Columns")) {
                ::DestroyMenu(submenu);
            }
        }
    }

    RECT rc = {};
    const HWND addButton = ::GetDlgItem(m_hWnd, IDC_COL_ADD);
    if (addButton == NULL || !::GetWindowRect(addButton, &rc)) {
        ::GetClientRect(m_hWnd, &rc);
        ::MapWindowPoints(m_hWnd, NULL, reinterpret_cast<LPPOINT>(&rc), 2);
    }
    const UINT cmd = static_cast<UINT>(
        ::TrackPopupMenu(menu, TPM_LEFTALIGN | TPM_TOPALIGN | TPM_RIGHTBUTTON | TPM_NONOTIFY | TPM_RETURNCMD, rc.left,
                         rc.bottom, 0, m_hWnd, NULL));
    ::DestroyMenu(menu);

    if (cmd == kAddMenuNewColumn) {
        add_new_column();
    } else if (cmd >= kAddMenuLibraryBase && cmd < kAddMenuLibraryBase + count) {
        add_library_column(m_library.entries[cmd - kAddMenuLibraryBase]);
    } else if (cmd >= kAddMenuProviderBase && cmd < kAddMenuProviderBase + providedCount) {
        add_provider_column(provided[cmd - kAddMenuProviderBase]);
    }
}

void CColumnsDialog::ensure_library_link(ColumnSpec& spec) {
    if (find_library_entry(m_library, spec.library_id) != nullptr) return;
    if (const ColumnLibraryEntry* match = find_matching_library_entry(m_library, spec)) {
        spec.library_id = match->id;
        return;
    }
    spec.library_id = add_library_entry(m_library, spec);
}

bool CColumnsDialog::is_column_default(const ColumnSpec& spec) const {
    const ColumnLibraryEntry* entry = find_library_entry(m_library, spec.library_id);
    return entry != nullptr && entry->is_default;
}

void CColumnsDialog::set_column_default(ColumnSpec& spec, bool isDefault) {
    ColumnLibraryEntry* entry = find_library_entry(m_library, spec.library_id);
    if (entry == nullptr) {
        ensure_library_link(spec);
        entry = find_library_entry(m_library, spec.library_id);
    }
    if (entry != nullptr) entry->is_default = isDefault;
}

void CColumnsDialog::append_column(const ColumnSpec& spec, bool force_new_library_entry) {
    ColumnSpec linked = spec;
    if (force_new_library_entry) {
        linked.library_id = add_library_entry(m_library, linked);
    } else {
        ensure_library_link(linked);
    }
    m_columns.push_back(linked);

    const int newRow = static_cast<int>(m_columns.size()) - 1;
    refresh_list();
    select_row(newRow);

    HWND edit = ::GetDlgItem(m_hWnd, IDC_COL_TITLE);
    if (edit != NULL) {
        ::SetFocus(edit);
        ::SendMessageW(edit, EM_SETSEL, 0, -1);
    }
}

void CColumnsDialog::add_new_column() {
    ColumnSpec spec;
    spec.title = "New Column";
    spec.format = "%title%";
    spec.width_dpi96 = 100;
    spec.alignment = ColumnAlignment::Left;
    spec.visible = true;
    spec.kind = ColumnKind::TitleFormat;
    spec.library_id = 0;
    // Each new column starts with the same placeholder definition, so it must get its own library
    // entry up front instead of matching an earlier placeholder entry.
    append_column(spec, true);
}

void CColumnsDialog::add_library_column(const ColumnLibraryEntry& entry) {
    ColumnSpec spec;
    spec.title = entry.title;
    spec.format = entry.format;
    spec.width_dpi96 = clamp_column_width(entry.width_dpi96);
    spec.alignment = entry.alignment;
    spec.visible = true;
    spec.kind = entry.kind;
    spec.library_id = entry.id;
    append_column(spec, false);
}

void CColumnsDialog::add_provider_column(const ProvidedColumn& column) {
    ColumnSpec spec;
    spec.title = column.name;
    spec.format = column.format;
    spec.width_dpi96 = 100;
    spec.alignment = column.alignment;
    spec.visible = true;
    spec.kind = ColumnKind::TitleFormat;
    spec.library_id = 0;
    append_column(spec, false);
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
    if (m_onOk) m_onOk(m_columns, m_library);
    DestroyWindow();
}

void CColumnsDialog::OnCancel(UINT, int, CWindow) {
    DestroyWindow();
}

} // namespace foo_playlists
