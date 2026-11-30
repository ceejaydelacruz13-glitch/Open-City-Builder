// cGZWinFileBrowser's controls (gz/WinFileBrowser.h), from the Mac i386 build (cGZWinFileBrowser 0x001f0774..0x001fb3ec).
// The browser is a 396 x 236 window: "Look in:" with the path list (a one-row grid) and its drop-down button, the parent and
// new-folder buttons, the file list (a list-box grid: icon, name, type columns), the file-name edit, the file-type combo of
// the filter sets, OK and Cancel. The controls are made directly (the original asks GZCOM first and falls back to the same
// constructors). Fonts: the controls take the control manager's font 0x68963c4c (an IWinFont here); a field font set through
// the cIGZFont setters is used where the control takes a cIGZFont, and the grids fall back to their default font otherwise.
#include "gz/WinFileBrowser.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>

#include "gz/Buffer.h"
#include "gz/DrawContext.h"
#include "gz/RZDraw.h"
#include "gz/WinBtn.h"
#include "gz/WinBufferOfGZBuffer.h"
#include "gz/WinCombo.h"
#include "gz/WinCtrlFactory.h"
#include "gz/WinCtrlMgr.h"
#include "gz/WinFont.h"
#include "gz/WinGrid.h"
#include "gz/WinText.h"
#include "gz/WinTextEdit.h"
#include "rz/PathUtils.h"
#include "rz/SpanList.h"
#include "rz/cRZDirectory.h"
#include "rz/cRZFile.h"

namespace {

// _rect*Default (filled by the static initializer at i386 0x00a884b6): left, top, right, bottom.
const cRZRect kRectDriveList{64, 4, 310, 26}, kRectDriveButton{312, 7, 326, 25}, kRectFileList{4, 32, 390, 170},
    kRectParentButton{335, 4, 356, 26}, kRectNewFolderButton{360, 4, 381, 26}, kRectFileNameEdit{86, 180, 302, 200},
    kRectFileType{86, 210, 302, 230}, kRectOk{316, 178, 390, 200}, kRectCancel{316, 208, 390, 230}, kRectDirectoryText{8, 4, 64, 24},
    kRectFileNameText{8, 180, 86, 200}, kRectFileTypeText{8, 210, 86, 230};
// _SZ_DEFAULT_*_TEXT and _SZ_FILE_FILTER_ALL_FILES.
constexpr const char* kOkText = "OK";
constexpr const char* kCancelText = "Cancel";
constexpr const char* kDirectoryText = "Look in:";
constexpr const char* kFileNameText = "File name:";
constexpr const char* kFileTypeText = "Files of type:";
constexpr const char* kAllFiles = "*";

constexpr std::uint32_t kCommandFromButton = 0x287259f6, kCommandFromCombo = 0xe8711255;
constexpr std::uint32_t kGridRowHit = 5;   // the grid's hit result for a row cell
constexpr std::uint32_t kKeyReturn = 0x0d, kKeyEscape = 0x1b;

std::uint32_t NativeColor(std::uint8_t r, std::uint8_t g, std::uint8_t b) {   // the graphic system's MakeNativeColor (vslot 0x8c)
    return WinGraphics() ? WinGraphics()->MakeNativeColor(r, g, b) : (0xff000000u | (std::uint32_t(r) << 16) | (std::uint32_t(g) << 8) | b);
}

// A new 16-bit buffer (GZCOM 0xc470d325, else the graphic system's CreateBuffer); null when it cannot be made.
cIGZBuffer* NewBuffer(std::uint32_t width, std::uint32_t height) {
    auto* buffer = new cGZBuffer();
    buffer->AddRef();
    if (!buffer->Init(width, height, cGZBufferColorType{3, 16})) {
        buffer->Release();
        return nullptr;
    }
    return buffer;
}

void Line(cIGZBuffer* b, int x0, int y0, int x1, int y1, std::uint32_t color) { b->DrawLine(x0, y0, x1, y1, static_cast<int>(color), 1); }

// The seams the older browser code calls, over the real controls.
class GridSeam final : public IFileBrowserGrid {
public:
    explicit GridSeam(gz::cIGZWinGrid* grid) : grid_(grid) {}
    void GetCellUsedRange(cRZRect& out) override { grid_->GetCellUsedRange(out); }
    bool GetCellTextValue(int column, int row, cRZString& out) override { return grid_->GetCellTextValue(column, row, out); }
    void ScrollToRow(int row) override { grid_->ScrollToRow(row); }
    bool IsCellVisible(int column, int row) override { return grid_->IsCellVisible(column, row); }
    void SetFirstVisibleCell(int column, int row) override { grid_->SetFirstVisibleCell(column, row); }
    void ClearSelection() override { grid_->ClearSelection(); }
    cIGZWin* AsIGZWin() override { return grid_->AsIGZWin(); }
private:
    gz::cIGZWinGrid* grid_;
};
class ComboSeam final : public IFileBrowserCombo {
public:
    explicit ComboSeam(gz::cIGZWinCombo* combo) : combo_(combo) {}
    void SetItemText(const cIGZString& text, std::uint32_t index) override { combo_->InsertString(text, static_cast<int>(index)); }
    void SetSelectedIndex(std::uint32_t index, bool notify) override { combo_->SetSelection(static_cast<int>(index), notify); }
private:
    gz::cIGZWinCombo* combo_;
};
class EditSeam final : public IFileBrowserTextEdit {
public:
    explicit EditSeam(gz::cIGZWinTextEdit* edit) : edit_(edit) {}
    void GetText(cRZString& out) override { edit_->GetText(out); }
    void SetText(const char* text, std::uint32_t length, bool notify) override { edit_->SetText(text, length, notify); }
private:
    gz::cIGZWinTextEdit* edit_;
};


// FileBrowserSortFunction (i386 0x001f98dc), the file list's order: the parent entry first; folders before files (after them
// when the directory sort is 2 or 3); folders by name (descending for directory sorts 1 and 3); files by the key (0 name, 1 name
// descending, 2 extension, 3 extension descending), a tie on that going to the order setting the same way. Names and
// extensions compare lower-cased.
bool FileBrowserSortFunction(const cGZWinFileBrowser::FileListEntry* a, const cGZWinFileBrowser::FileListEntry* b,
                             std::uint32_t key, std::uint32_t order, std::uint32_t directories) {
    if (a->type == kFileEntryParent) return true;
    if (b->type == kFileEntryParent) return false;
    const std::uint32_t kindA = a->type & 0xf, kindB = b->type & 0xf;
    if (kindA != kindB) return directories < 2 ? kindA < kindB : kindB < kindA;
    auto lower = [](std::string text) {
        for (char& ch : text) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        return text;
    };
    const std::string nameA = lower(a->name.str()), nameB = lower(b->name.str());
    cRZString extA, extB;
    cRZFile::GetPathExtension(a->name, extA);
    cRZFile::GetPathExtension(b->name, extB);
    const std::string typeA = lower(extA.str()), typeB = lower(extB.str());
    auto by = [&](std::uint32_t how, bool& known) {
        known = true;
        switch (how) {
        case 0: return nameA.compare(nameB) < 0;
        case 1: return nameA.compare(nameB) > 0;
        case 2: return typeA.compare(typeB) < 0;
        case 3: return typeA.compare(typeB) > 0;
        default: known = false; return false;
        }
    };
    bool known = false;
    if (a->type == kFileEntryDirectory) return (directories == 0 || directories == 2) ? nameA.compare(nameB) < 0 : nameA.compare(nameB) > 0;
    if (a->type != kFileEntryFile && a->type != kFileEntryFileAlt) return false;
    if ((nameA == nameB && key < 2) || (typeA == typeB && key >= 2 && key < 4)) return by(order, known);
    return by(key, known);
}
}  // namespace

