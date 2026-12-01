// A recording cIGZWinFileBrowser for dialog tests (the real cGZWinFileBrowser needs the whole control set).
#pragma once
#include <cstdio>
#include <string>
#include <vector>

#include "fake_winmgr2.h"
#include "gz/WinFileBrowser.h"

struct FakeFileBrowser final : cIGZWinFileBrowser {
    cGZWin* window; int refs = 1;
    std::vector<std::string> filters, calls; std::string defaultDir, currentDir = "/tmp/cur", filterSetText; std::uint32_t set = 99;
    std::vector<std::uint32_t> filterIds, filterSets;
    FileBrowserSelection selection; cRZString selPath{"x"};
    explicit FakeFileBrowser(cGZWin* w) : window(w) {}
    template <typename... A> void Note(const char* format, A... args) {
        char line[256];
        std::snprintf(line, sizeof line, format, args...);
        calls.push_back(line);
    }
    bool QueryInterface(std::uint32_t, void**) override { return false; }
    std::uint32_t AddRef() override { return ++refs; }
    std::uint32_t Release() override { return --refs; }
    cIGZWin* AsIGZWin() override { return window; }
    void EndDialog(std::uint32_t) override {}
    void SetFlag(int) override {}
    void SetFlags(int) override {}
    void ClearFlag(int) override {}
    bool IsFlagSet(int) override { return false; }
    int GetFlags() override { return 0; }
    void* GetChildControl(std::uint32_t) override { return nullptr; }
    void EnableChildControl(std::uint32_t, bool) override {}
    void SetIconBuffer(std::uint32_t, cIGZBuffer*) override {}
    void SetButtonBuffer(std::uint32_t, cIGZBuffer*) override {}
    bool GetDefaultDirectoryLocation(cIGZString& out) const override { out.AssignFromCString(defaultDir.c_str()); return true; }
    bool SetDefaultDirectoryLocation(const cIGZString& p) override { defaultDir = p.ToChar(); calls.push_back("setdefault"); return true; }
    bool GetCurrentDirectoryLocation(cIGZString& out) const override { out.AssignFromCString(currentDir.c_str()); return true; }
    bool SetCurrentDirectoryLocation(const cIGZString& p) override { currentDir = p.ToChar(); calls.push_back("setcurrent"); return true; }
    bool GetSelection(FileBrowserSelection& out) override { out = selection; return true; }
    bool SetSelection(const cIGZString&) override { return true; }
    bool GetFilter(std::uint32_t, cIGZString&, cIGZBuffer*&, std::uint32_t&, std::uint32_t) const override { return false; }
    bool AddFilter(const cIGZString& p, cIGZBuffer*, std::uint32_t id, std::uint32_t s) override { filters.push_back(p.ToChar()); filterIds.push_back(id); filterSets.push_back(s); return true; }
    bool AddFilterSetDescription(const cIGZString& t, std::uint32_t) override { filterSetText = t.ToChar(); return true; }
    bool RemoveFilter(std::uint32_t, std::uint32_t) override { return true; }
    bool RemoveFilter(const cIGZString&, std::uint32_t) override { return true; }
    void RemoveAllFilters() override {}
    bool SetCurrentFilterSet(std::uint32_t s) override { set = s; return true; }
    bool GetDefaultSelection(std::uint32_t&, cIGZString&, cIGZString&) const override { return true; }
    bool SetDefaultSelection(std::uint32_t k, const cIGZString& n, const cIGZString& e) override { Note("defaultsel %u %s %s", k, n.ToChar(), e.ToChar()); return true; }
    bool SetNewDirectoryName(const cIGZString&) override { return true; }
    bool GoToParentDirectory() override { return true; }
    bool ChangeDirectory(const cIGZString&) override { return true; }
    bool CreateNewDirectory() override { return true; }
    bool DeleteDirectory(const cIGZString&) override { return true; }
    bool GetFileSort(std::uint32_t& k, std::uint32_t& o) const override { k = 0; o = 0; return true; }
    bool SetFileSort(std::uint32_t k, std::uint32_t o) override { Note("filesort %u %u", k, o); return true; }
    bool GetDirectorySort(std::uint32_t& k) const override { k = 0; return true; }
    bool SetDirectorySort(std::uint32_t k) override { Note("dirsort %u", k); return true; }
    bool GetFileListLayout(std::uint32_t& a, std::uint32_t& b, std::uint32_t& c) const override { a = b = c = 0; return true; }
    bool GetFileListLayout(std::uint32_t*, std::uint32_t&) const override { return true; }
    void SetFileListLayout(std::uint32_t a, std::uint32_t b, std::uint32_t c) override { Note("layout %u %u %u", a, b, c); }
    bool SetFileListLayout(const std::uint32_t*, std::uint32_t) override { return true; }
    cIGZFont* GetNameFieldFont() const override { return nullptr; }
    std::uint32_t GetNameFieldColors(int) const override { return 0; }
    int GetNameFieldAlignment() const override { return 0; }
    bool SetNameFieldFont(cIGZFont* f) override { Note("namefont %p", static_cast<void*>(f)); return true; }
    bool SetNameFieldColors(int i, std::uint32_t c) override { Note("namecolor %d %08x", i, c); return true; }
    bool SetNameFieldAlignment(int a) override { Note("namealign %d", a); return true; }
    cIGZFont* GetTypeFieldFont() const override { return nullptr; }
    std::uint32_t GetTypeFieldColors(int) const override { return 0; }
    int GetTypeFieldAlignment() const override { return 0; }
    bool SetTypeFieldFont(cIGZFont* f) override { Note("typefont %p", static_cast<void*>(f)); return true; }
    bool SetTypeFieldColors(int i, std::uint32_t c) override { Note("typecolor %d %08x", i, c); return true; }
    bool SetTypeFieldAlignment(int a) override { Note("typealign %d", a); return true; }
    cIGZFont* GetDriveFieldFont() const override { return nullptr; }
    std::uint32_t GetDriveFieldColors(int) const override { return 0; }
    int GetDriveFieldAlignment() const override { return 0; }
    bool SetDriveFieldFont(cIGZFont* f) override { Note("drivefont %p", static_cast<void*>(f)); return true; }
    bool SetDriveFieldColors(int i, std::uint32_t c) override { Note("drivecolor %d %08x", i, c); return true; }
    bool SetDriveFieldAlignment(int a) override { Note("drivealign %d", a); return true; }
    std::uint32_t GetIconColumnWidth() const override { return 0; }
    bool SetIconColumnWidth(std::uint32_t w) override { Note("iconwidth %u", w); return true; }
    std::uint32_t GetTypeColumnWidth() const override { return 0; }
    bool SetTypeColumnWidth(std::uint32_t w) override { Note("typewidth %u", w); return true; }
    std::uint32_t GetRowHeight() const override { return 0; }
    bool SetRowHeight(std::uint32_t h) override { Note("rowheight %u", h); return true; }
    bool GetLineGrid(bool& on, std::uint32_t& c) const override { on = false; c = 0; return true; }
    bool SetLineGrid(bool on, std::uint32_t c) override { Note("linegrid %d %08x", on, c); return true; }
    bool GetColumnGrid(bool& on, std::uint32_t& c) const override { on = false; c = 0; return true; }
    bool SetColumnGrid(bool on, std::uint32_t c) override { Note("columngrid %d %08x", on, c); return true; }
    bool GetHighlightColor(std::uint32_t& f, std::uint32_t& b) const override { f = b = 0; return true; }
    bool SetHighlightColor(std::uint32_t f, std::uint32_t b) override { Note("highlight %08x %08x", f, b); return true; }
    bool GetGutters(std::uint32_t& a, std::uint32_t& b, std::uint32_t& c) const override { a = b = c = 0; return true; }
    bool SetGutters(std::uint32_t a, std::uint32_t b, std::uint32_t c) override { Note("gutters %u %u %u", a, b, c); return true; }
    cIGZFont* GetDefaultFont() const override { return nullptr; }
    bool SetDefaultFont(cIGZFont*) override { return true; }
    bool GetParentDirectoryText(cIGZString&) const override { return true; }
    bool SetParentDirectoryText(const cIGZString& t) override { Note("parenttext %s", t.ToChar()); return true; }
    bool GetOutlineUse() const override { return false; }
    bool SetOutlineUse(bool on) override { Note("outline %d", on); return true; }
    std::uint32_t GetDriveListSize() const override { return 0; }
    bool SetDriveListSize(std::uint32_t n) override { Note("drivelist %u", n); return true; }
    std::uint32_t GetBackgroundColor() const override { return 0; }
    bool SetBackgroundColor(std::uint32_t c) override { Note("background %08x", c); return true; }
    cIGZBuffer* GetBackgroundImage() const override { return nullptr; }
    bool SetBackgroundImage(cIGZBuffer*) override { Note("%s", "backgroundimage"); return true; }
    bool GetBackgroundTransparent() const override { return false; }
    void SetBackgroundTransparent(bool t) override { Note("transparent %d", t); }
};
