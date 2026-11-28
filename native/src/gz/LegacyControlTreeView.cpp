// cGZLegacyControl's tree view interpreter, apart from LegacyControl.cpp because gz/WinTreeView.h declares its own gz::cIGZBuffer.
#include "gz/LegacyControl.h"

#include <cstdio>
#include <map>
#include <string>

#include "gz/WinCtrlFactory.h"
#include "gz/WinCtrlMgr.h"
#include "gz/WinFont.h"
#include "gz/WinTreeView.h"
#include "rz/cRZString.h"

// InterpretPropertiesGZWinTreeView (Mac i386 0x003be116). At init: the flags 0x1401..0x1404 (2, 4, 8, 0x10), the icon gutter
// 0x1405, the row height 0x1336, the min/max box size 0x1406, the background 0x133f and highlight 0x408 colours. After init: the
// images 0xf016 "name:{group,instance}:(l,t,r,b)" (a zero area takes the picture's own), the root node's text 0x1407, its four
// icons 0x1408..0x140b (an image name, else the default image 0..3), its four text colours 0x140c..0x140f, its font 0x1410,
// expanded 0x1411 and selected 0x1412, then black tree lines one pixel thick. The original keeps the image name maps as window
// parameters for unscript (the UI editor's writer) and reads script-defined nodes (0x1102), which no shipped script has (marker 241).
void cGZLegacyControl::InterpretPropertiesGZWinTreeView(cIGZWin* window, tScriptPropertyArray& parameters, bool init) {
    if (!window) return;
    gz::cIGZWinTreeView* tree = nullptr;
    if (!window->QueryInterface(gz::kGZIID_cIGZWinTreeView, reinterpret_cast<void**>(&tree)) || !tree) return;
    auto native = [](std::uint8_t r, std::uint8_t g, std::uint8_t b) { return WinGraphics() ? WinGraphics()->MakeNativeColor(r, g, b) : 0u; };
    std::uint8_t r = 0, g = 0, b = 0;
    if (init) {
        static constexpr struct { std::uint32_t property; std::uint32_t flag; } kFlags[] = {{0x1401, 2}, {0x1402, 4}, {0x1403, 8}, {0x1404, 0x10}};
        for (const auto& f : kFlags) {
            std::uint32_t value = 0;
            if (GetPropertyUint32(parameters, f.property, value)) tree->SetTVFlag(static_cast<gz::cIGZWinTreeView::TV_Flag>(f.flag), value != 0);
        }
        std::uint32_t value = 0;
        if (GetPropertyUint32(parameters, 0x1405, value)) tree->SetIconGutter(value);
        if (GetPropertyUint32(parameters, 0x1336, value)) tree->SetRowHeight(value);
        if (GetPropertyUint32(parameters, 0x1406, value)) tree->SetMinMaxBoxSize(value);
        if (GetPropertyColor(parameters, 0x133f, r, g, b)) tree->SetBackgroundColor(native(r, g, b));
        if (GetPropertyColor(parameters, 0x408, r, g, b)) tree->SetHighlightColor(native(r, g, b));
    } else {
        std::map<std::string, int> images;   // image name -> the tree view's image handle
        for (const tScriptProperty& property : parameters) {
            if (property.id != 0xf016 || !property.value ||
                property.value->GetType() != (cIGZVariant::kTypeRZChar | cIGZVariant::kTypeArrayFlag))
                continue;
            cRZString text;
            property.value->GetValString(text);
            std::string rest(text.ToChar(), text.Strlen());
            auto split = [&rest]() {
                const std::size_t at = rest.find(':');
                std::string token = rest.substr(0, at);
                rest = at == std::string::npos ? std::string() : rest.substr(at + 1);
                return token;
            };
            const std::string name = split();
            const std::string key = split();
            std::uint32_t group = 0, instance = 0;
            cIGZBuffer* image = std::sscanf(key.c_str(), "{%x,%x}", &group, &instance) == 2 ? LoadBuffer(group, instance) : nullptr;
            int l = 0, t = 0, rr = 0, bb = 0;
            std::sscanf(rest.c_str(), "(%d,%d,%d,%d)", &l, &t, &rr, &bb);
            if (!image) continue;
            const cRZRect area{l, t, rr, bb};
            const int handle = (l == 0 && rr == 0 && t == 0 && bb == 0) ? tree->AddImage(image, *image->GetBufferArea()) : tree->AddImage(image, area);
            images.emplace(name, handle);
            image->Release();
        }
        cRZString text;
        if (GetPropertyString(parameters, 0x1407, text)) tree->SetNodeText(0, text);
        static constexpr std::uint32_t kIcons[] = {0x1408, 0x1409, 0x140a, 0x140b};
        for (std::uint32_t i = 0; i < 4; ++i) {
            if (!GetPropertyString(parameters, kIcons[i], text)) continue;
            const auto it = images.find(std::string(text.ToChar(), text.Strlen()));
            tree->SetNodeIcon(0, static_cast<gz::cIGZWinTreeView::TV_NodeIconIdx>(i), it == images.end() ? static_cast<int>(i) : it->second);
        }
        static constexpr std::uint32_t kColors[] = {0x140c, 0x140d, 0x140e, 0x140f};
        for (std::uint32_t i = 0; i < 4; ++i)
            if (GetPropertyColor(parameters, kColors[i], r, g, b))
                tree->SetNodeTextColor(0, static_cast<gz::cIGZWinTreeView::TV_NodeTextColorIdx>(i), native(r, g, b));
        std::uint32_t value = 0;
        if (GetPropertyUint32(parameters, 0x1410, value)) {
            gz::cIGZWinCtrlMgr* controls = gz::WinCtrlMgr();
            gz::IWinFont* font = controls ? controls->SystemFont(static_cast<int>(value)) : nullptr;
            tree->SetNodeFont(0, font ? font->AsFont() : nullptr);
            SetGZWinFont(window, value, 0);
        } else if (GetPropertyString(parameters, 0x1410, text)) {
            SetGZWinFont(window, text, 0);
        }
        if (GetPropertyUint32(parameters, 0x1411, value)) tree->SetNodeExpanded(0, value == 1);
        if (GetPropertyUint32(parameters, 0x1412, value) && value == 1) tree->AddSelection(0, false);
        tree->SetLineProperties(native(0, 0, 0), 1);
    }
    tree->Release();
}