// The control table (i386 +0xf4..+0x124) and the seams over it.
struct cGZWinFileBrowser::Controls {
    gz::cIGZWinGrid* driveList = nullptr;       // +0xf4  0xbaa55d50
    gz::cIGZWinGrid* driveDropDown = nullptr;   // +0xf8  0xbaa55d51
    gz::cIGZWinBtn* driveButton = nullptr;      // +0xfc  0xbaa55d52
    gz::cIGZWinBtn* parentButton = nullptr;     // +0x100 0xbaa55d53
    gz::cIGZWinBtn* newFolderButton = nullptr;  // +0x104 0xbaa55d54
    gz::cIGZWinGrid* fileList = nullptr;        // +0x108 0xbaa55d55
    gz::cIGZWinTextEdit* fileName = nullptr;    // +0x10c 0xbaa55d56
    gz::cIGZWinCombo* fileType = nullptr;       // +0x110 0xbaa55d57
    gz::cIGZWinBtn* ok = nullptr;               // +0x114 0xbaa55d58
    gz::cIGZWinBtn* cancel = nullptr;           // +0x118 0xbaa55d59
    gz::cIGZWinText* directoryText = nullptr;   // +0x11c 0xbaa55d5a
    gz::cIGZWinText* fileNameText = nullptr;    // +0x120 0xbaa55d5b
    gz::cIGZWinText* fileTypeText = nullptr;    // +0x124 0xbaa55d5c
    GridSeam* driveSeam = nullptr;
    GridSeam* fileSeam = nullptr;
    ComboSeam* comboSeam = nullptr;
    EditSeam* editSeam = nullptr;
};

namespace {
template <class T> void ReleaseControl(T*& control) {
    if (control) control->Release();
    control = nullptr;
}
// The grid's cell format from one of the browser's field formats (the grid's own font when the field has none it can use).
gz::cIGZWinGrid::CellFormat GridFormat(const cGZWinFileBrowser::FieldFormat& field, gz::IWinFont* font) {
    gz::cIGZWinGrid::CellFormat format;
    format.font = font;
    for (int i = 0; i < 6; ++i) format.colors[i] = field.colors[i];
    format.flag = field.flag ? 1 : 0;
    format.halign = static_cast<std::uint8_t>(field.alignment);
    format.valign = static_cast<std::uint8_t>(field.extra);
    return format;
}
}  // namespace

void* cGZWinFileBrowser::GetChildControl(std::uint32_t id) { return GetChildWindowFromID(id); }   // a tail call in the original

// The original keeps one enabled byte per control and, when one is turned off after the controls exist, takes that control
// out (its jump table at 0x008479fc). The controls here are made only by AddControls, which reads the bytes.
void cGZWinFileBrowser::EnableChildControl(std::uint32_t id, bool enable) {
    const std::uint32_t index = id - kFileBrowserCtlDriveList;
    if (index >= 13 || controlEnabled_[index] == enable) return;
    controlEnabled_[index] = enable;
    if (enable || !controls_) return;
    if (cIGZWin* window = GetChildWindowFromID(id)) ChildDelete(window);
}

bool cGZWinFileBrowser::Init() {   // i386 0x001f944c
    if (get_init_flag()) return true;
    gz::cIGZWinCtrlMgr* manager = gz::WinCtrlMgr();
    cGZWin::Init();
    SetW(0x18c);
    SetH(0xec);
    for (int icon = 0; icon < 7; ++icon) LoadDefaultIcon(icon);
    InitDriveList();
    InitKnownInitialDirectory();
    if (currentDir_.Strlen() == 0) currentDir_.str() = defaultDir_.str();
    backgroundColor_ = 0xff7c90ff;
    SetFileListLayout(0, 5, 1);
    if (!winDefaultFont_ && manager) {
        winDefaultFont_ = manager->SystemFont(0x68963c4c);
        if (winDefaultFont_) {
            winDefaultFont_->AddRef();
            if (!defaultFont_) defaultFont_ = winDefaultFont_->AsFont();
            const std::uint32_t height = static_cast<std::uint32_t>(winDefaultFont_->LineHeight(0, 0));   // vslot 0x94
            if (rowHeight_ < height) rowHeight_ = height;
        }
    }
    SetGutters(5, 5, 5);
    SetIconColumnWidth(defaultIconColumnWidth_);
    SetTypeColumnWidth(defaultIconColumnWidth_);
    SetRowHeight(rowHeight_);
    SetLineGrid(false, 0);
    SetColumnGrid(false, 0);
    extraFormat_.extra = 6;   // the icon and drive cells sit in the middle of their rows
    driveFormat_.extra = 6;
    SetHighlightColor(MakeFillColor(0xff, 0xff, 0xff), MakeFillColor(8, 0x24, 0x6b));
    SetOutlineUse(true);
    if (!IsFlagSet(kFBFlag2)) {
        cGZWin::SetFlag(0x20000, true);
        cGZWin::SetFlag(0x40000, true);
    } else {
        cGZWin::SetFlag(0x20000, false);
        cGZWin::SetFlag(0x40000, false);
        cGZWin::SetFlag(0x10000, true);
    }
    for (int which : {2, 3}) {   // the parent and new-folder buttons' pictures (control manager 0x683db4e5 / 0x683db4e6)
        cIGZBuffer* picture = manager ? manager->SystemBMP(which == 2 ? 0x683db4e5 : 0x683db4e6) : nullptr;
        if (picture) picture->AddRef();
        else CreateDefaultButtonBuffer(which, picture);
        SetButtonBuffer(static_cast<std::uint32_t>(which), picture);
        if (picture) picture->Release();
    }
    if (AddControls()) {
        SetCurrentFilterSet(currentFilterSet_);
        LayoutControls();
        UpdatePath();
    }
    dirty_ = false;
    return true;
}

bool cGZWinFileBrowser::Shutdown() {   // i386 0x001f0774
    ClearFileList();
    ClearDirectoryList();
    ClearFilterList();
    fileGrid_ = driveGrid_ = nullptr;
    filterCombo_ = nullptr;
    fileNameEdit_ = nullptr;
    if (controls_) {
        Controls& c = *controls_;
        ReleaseControl(c.driveList); ReleaseControl(c.driveDropDown); ReleaseControl(c.driveButton); ReleaseControl(c.parentButton);
        ReleaseControl(c.newFolderButton); ReleaseControl(c.fileList); ReleaseControl(c.fileName); ReleaseControl(c.fileType);
        ReleaseControl(c.ok); ReleaseControl(c.cancel); ReleaseControl(c.directoryText); ReleaseControl(c.fileNameText);
        ReleaseControl(c.fileTypeText);
        delete c.driveSeam; delete c.fileSeam; delete c.comboSeam; delete c.editSeam;
        delete controls_;
        controls_ = nullptr;
    }
    if (winDefaultFont_) {
        if (defaultFont_ == winDefaultFont_->AsFont()) defaultFont_ = nullptr;
        winDefaultFont_->Release();
        winDefaultFont_ = nullptr;
    }
    for (cIGZBuffer*& icon : icons_) ReleaseControl(icon);
    for (cIGZBuffer*& button : buttons_) ReleaseControl(button);
    ReleaseControl(backgroundImage_);
    for (FieldFormat* f : {&nameFormat_, &typeFormat_, &driveFormat_})
        if (f->font) { f->font->Release(); f->font = nullptr; }
    return cGZWin::Shutdown();
}

bool cGZWinFileBrowser::AddControls() {   // i386 0x001f66be
    delete controls_;
    controls_ = new Controls();
    Controls& c = *controls_;
    cIGZWinMgr* mgr = GetWindowManager();
    gz::cIGZWinCtrlMgr* manager = gz::WinCtrlMgr();
    const std::uint32_t black = NativeColor(0, 0, 0), white = NativeColor(0xff, 0xff, 0xff);
    cIGZFont* font = defaultFont_;
    auto placed = [](cIGZWin* window, std::uint32_t id, const cRZRect& area) {
        window->SetID(id);
        window->SetArea(area);
    };
    if (controlEnabled_[0]) {   // the path list: a one-row list box
        auto* grid = new gz::cGZWinGrid(mgr, 0x19bff);
        grid->AddRef();
        c.driveList = grid;
        placed(grid->AsIGZWin(), kFileBrowserCtlDriveList, kRectDriveList);
        grid->ActLikeAListbox(2, 0, true);
        if (winDefaultFont_) grid->SetDefaultFont(winDefaultFont_);
        grid->SetGridColors(0x40000000, 0x40000000);
        grid->SetBackgroundColor(white);
        grid->SetGutters(1, 1, 1, 1);
        grid->SetOutlineUse(outline_, black);
        grid->SetDefaultFontColor(black, 0);
        grid->SetDefaultFontColor(white, 1);
        grid->ClearFlag(0x800);
        grid->ClearFlag(2);
        grid->ClearFlag(4);
        grid->SetFlag(0x20000);
        grid->AsIGZWin()->SetH(static_cast<int>(rowHeight_) + 2);
        grid->SetCellFormat(-1, -1, GridFormat(driveFormat_, winDefaultFont_));
        ChildAdd(grid->AsIGZWin());
        c.driveSeam = new GridSeam(grid);
        driveGrid_ = c.driveSeam;
    }
    if (controlEnabled_[2]) {   // the drop-down button: the combo's down arrow
        auto* button = new gz::cGZWinBtn(mgr);
        button->AddRef();
        c.driveButton = button;
        placed(button->AsIGZWin(), kFileBrowserCtlDriveButton, kRectDriveButton);
        button->SetBtnFlag(0x20, false);
        cIGZBuffer* arrow = manager ? manager->SystemBMP(0x68963ed8) : nullptr;
        if (arrow) arrow->AddRef();
        else CreateComboDownArrowBuffer(arrow);
        if (arrow) {
            button->SetStyle(2, arrow, arrow->GetBufferArea());
            arrow->Release();
        }
        ChildAdd(button->AsIGZWin());
    }
    if (controlEnabled_[5]) {   // the file list
        auto* grid = new gz::cGZWinGrid(mgr, 0x19bff);
        grid->AddRef();
        c.fileList = grid;
        placed(grid->AsIGZWin(), kFileBrowserCtlFileList, kRectFileList);
        grid->ActLikeAListbox(static_cast<int>(columnCount_), 1, false);
        if (winDefaultFont_) grid->SetDefaultFont(winDefaultFont_);
        grid->SetGridColors(static_cast<int>(columnGrid_), static_cast<int>(lineGrid_));
        grid->SetBackgroundColor(white);
        grid->SetDefaultFontColor(black, 0);
        grid->SetDefaultFontColor(white, 1);
        grid->SetGutters(1, 1, 1, 1);
        grid->SetOutlineUse(outline_, black);
        grid->ClearFlag(2);
        grid->SetFlag(0x20000);
        ChildAdd(grid->AsIGZWin());
        c.fileSeam = new GridSeam(grid);
        fileGrid_ = c.fileSeam;
    }
    for (int i : {3, 4}) {   // the parent and new-folder buttons
        if (!controlEnabled_[i]) continue;
        auto* button = new gz::cGZWinBtn(mgr);
        button->AddRef();
        (i == 3 ? c.parentButton : c.newFolderButton) = button;
        placed(button->AsIGZWin(), i == 3 ? kFileBrowserCtlParentButton : kFileBrowserCtlNewFolderButton, i == 3 ? kRectParentButton : kRectNewFolderButton);
        button->SetBtnFlag(0x20, false);
        if (cIGZBuffer* picture = buttons_[i - 1]) {   // i386 +0x2e0 / +0x2e4: button pictures 2 and 3
            button->SetBuffer(picture);
            button->SetStyle(2, picture, nullptr);
        }
        ChildAdd(button->AsIGZWin());
    }
    if (controlEnabled_[6]) {   // the file-name edit
        auto* edit = new gz::cGZWinTextEdit(mgr, 0x11ff);
        edit->AddRef();
        c.fileName = edit;
        placed(edit->AsIGZWin(), kFileBrowserCtlFileName, kRectFileNameEdit);
        edit->SetFlag(0x200);
        edit->SetFlag(0x800);
        edit->SetFont(font);
        edit->SetFontColor(static_cast<gz::cIGZWinTextEdit::ColorIndex>(0), black);
        edit->SetFontColor(static_cast<gz::cIGZWinTextEdit::ColorIndex>(1), white);
        edit->SetFontColor(static_cast<gz::cIGZWinTextEdit::ColorIndex>(4), white);
        edit->SetFontColor(static_cast<gz::cIGZWinTextEdit::ColorIndex>(5), black);
        ChildAdd(edit->AsIGZWin());
        c.editSeam = new EditSeam(edit);
        fileNameEdit_ = c.editSeam;
    }
    if (controlEnabled_[7]) {   // the file-type combo: one entry per filter set
        auto* combo = new gz::cGZWinCombo(mgr, true);
        combo->AddRef();
        c.fileType = combo;
        placed(combo->AsIGZWin(), kFileBrowserCtlFileType, kRectFileType);
        combo->SetEditable(false);
        combo->SetFont(font);
        combo->AsIGZWin()->SetFillColor(white);
        ChildAdd(combo->AsIGZWin());
        combo->SetFontColor(gz::cIGZWinCombo::kColorText, black);
        combo->SetFontColor(gz::cIGZWinCombo::kColorSelected, white);
        combo->SetHighlightColor(black);
        if (!setDescriptions_.empty()) {
            for (std::size_t i = 0; i < setDescriptions_.size(); ++i) combo->InsertString(setDescriptions_[i], static_cast<int>(i));
            combo->SetSelection(static_cast<int>(currentFilterSet_), false);
        }
        c.comboSeam = new ComboSeam(combo);
        filterCombo_ = c.comboSeam;
    }
    for (int i : {8, 9}) {   // OK and Cancel
        if (!controlEnabled_[i]) continue;
        auto* button = new gz::cGZWinBtn(mgr);
        button->AddRef();
        (i == 8 ? c.ok : c.cancel) = button;
        placed(button->AsIGZWin(), i == 8 ? kFileBrowserCtlOk : kFileBrowserCtlCancel, i == 8 ? kRectOk : kRectCancel);
        button->AsIGZWin()->SetCaption(cRZString(i == 8 ? kOkText : kCancelText));
        button->SetStyle(2, nullptr, nullptr);
        button->SetBtnFlag(0x20, false);
        if (cIGZBuffer* picture = buttons_[i - 8]) button->SetBuffer(picture);   // i386 +0x2d8 / +0x2dc
        ChildAdd(button->AsIGZWin());
    }
    static constexpr struct { int index; std::uint32_t id; const cRZRect* area; const char* text; } kLabels[] = {
        {10, 0xbaa55d5a, &kRectDirectoryText, kDirectoryText}, {11, 0xbaa55d5b, &kRectFileNameText, kFileNameText},
        {12, 0xbaa55d5c, &kRectFileTypeText, kFileTypeText}};
    for (const auto& label : kLabels) {
        if (!controlEnabled_[label.index]) continue;
        auto* text = new gz::cGZWinText(mgr);
        text->AddRef();
        (label.index == 10 ? c.directoryText : label.index == 11 ? c.fileNameText : c.fileTypeText) = text;
        placed(text->AsIGZWin(), label.id, *label.area);
        text->AsIGZWin()->SetCaption(cRZString(label.text));
        text->SetTextColor(black);
        text->SetWinTextFlag(4, false);
        ChildAdd(text->AsIGZWin());
    }
    return true;
}

bool cGZWinFileBrowser::GZPaint() {   // i386 0x001f460c
    if (backgroundOpaque_) {
        auto* context = static_cast<gz::cIGZDrawContext*>(GetDrawContext());
        if (context) {
            if (!backgroundImage_) {
                context->SetColor(backgroundColor_);
                context->Fill(drawArea_);
            } else {
                context->BltTiled(backgroundImage_, *backgroundImage_->GetBufferArea(), drawArea_, 0, 0);
            }
        }
    }
    if (dirty_) {
        LayoutControls();
        UpdatePath();
        dirty_ = false;
    }
    return true;
}

bool cGZWinFileBrowser::DoMessage(cGZMessage& message) {   // i386 0x001f40ac
    const auto senderId = [&message]() -> std::uint32_t {
        auto* grid = reinterpret_cast<gz::cIGZWinGrid*>(message.param1);
        cIGZWin* window = grid ? grid->AsIGZWin() : nullptr;
        return window ? window->GetID() : 0;
    };
    const auto* hit = reinterpret_cast<const std::int32_t*>(message.param2);   // the grid's {result, column, row} / {column, row}
    switch (message.type) {
    case gz::kGZMsgGridDoubleClick:
        if (senderId() == kFileBrowserCtlFileList && hit && static_cast<std::uint32_t>(hit[0]) == kGridRowHit) {
            HandleSelectionDoubleClick(hit[2]);
            HandleFileListDoubleClick(hit[2]);
        }
        break;
    case gz::kGZMsgGridSelectionChanged:
        if (senderId() == kFileBrowserCtlFileList && hit && hit[1] != selectedRow_) HandleSelectionChange(hit[1]);
        break;
    case gz::kGZMsgGridCellChanged: {
        const std::uint32_t id = senderId();
        if (id == 0xbaa55d51) {   // a row of the drop-down: go there, then close it
            if (hit && static_cast<std::uint32_t>(hit[0]) == kGridRowHit) HandleDriveListClick(hit[2]);
            PullDriveListUp();
        } else if (id == kFileBrowserCtlDriveList) {
            if (controls_ && controls_->driveList) controls_->driveList->ClearSelection();
            PullDriveListDown();
        }
        break;
    }
    case gz::kGZMsgGridMouseDown:
        if (senderId() == 0xbaa55d51) PullDriveListUp();
        break;
    case gz::kGZMsgGridKey:
        if (senderId() == 0xbaa55d51) {
            if (message.param2 == kKeyReturn) {
                int column = 0, row = 0;
                if (controls_ && controls_->driveDropDown) controls_->driveDropDown->GetSelection(column, row);
                HandleDriveListClick(row);
                PullDriveListUp();
            } else if (message.param2 == kKeyEscape) {
                PullDriveListUp();
            }
        }
        break;
    case gz::kTextEditMsgChanged:
        if (controls_ && message.param1 == reinterpret_cast<std::uint64_t>(controls_->fileName)) {
            FileBrowserSelection selection;
            GetSelectionInternal(selection);
            cGZMessage changed;
            FillSelectionMessage(changed, kFileBrowserMsgSelectionChanged, selection);
            if (notify_) SendMsg(notify_, changed);
        }
        break;
    case ::kGZMsgCommand:
        if (message.param1 == kCommandFromButton) {
            switch (static_cast<std::uint32_t>(message.param2)) {
            case kFileBrowserCtlDriveButton: PullDriveListDown(); break;
            case kFileBrowserCtlParentButton: GoToParentDirectory(); break;
            case kFileBrowserCtlNewFolderButton: CreateNewDirectory(); break;
            case kFileBrowserCtlOk:
            case kFileBrowserCtlCancel:
                if (notify_) SendMsg(notify_, message);   // the owner decides
                break;
            default: break;
            }
        } else if (message.param1 == kCommandFromCombo && message.param2 == kFileBrowserCtlFileType && controls_ && controls_->fileType) {
            const int set = controls_->fileType->GetSelection();
            if (set != static_cast<int>(currentFilterSet_)) SetCurrentFilterSet(static_cast<std::uint32_t>(set));
        }
        break;
    default:
        break;
    }
    return cGZWin::DoMessage(message);
}

// The path pop-up: a list box under the path list with one row per entry (indented by its depth), the current one selected.
bool cGZWinFileBrowser::PullDriveListDown() {   // i386 0x001f4928
    if (!controls_ || !controls_->driveList) return false;
    Controls& c = *controls_;
    if (!c.driveDropDown) {
        auto* grid = new gz::cGZWinGrid(GetWindowManager(), 0x19bff);
        grid->AddRef();
        c.driveDropDown = grid;
    }
    gz::cIGZWinGrid* grid = c.driveDropDown;
    const std::uint32_t count = static_cast<std::uint32_t>(drives_.size());
    const bool scrolls = driveListSize_ < count;
    const std::uint32_t shown = scrolls ? driveListSize_ : count;
    cIGZWin* window = grid->AsIGZWin();
    window->SetID(0xbaa55d51);
    grid->ActLikeAListbox(driveRows_ + 8, 1, false);
    if (winDefaultFont_) grid->SetDefaultFont(winDefaultFont_);
    grid->SetGridColors(0x40000000, 0x40000000);
    grid->SetBackgroundColor(MakeFillColor(0xff, 0xff, 0xff));
    grid->SetGutters(1, 1, 1, 1);
    grid->SetOutlineUse(outline_, 0);
    grid->ClearFlag(0x800);
    grid->ClearFlag(2);
    grid->SetFlag(0x20000);
    grid->SetFlag(0x80000);
    window->SetH(static_cast<int>(shown * rowHeight_ + 2));
    cIGZWin* list = c.driveList->AsIGZWin();
    window->SetW(list->GetW());
    window->GZWinMoveTo(list->GetL(), list->GetB() - 1);
    grid->SetColumnWidth(0, driveRows_, static_cast<int>((static_cast<std::uint32_t>(columns_[0].width) * 9) >> 4));
    grid->SetColumnWidth(driveRows_, 1, 300);
    int row = 0;
    for (DriveListEntry* entry : drives_) {
        grid->SetCellFormat(-1, row, GridFormat(driveFormat_, winDefaultFont_));
        if (entry->icon) {
            auto* picture = new WinBufferOfGZBuffer(entry->icon);
            grid->SetCellBitmap(entry->row, row, picture, 1);
            picture->Release();
            grid->SetCellFormat(entry->row, row, GridFormat(extraFormat_, winDefaultFont_));
        }
        int width = window->GetW() - (entry->row + 1) * columns_[0].width - 2;
        if (scrolls) width -= static_cast<int>(scrollBarWidth_);
        cRZString name(entry->name);
        FitStringIntoWidth(name, width, driveFormat_.font ? driveFormat_.font : defaultFont_);
        grid->SetCellTextValue(entry->row + 2, row, name.Data(), name.Strlen(), 1, 0);
        ++row;
    }
    grid->SetRowHeight(0, static_cast<int>(count), static_cast<int>(rowHeight_));
    ChildAdd(window);
    grid->ScrollToRow(0);
    grid->AddCellToSelection(0, driveIndex_, true);
    grid->Refresh();
    if (!grid->IsCellVisible(0, driveIndex_)) grid->ScrollToRow(driveIndex_ - static_cast<int>(shown) + 1);
    if (cIGZWinMgr* manager = GetWindowManager()) manager->GZSetFocus(window);
    grid->MakeDropDown();
    return true;
}

// The path list: the entries below the roots go, then the current directory's parts follow the root it is on, deepest last.
bool cGZWinFileBrowser::UpdateDirectoryList() {   // i386 0x001f8c82
    for (auto it = drives_.begin(); it != drives_.end();) {
        if ((*it)->row != 0) {
            delete *it;
            it = drives_.erase(it);
        } else {
            ++it;
        }
    }
    driveRows_ = 2;
    driveIndex_ = 0;
    DriveListEntry* current = nullptr;
    auto lowerLeft2 = [](const std::string& s) {
        std::string left = s.substr(0, 2);
        for (char& ch : left) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        return left;
    };
    auto it = drives_.begin();
    for (; it != drives_.end(); ++it, ++driveIndex_)
        if (lowerLeft2((*it)->name.str()) == lowerLeft2(currentDir_.str())) break;
    if (it != drives_.end()) {
        current = *it;
        auto insertAt = std::next(it);
        int count = 0x30;
        std::unique_ptr<char[][256]> parts(new char[0x30][256]);   // the original's 0x3000-byte buffer
        SplitDirectory(currentDir_.ToChar(), parts.get(), count);
        for (int i = count - 2; i >= 0; --i) {
            std::string part = parts[i];
            if (!part.empty() && part.back() == '/') part.pop_back();
            auto* entry = new DriveListEntry();
            entry->name.str() = part;
            entry->kind = 5;
            entry->icon = icons_[1];
            entry->row = count - 1 - i;
            drives_.insert(insertAt, entry);
            current = entry;
            ++driveRows_;
            ++driveIndex_;
        }
    }
    if (current && controls_ && controls_->driveList) {
        gz::cIGZWinGrid* grid = controls_->driveList;
        grid->ClearSelection();
        if (current->icon) {
            auto* picture = new WinBufferOfGZBuffer(current->icon);
            grid->SetCellBitmap(0, 0, picture, 1);
            picture->Release();
        }
        grid->SetCellFormat(0, 0, GridFormat(extraFormat_, winDefaultFont_));
        if (current->icon) grid->SetColumnWidth(0, 1, static_cast<int>(current->icon->Width()) + 2);
        cRZString name(current->name);
        FitStringIntoWidth(name, grid->AsIGZWin()->GetW() - columns_[0].width - 3, driveFormat_.font ? driveFormat_.font : defaultFont_);
        grid->SetCellTextValue(1, 0, name.Data(), name.Strlen(), 1, 0);
        grid->SetCellFormat(1, 0, GridFormat(driveFormat_, winDefaultFont_));
    }
    return true;
}

// The file list: the parent entry (when not at the top and the flag asks), the folders, then the files that match the current
// filter set, sorted; the default selection (by kind and name) is selected and scrolled into view.
bool cGZWinFileBrowser::UpdateFileList() {   // i386 0x001fa92c
    if (!controls_ || !controls_->fileList) return false;
    gz::cIGZWinGrid* grid = controls_->fileList;
    cRZDirectory directory(currentDir_, true, false, false);
    grid->ClearSelection();
    grid->ClearAllCells();
    ClearFileList();
    if (IsFlagSet(kFBShowDirectories)) {
        std::list<cRZString> folders;
        directory.SetNewDirectoryEntryFilter(cRZString(kAllFiles), true);
        directory.ReadDirectoryDirectoryEntriesIntoStringList(folders, 0);
        cRZDirectory::AlphabetizeEntryList(folders);
        int depth = 2;
        char parts[2][256];
        SplitDirectory(currentDir_.ToChar(), parts, depth);
        const bool belowTop = depth > 1;
        if (belowTop && IsFlagSet(kFBShowParent)) {
            auto* entry = new FileListEntry();
            entry->type = kFileEntryParent;
            entry->name = parentText_;
            files_.push_back(entry);
        }
        if (controls_->parentButton) controls_->parentButton->AsIGZWin()->SetFlag(2, belowTop);   // enabled only below the top
        for (const cRZString& folder : folders) {
            auto* entry = new FileListEntry();
            entry->type = kFileEntryDirectory;
            entry->name = folder;
            files_.push_back(entry);
        }
    }
    if (IsFlagSet(kFBShowFiles)) {
        std::list<cRZString> names;
        directory.SetNewDirectoryEntryFilter(cRZString(kAllFiles), false);
        directory.ReadDirectoryFileEntriesIntoStringList(names);
        for (const cRZString& name : names) {
            bool keep = true;
            if (currentFilterSet_ < filterSets_.size() && !filterSets_[currentFilterSet_].empty()) {
                keep = false;
                for (const FilterListEntry* filter : filterSets_[currentFilterSet_])
                    if (WildcardMatch(name, filter->pattern, caseSensitiveFilters_)) { keep = true; break; }
            }
            if (!keep) continue;
            auto* entry = new FileListEntry();
            entry->type = kFileEntryFile;
            cRZString file, unusedDirectory;
            cRZDirectory::SplitDirectoryPath(name, file, unusedDirectory);
            entry->name = file.Strlen() ? file : name;
            entry->icon = nullptr;
            files_.push_back(entry);
        }
    }
    std::sort(files_.begin(), files_.end(), [this](const FileListEntry* a, const FileListEntry* b) {
        return FileBrowserSortFunction(a, b, static_cast<std::uint32_t>(fileSortKey_), static_cast<std::uint32_t>(fileSortOrder_),
                                       static_cast<std::uint32_t>(dirSort_));
    });
    // The name column takes what the other columns and the scroll bar leave.
    int nameWidth = grid->AsIGZWin()->GetW() - 2;
    if (grid->AsIGZWin()->GetH() / static_cast<int>(std::max<std::uint32_t>(rowHeight_, 1)) < static_cast<int>(files_.size()))
        nameWidth -= static_cast<int>(scrollBarWidth_);
    if (columns_[0].enabled) nameWidth -= columns_[0].width;
    if (columns_[5].enabled) nameWidth -= columns_[5].width;
    if (columns_[2].enabled) nameWidth -= columns_[2].width;
    columns_[1].width = nameWidth;
    for (int column : {0, 5, 1, 2})
        if (columns_[column].enabled) grid->SetColumnWidth(columns_[column].position, 1, columns_[column].width);
    int selectRow = 0;
    bool found = false;
    auto sameName = [](const cRZString& a, const cRZString& b) {
        std::string x = a.str(), y = b.str();
        for (char& ch : x) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        for (char& ch : y) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        return x == y;
    };
    for (int row = 0; row < static_cast<int>(files_.size()); ++row) {
        const FileListEntry* entry = files_[static_cast<std::size_t>(row)];
        grid->SetCellFormat(columns_[5].position, row, GridFormat(extraFormat_, winDefaultFont_));
        cIGZBuffer* icon = nullptr;
        if (entry->type == kFileEntryParent) {
            icon = icons_[0];
        } else {
            if (entry->type == kFileEntryDirectory && defaultSelKind_ == 1 && !found &&
                (defaultSelName_.Strlen() == 0 || sameName(entry->name, defaultSelName_))) {
                found = true;
                selectRow = row;
            }
            if (defaultSelKind_ == 2 && !found && (defaultSelName_.Strlen() == 0 || sameName(entry->name, defaultSelName_))) {
                found = true;
                selectRow = row;
            }
            icon = entry->type == kFileEntryDirectory ? icons_[1] : (entry->icon ? entry->icon : icons_[2]);
        }
        if (columns_[0].enabled) {
            if (icon) {
                auto* picture = new WinBufferOfGZBuffer(icon);
                grid->SetCellBitmap(columns_[0].position, row, picture, 1);
                picture->Release();
            }
            grid->SetCellFormat(columns_[0].position, row, GridFormat(extraFormat_, winDefaultFont_));
        }
        if (columns_[2].enabled) {
            if (entry->type == kFileEntryFile || entry->type == kFileEntryFileAlt) {
                cRZString extension;
                cRZFile::GetPathExtension(entry->name, extension);
                if (extension.Strlen() > 1 && extension.str()[0] == '.') extension.str().erase(0, 1);
                extension.MakeLower();
                FitStringIntoWidth(extension, columns_[2].width - 2, typeFormat_.font ? typeFormat_.font : defaultFont_);
                grid->SetCellTextValue(columns_[2].position, row, extension.Data(), extension.Strlen(), 1, 0);
            }
            grid->SetCellFormat(columns_[2].position, row, GridFormat(typeFormat_, winDefaultFont_));
        }
        cRZString name(entry->name);
        FitStringIntoWidth(name, columns_[1].width - 2, nameFormat_.font ? nameFormat_.font : defaultFont_);
        grid->SetCellTextValue(columns_[1].position, row, name.Data(), name.Strlen(), 1, 0);
        grid->SetCellFormat(columns_[1].position, row, GridFormat(nameFormat_, winDefaultFont_));
    }
    grid->SetRowHeight(0, static_cast<int>(files_.size()), static_cast<int>(rowHeight_));
    grid->ScrollToRow(0);
    grid->AddCellToSelection(0, selectRow, true);
    grid->Refresh();
    if (!grid->IsCellVisible(0, selectRow)) grid->SetFirstVisibleCell(0, selectRow);
    if (!files_.empty()) HandleSelectionChange(selectRow);
    return true;
}

// The icon sheet (control manager picture 0xa8963eea): icon `which` is the 18 x 17 cell `which` of it, magenta transparent.
bool cGZWinFileBrowser::LoadDefaultIcon(int which) {   // i386 0x001f6270
    cIGZBuffer* icon = NewBuffer(0x12, 0x11);
    if (!icon) return false;
    gz::cIGZWinCtrlMgr* manager = gz::WinCtrlMgr();
    cIGZBuffer* sheet = manager ? manager->SystemBMP(0xa8963eea) : nullptr;
    if (sheet) {
        const cRZRect source{which * 0x12, 0, which * 0x12 + 0x12, 0x11}, target{0, 0, 0x12, 0x11};
        if (icon->Lock(static_cast<cIGZBuffer::eLockFlags>(0x8010))) {
            icon->Blt(sheet, source, target, nullptr);
            icon->Unlock(static_cast<cIGZBuffer::eLockFlags>(0x8010));
        }
        icon->SetTransparency(MakeFillColor(0xff, 0, 0xff));
    }
    else {
        const cRZRect area{0, 0, 0x12, 0x11};
        CreateDefaultIcon(which, icon, &area);
    }
    SetIconBuffer(static_cast<std::uint32_t>(which), icon);
    icon->Release();
    return true;
}

// The icons drawn when the sheet is missing (Windows 0x0099ef11): `area` filled magenta (transparent), then icon `which`
// (0..6) in lines and fills, each group under its own lock; icon 5 adds a circle outline and a filled ellipse with a
// transparent pixel in its middle. Other values draw nothing.
bool cGZWinFileBrowser::CreateDefaultIcon(int which, cIGZBuffer* icon, const cRZRect* area) {   // i386 0x001f0aec
    if (!icon) return true;
    const std::uint32_t magenta = MakeFillColor(0xff, 0, 0xff), black = MakeFillColor(0, 0, 0),
                        yellow = MakeFillColor(0xff, 0xf8, 0x90), lightMauve = MakeFillColor(0xbf, 0xb8, 0xbf),
                        darkMauve = MakeFillColor(0x7f, 0x78, 0x7f), darkGray = MakeFillColor(0x70, 0x70, 0x70),
                        silver = MakeFillColor(0xaf, 0xb0, 0xaf), white = MakeFillColor(0xff, 0xff, 0xff);
    constexpr auto kFillLock = static_cast<cIGZBuffer::eLockFlags>(0x8001);
    constexpr auto kLineLock = static_cast<cIGZBuffer::eLockFlags>(0x8004);
    constexpr auto kCircleLock = static_cast<cIGZBuffer::eLockFlags>(0x8200);
    constexpr auto kEllipseLock = static_cast<cIGZBuffer::eLockFlags>(0x8100);
    if (icon->Lock(kFillLock)) {
        icon->Fill(magenta, area);
        icon->Unlock(kFillLock);
    }
    icon->SetTransparency(magenta);
    switch (which) {
        case 0:
            if (icon->Lock(kFillLock)) {
                icon->Fill(yellow, 1, 4, 16, 15, nullptr);
                icon->Unlock(kFillLock);
            }
            if (!icon->Lock(kLineLock)) return true;
            Line(icon, 1, 4, 15, 4, black);
            Line(icon, 1, 5, 1, 14, black);
            Line(icon, 2, 14, 15, 14, black);
            Line(icon, 15, 5, 15, 13, black);
            Line(icon, 3, 3, 8, 3, yellow);
            Line(icon, 3, 2, 8, 2, black);
            Line(icon, 2, 3, 2, 4, black);
            Line(icon, 9, 3, 9, 4, black);
            Line(icon, 6, 6, 6, 12, black);
            Line(icon, 7, 12, 12, 12, black);
            Line(icon, 5, 7, 7, 7, black);
            Line(icon, 4, 8, 8, 8, black);
            icon->Unlock(kLineLock);
            break;
        case 1:
            if (icon->Lock(kFillLock)) {
                icon->Fill(yellow, 1, 4, 16, 15, nullptr);
                icon->Unlock(kFillLock);
            }
            if (!icon->Lock(kLineLock)) return true;
            Line(icon, 1, 4, 15, 4, black);
            Line(icon, 1, 5, 1, 14, black);
            Line(icon, 2, 14, 15, 14, black);
            Line(icon, 15, 5, 15, 13, black);
            Line(icon, 3, 3, 8, 3, yellow);
            Line(icon, 3, 2, 8, 2, black);
            Line(icon, 2, 3, 2, 4, black);
            Line(icon, 9, 3, 9, 4, black);
            icon->Unlock(kLineLock);
            break;
        case 2:
            if (icon->Lock(kFillLock)) {
                icon->Fill(white, 4, 2, 14, 15, nullptr);
                icon->Unlock(kFillLock);
            }
            if (!icon->Lock(kLineLock)) return true;
            Line(icon, 3, 16, 15, 16, black);
            Line(icon, 15, 15, 15, 4, black);
            Line(icon, 12, 4, 14, 4, black);
            Line(icon, 4, 15, 14, 15, lightMauve);
            Line(icon, 14, 14, 14, 5, lightMauve);
            Line(icon, 12, 2, 12, 3, lightMauve);
            Line(icon, 3, 2, 3, 15, darkMauve);
            Line(icon, 3, 1, 11, 1, darkMauve);
            Line(icon, 12, 1, 14, 3, darkMauve);
            icon->Unlock(kLineLock);
            break;
        case 3:
            if (icon->Lock(kFillLock)) {
                icon->Fill(silver, 3, 5, 15, 11, nullptr);
                icon->Unlock(kFillLock);
            }
            if (!icon->Lock(kLineLock)) return true;
            Line(icon, 2, 12, 14, 12, black);
            Line(icon, 15, 11, 15, 11, black);
            Line(icon, 16, 10, 16, 5, black);
            Line(icon, 3, 4, 15, 4, darkGray);
            Line(icon, 15, 5, 15, 10, darkGray);
            Line(icon, 2, 11, 14, 11, darkGray);
            Line(icon, 1, 6, 1, 11, darkGray);
            Line(icon, 2, 5, 2, 5, darkGray);
            Line(icon, 3, 9, 12, 9, darkGray);
            Line(icon, 2, 6, 13, 6, white);
            Line(icon, 3, 10, 12, 10, white);
            Line(icon, 14, 6, 14, 10, MakeFillColor(0x90, 0x90, 0x90));
            Line(icon, 2, 7, 2, 10, MakeFillColor(0xd0, 0xd0, 0xd0));
            Line(icon, 11, 7, 11, 7, MakeFillColor(0x0, 0xc8, 0x0));
            Line(icon, 12, 7, 12, 7, MakeFillColor(0x0, 0x78, 0x0));
            icon->Unlock(kLineLock);
            break;
        case 4:
            if (icon->Lock(kFillLock)) {
                icon->Fill(silver, 3, 3, 15, 9, nullptr);
                icon->Unlock(kFillLock);
            }
            if (!icon->Lock(kLineLock)) return true;
            Line(icon, 2, 10, 14, 10, black);
            Line(icon, 15, 9, 15, 9, black);
            Line(icon, 16, 9, 16, 3, black);
            Line(icon, 3, 2, 15, 2, darkGray);
            Line(icon, 15, 3, 15, 8, darkGray);
            Line(icon, 2, 9, 14, 9, darkGray);
            Line(icon, 1, 4, 1, 9, darkGray);
            Line(icon, 2, 3, 2, 3, darkGray);
            Line(icon, 3, 7, 12, 7, darkGray);
            Line(icon, 2, 4, 13, 4, white);
            Line(icon, 3, 8, 12, 8, white);
            Line(icon, 14, 4, 14, 8, MakeFillColor(0x90, 0x90, 0x90));
            Line(icon, 2, 5, 2, 8, MakeFillColor(0xd0, 0xd0, 0xd0));
            Line(icon, 11, 5, 11, 5, MakeFillColor(0x0, 0xc8, 0x0));
            Line(icon, 12, 5, 12, 5, MakeFillColor(0x0, 0x78, 0x0));
            Line(icon, 8, 10, 9, 10, black);
            Line(icon, 9, 11, 9, 11, black);
            Line(icon, 1, 13, 6, 13, black);
            Line(icon, 11, 13, 16, 13, black);
            Line(icon, 7, 14, 9, 14, black);
            Line(icon, 10, 12, 10, 14, black);
            Line(icon, 8, 11, 8, 11, lightMauve);
            Line(icon, 1, 12, 6, 12, lightMauve);
            Line(icon, 11, 12, 16, 12, lightMauve);
            Line(icon, 7, 12, 8, 12, MakeFillColor(0x0, 0x78, 0x0));
            Line(icon, 9, 12, 9, 13, MakeFillColor(0x0, 0x78, 0x0));
            Line(icon, 7, 13, 7, 13, MakeFillColor(0xff, 0xff, 0x0));
            icon->Unlock(kLineLock);
            break;
        case 5:
            if (icon->Lock(kLineLock)) {
                Line(icon, 2, 15, 14, 15, black);
                Line(icon, 15, 14, 15, 14, black);
                Line(icon, 16, 13, 16, 10, black);
                Line(icon, 2, 9, 15, 9, darkGray);
                Line(icon, 15, 10, 15, 13, darkGray);
                Line(icon, 2, 14, 14, 14, darkGray);
                Line(icon, 1, 10, 1, 14, darkGray);
                Line(icon, 3, 12, 12, 12, darkGray);
                Line(icon, 3, 10, 13, 10, white);
                Line(icon, 2, 10, 2, 13, white);
                Line(icon, 5, 13, 12, 13, white);
                Line(icon, 14, 10, 14, 13, MakeFillColor(0x90, 0x90, 0x90));
                Line(icon, 3, 11, 12, 11, MakeFillColor(0xaf, 0xaf, 0xaf));
                Line(icon, 13, 11, 13, 13, MakeFillColor(0xaf, 0xaf, 0xaf));
                Line(icon, 3, 13, 3, 13, MakeFillColor(0x0, 0xf8, 0x0));
                Line(icon, 4, 13, 4, 13, MakeFillColor(0x0, 0x78, 0x0));
                icon->Unlock(kLineLock);
            }
            if (icon->Lock(kCircleLock)) {
                RZDrawDrawCircle(icon, 4, 1, 16, 13, black, 1);
                icon->Unlock(kCircleLock);
            }
            if (icon->Lock(kEllipseLock)) {
                FillEllipse(icon, 5, 2, 15, 12, MakeFillColor(0xbf, 0xbf, 0xbf));
                icon->Unlock(kEllipseLock);
            }
            if (!icon->Lock(kLineLock)) return true;
            Line(icon, 10, 7, 10, 7, magenta);
            Line(icon, 9, 7, 9, 7, black);
            Line(icon, 10, 6, 10, 6, black);
            Line(icon, 11, 7, 11, 7, black);
            Line(icon, 10, 8, 10, 8, black);
            icon->Unlock(kLineLock);
            break;
        case 6:
            if (!icon->Lock(kLineLock)) return true;
            Line(icon, 2, 15, 14, 15, black);
            Line(icon, 15, 14, 15, 14, black);
            Line(icon, 16, 13, 16, 10, black);
            Line(icon, 2, 9, 15, 9, darkGray);
            Line(icon, 15, 10, 15, 13, darkGray);
            Line(icon, 2, 14, 14, 14, darkGray);
            Line(icon, 1, 10, 1, 14, darkGray);
            Line(icon, 3, 12, 12, 12, darkGray);
            Line(icon, 3, 10, 13, 10, white);
            Line(icon, 2, 10, 2, 13, white);
            Line(icon, 5, 13, 12, 13, white);
            Line(icon, 14, 10, 14, 13, MakeFillColor(0x90, 0x90, 0x90));
            Line(icon, 3, 11, 12, 11, MakeFillColor(0xaf, 0xaf, 0xaf));
            Line(icon, 13, 11, 13, 13, MakeFillColor(0xaf, 0xaf, 0xaf));
            Line(icon, 3, 13, 3, 13, MakeFillColor(0x0, 0xf8, 0x0));
            Line(icon, 4, 13, 4, 13, MakeFillColor(0x0, 0x78, 0x0));
            Line(icon, 9, 2, 9, 8, darkGray);
            Line(icon, 10, 1, 15, 1, darkGray);
            Line(icon, 16, 2, 16, 8, black);
            Line(icon, 10, 9, 15, 9, black);
            Line(icon, 10, 6, 15, 6, silver);
            Line(icon, 10, 7, 10, 8, silver);
            Line(icon, 15, 7, 15, 8, silver);
            Line(icon, 11, 7, 14, 7, darkMauve);
            Line(icon, 11, 7, 14, 7, darkMauve);
            Line(icon, 11, 8, 11, 8, darkMauve);
            Line(icon, 14, 8, 14, 8, darkMauve);
            Line(icon, 12, 8, 12, 8, black);
            Line(icon, 15, 4, 15, 4, black);
            icon->Unlock(kLineLock);
            break;
        default:
            break;
    }
    return true;
}

// The drop-down arrow: four black down-pointing triangles on magenta, 16 pixels apart.
bool cGZWinFileBrowser::CreateComboDownArrowBuffer(cIGZBuffer*& out) {   // i386 0x001f644e
    out = NewBuffer(0x40, 0xf);
    if (!out) return false;
    const std::uint32_t black = MakeFillColor(0, 0, 0), magenta = MakeFillColor(0xff, 0, 0xff);
    const cRZRect all{0, 0, 0x40, 0xf};
    if (out->Lock(static_cast<cIGZBuffer::eLockFlags>(0x8001))) {
        out->Fill(magenta, &all);
        out->Unlock(static_cast<cIGZBuffer::eLockFlags>(0x8001));
    }
    out->SetTransparency(magenta);
    for (int x = 4; x != 0x44; x += 0x10) {
        if (!out->Lock(static_cast<cIGZBuffer::eLockFlags>(0x8004))) continue;
        Line(out, x, 5, x + 7, 5, black);
        Line(out, x + 1, 6, x + 6, 6, black);
        Line(out, x + 2, 7, x + 5, 7, black);
        Line(out, x + 3, 8, x + 4, 8, black);
        out->Unlock(static_cast<cIGZBuffer::eLockFlags>(0x8004));
    }
    return true;
}

// The parent-folder (2) and new-folder (3) button pictures: a 84 x 22 strip of four 21-pixel states (the first gray, the
// others a pale yellow folder), framed white and gray on the last state, magenta transparent.
bool cGZWinFileBrowser::CreateDefaultButtonBuffer(int which, cIGZBuffer*& out) {   // i386 0x001f4f76
    out = NewBuffer(0x54, 0x16);
    if (!out) return false;
    const std::uint32_t darkGray = MakeFillColor(0x7d, 0x7d, 0x7d), lightGray = MakeFillColor(0xaa, 0xaa, 0xaa),
                        magenta = MakeFillColor(0xff, 0, 0xff), white = MakeFillColor(0xff, 0xff, 0xff), shadow = MakeFillColor(100, 100, 100);
    const cRZRect all{0, 0, 0x54, 0x16};
    auto fill = [&](std::uint32_t color, int l, int t, int r, int b) {
        if (out->Lock(static_cast<cIGZBuffer::eLockFlags>(0x8001))) {
            out->Fill(color, l, t, r, b, nullptr);
            out->Unlock(static_cast<cIGZBuffer::eLockFlags>(0x8001));
        }
    };
    if (out->Lock(static_cast<cIGZBuffer::eLockFlags>(0x8001))) {
        out->Fill(magenta, &all);
        out->Unlock(static_cast<cIGZBuffer::eLockFlags>(0x8001));
    }
    out->SetTransparency(magenta);
    if (out->Lock(static_cast<cIGZBuffer::eLockFlags>(0x8004))) {   // the pressed state's frame
        Line(out, 0x3f, 0, 0x3f, 0x14, white);
        Line(out, 0x40, 0, 0x52, 0, white);
        Line(out, 0x3f, 0x15, 0x53, 0x15, shadow);
        Line(out, 0x53, 0, 0x53, 0x14, shadow);
        out->Unlock(static_cast<cIGZBuffer::eLockFlags>(0x8004));
    }
    const std::uint32_t black = MakeFillColor(0, 0, 0), yellow = MakeFillColor(0xff, 0xf8, 0x90);
    if (which == 2) {   // a folder with an up arrow
        fill(lightGray, 4, 7, 0x11, 0x10);
        if (out->Lock(static_cast<cIGZBuffer::eLockFlags>(0x8004))) {
            Line(out, 3, 6, 0x10, 6, darkGray); Line(out, 3, 6, 3, 0x10, darkGray); Line(out, 3, 0x10, 0x11, 0x10, darkGray);
            Line(out, 0x11, 7, 0x11, 0x10, darkGray); Line(out, 8, 8, 8, 0xd, darkGray); Line(out, 9, 0xd, 0xd, 0xd, darkGray);
            Line(out, 7, 9, 9, 9, darkGray); Line(out, 6, 10, 10, 10, darkGray); Line(out, 5, 5, 9, 5, lightGray);
            Line(out, 4, 5, 4, 6, darkGray); Line(out, 10, 5, 10, 6, darkGray); Line(out, 5, 4, 9, 4, darkGray);
            out->Unlock(static_cast<cIGZBuffer::eLockFlags>(0x8004));
        }
        for (int right = 0x26, left = 0x19; right != 0x7a; right += 0x15, left += 0x15) {
            fill(yellow, left, 7, right, 0x10);
            if (!out->Lock(static_cast<cIGZBuffer::eLockFlags>(0x8004))) continue;
            const int a = right - 0xe, b = right - 8, c = right - 7;
            Line(out, a, 6, right - 1, 6, black); Line(out, a, 6, a, 0x10, black); Line(out, a, 0x10, right, 0x10, black);
            Line(out, right, 7, right, 0x10, black); Line(out, right - 9, 8, right - 9, 0xd, black); Line(out, b, 0xd, right - 4, 0xd, black);
            Line(out, right - 10, 9, b, 9, black); Line(out, right - 0xb, 10, c, 10, black); Line(out, right - 0xc, 5, b, 5, yellow);
            Line(out, left, 5, left, 6, black); Line(out, c, 5, c, 6, black); Line(out, right - 0xc, 4, b, 4, black);
            out->Unlock(static_cast<cIGZBuffer::eLockFlags>(0x8004));
        }
    } else if (which == 3) {   // a folder with a spark
        fill(lightGray, 4, 9, 0xe, 0x10);
        if (out->Lock(static_cast<cIGZBuffer::eLockFlags>(0x8004))) {
            Line(out, 3, 8, 0xd, 8, darkGray); Line(out, 3, 9, 3, 0x10, darkGray); Line(out, 4, 0x10, 0xe, 0x10, darkGray);
            Line(out, 0xe, 9, 0xe, 0xf, darkGray); Line(out, 5, 7, 8, 7, lightGray); Line(out, 4, 7, 4, 8, darkGray);
            Line(out, 5, 6, 8, 6, darkGray); Line(out, 9, 7, 9, 8, darkGray); Line(out, 0xd, 7, 0xb, 5, darkGray);
            Line(out, 0xe, 6, 0xe, 6, darkGray); Line(out, 0xe, 4, 0xe, 4, darkGray); Line(out, 0xe, 2, 0xe, 2, darkGray);
            Line(out, 0xf, 7, 0x11, 5, darkGray); Line(out, 0x10, 8, 0x10, 8, darkGray); Line(out, 0x12, 8, 0x12, 8, darkGray);
            Line(out, 0xf, 9, 0x11, 0xb, darkGray);
            out->Unlock(static_cast<cIGZBuffer::eLockFlags>(0x8004));
        }
        for (int left = 0x19, right = 0x23; left != 0x6d; left += 0x15, right += 0x15) {
            fill(yellow, left, 9, right, 0x10);
            if (!out->Lock(static_cast<cIGZBuffer::eLockFlags>(0x8004))) continue;
            Line(out, left - 1, 8, left + 9, 8, black); Line(out, left - 1, 9, left - 1, 0x10, black); Line(out, left, 0x10, right, 0x10, black);
            Line(out, right, 9, right, 0xf, black); Line(out, left + 1, 7, left + 4, 7, yellow); Line(out, left, 7, left, 8, black);
            Line(out, left + 1, 6, left + 4, 6, black); Line(out, left + 5, 7, left + 5, 8, black); Line(out, left + 9, 7, left + 7, 5, black);
            Line(out, right, 6, right, 6, black); Line(out, right, 4, right, 4, black); Line(out, right, 2, right, 2, black);
            Line(out, left + 0xb, 7, left + 0xd, 5, black); Line(out, left + 0xc, 8, left + 0xc, 8, black);
            Line(out, left + 0xe, 8, left + 0xe, 8, black); Line(out, left + 0xb, 9, left + 0xd, 0xb, black);
            out->Unlock(static_cast<cIGZBuffer::eLockFlags>(0x8004));
        }
    }
    return true;
}
